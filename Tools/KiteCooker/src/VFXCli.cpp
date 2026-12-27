// Copyright 2026 Nguyen Phong (phong-nn) <nguyenphong0210pt@gmail.com>
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "VFXCli.hpp"
#include <Kite/FileSystem.hpp>
#include <Kite/ParticleEffectDefinition.hpp>
#include <Kite/Path.hpp>
#include <Kite/VFXAssetCodec.hpp>
#include <Kite/VFXRoutePolicy.hpp>
#include <Kite/VolumeImporter.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace KiteCookerCli {
namespace {

    std::string EscapeJson(const std::string& s) {
        std::string out;
        out.reserve(s.size() + 8);
        for (char c : s) {
            if (c == '\\') out += "\\\\";
            else if (c == '"') out += "\\\"";
            else if (c == '\n') out += "\\n";
            else if (c == '\r') out += "\\r";
            else out.push_back(c);
        }
        return out;
    }

    const char* BlendName(Kite::ParticleBlendMode m) {
        switch (m) {
            case Kite::ParticleBlendMode::Additive: return "Additive";
            case Kite::ParticleBlendMode::Multiply: return "Multiply";
            case Kite::ParticleBlendMode::Cutout: return "Cutout";
            case Kite::ParticleBlendMode::PremultipliedAlpha: return "PremultipliedAlpha";
            default: return "AlphaBlend";
        }
    }

    const char* ShadingName(Kite::ParticleShadingModel m) {
        switch (m) {
            case Kite::ParticleShadingModel::Unlit: return "Unlit";
            case Kite::ParticleShadingModel::StandardPBR: return "StandardPBR";
            case Kite::ParticleShadingModel::SixPointLightmap: return "SixPointLightmap";
            default: return "VolumetricWrap";
        }
    }

    const char* RouteName(Kite::VFXExecutionRoute r) {
        switch (r) {
            case Kite::VFXExecutionRoute::CPU: return "CPU";
            case Kite::VFXExecutionRoute::GPU: return "GPU";
            default: return "Auto";
        }
    }

} // namespace

int HandleVFXInspect(const std::vector<std::string>& args) {
    std::string assetPath;
    std::string format = "text";

    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--format" && i + 1 < args.size()) {
            format = args[++i];
            std::transform(format.begin(), format.end(), format.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        } else if (a == "--help" || a == "-h") {
            std::cout << "Usage: KiteCooker vfx-inspect <effect.kiteasset> [--format text|json]\n";
            return 0;
        } else if (!a.empty() && a.front() != '-' && assetPath.empty()) {
            assetPath = a;
        }
    }

    if (assetPath.empty()) {
        std::cerr << "KiteCooker vfx-inspect error: missing <effect.kiteasset> path\n";
        return 2;
    }

    const std::string text = Kite::FileSystem::ReadTextFile(Kite::PathFromUtf8(assetPath));
    if (text.empty()) {
        std::cerr << "KiteCooker vfx-inspect error: cannot read '" << assetPath << "'\n";
        return 1;
    }

    Kite::ParticleEffectDefinition def;
    std::vector<Kite::VFXDiagnostic> diags;
    if (!Kite::VFXAssetCodec::Deserialize(text, def, &diags)) {
        std::cerr << "KiteCooker vfx-inspect error: failed to parse '" << assetPath << "'\n";
        for (const auto& d : diags) {
            std::cerr << "  [" << d.Code << "] " << d.Message << "\n";
        }
        return 1;
    }

    Kite::VFXRouteContext routeCtx{};
    routeCtx.GpuSimulationAvailable = true;

    if (format == "json") {
        std::cout << "{\n"
                  << "  \"name\": \"" << EscapeJson(def.Name) << "\",\n"
                  << "  \"schemaVersion\": " << def.SchemaVersion << ",\n"
                  << "  \"duration\": " << def.Duration << ",\n"
                  << "  \"looping\": " << (def.Looping ? "true" : "false") << ",\n"
                  << "  \"emitters\": [\n";
        for (size_t i = 0; i < def.Emitters.size(); ++i) {
            const auto& em = def.Emitters[i];
            const auto res = Kite::VFXRoutePolicy::ResolveEmitter(em, &def, routeCtx);
            std::cout << "    {\n"
                      << "      \"id\": \"" << EscapeJson(em.Id) << "\",\n"
                      << "      \"name\": \"" << EscapeJson(em.Name) << "\",\n"
                      << "      \"enabled\": " << (em.Enabled ? "true" : "false") << ",\n"
                      << "      \"route\": \"" << RouteName(res.ResolvedRoute) << "\",\n"
                      << "      \"maxParticles\": " << em.Config.MaxParticles << ",\n"
                      << "      \"blendMode\": \"" << BlendName(em.Config.BlendMode) << "\",\n"
                      << "      \"shadingModel\": \"" << ShadingName(em.Config.ShadingModel) << "\",\n"
                      << "      \"receiveShadows\": " << (em.Config.ReceiveShadows ? "true" : "false") << ",\n"
                      << "      \"heatDistortion\": " << (em.Config.HeatDistortionEnabled ? "true" : "false") << ",\n"
                      << "      \"volumeEnabled\": " << (em.Config.VolumeSequence.Enabled ? "true" : "false") << ",\n"
                      << "      \"volumePath\": \"" << EscapeJson(em.Config.VolumeSequence.VolumePath) << "\",\n"
                      << "      \"materialRef\": \"" << EscapeJson(em.Resources.MaterialPath) << "\",\n"
                      << "      \"burstCount\": " << em.Config.Bursts.size() << ",\n"
                      << "      \"legacyBurstCount\": " << em.Config.BurstCount << "\n"
                      << "    }" << (i + 1 < def.Emitters.size() ? "," : "") << "\n";
        }
        std::cout << "  ],\n"
                  << "  \"diagnostics\": [\n";
        for (size_t i = 0; i < diags.size(); ++i) {
            std::cout << "    { \"code\": \"" << EscapeJson(diags[i].Code)
                      << "\", \"message\": \"" << EscapeJson(diags[i].Message) << "\" }"
                      << (i + 1 < diags.size() ? "," : "") << "\n";
        }
        std::cout << "  ]\n}\n";
    } else {
        std::cout << "VFX Effect: " << def.Name
                  << " (schema v" << def.SchemaVersion
                  << ", emitters=" << def.Emitters.size()
                  << ", duration=" << def.Duration << "s"
                  << ", looping=" << (def.Looping ? "yes" : "no") << ")\n";
        for (const auto& em : def.Emitters) {
            const auto res = Kite::VFXRoutePolicy::ResolveEmitter(em, &def, routeCtx);
            std::cout << "  - [" << em.Id << "] '" << em.Name << "'"
                      << " route=" << RouteName(res.ResolvedRoute)
                      << " max=" << em.Config.MaxParticles
                      << " blend=" << BlendName(em.Config.BlendMode)
                      << " shading=" << ShadingName(em.Config.ShadingModel)
                      << " shadows=" << (em.Config.ReceiveShadows ? "on" : "off")
                      << " distort=" << (em.Config.HeatDistortionEnabled ? "on" : "off")
                      << " volume=" << (em.Config.VolumeSequence.Enabled ? em.Config.VolumeSequence.VolumePath : "off")
                      << " bursts=" << em.Config.Bursts.size();
            if (!em.Resources.MaterialPath.empty()) {
                std::cout << " mat=" << em.Resources.MaterialPath;
            }
            std::cout << "\n";
        }
        for (const auto& d : diags) {
            std::cout << "  [DIAG " << d.Code << "] " << d.Message << "\n";
        }
    }
    return 0;
}

int HandleImportVolume(const std::vector<std::string>& args) {
    Kite::VolumeImportRequest req;
    req.ProceduralFireSmoke = false;

    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--project" && i + 1 < args.size()) req.ProjectPath = args[++i];
        else if (a == "--name" && i + 1 < args.size()) req.Name = args[++i];
        else if (a == "--output" && i + 1 < args.size()) req.OutputPath = args[++i];
        else if (a == "--procedural-fire-smoke") req.ProceduralFireSmoke = true;
        else if (a == "--frames" && i + 1 < args.size()) req.Frames = static_cast<uint32_t>(std::stoul(args[++i]));
        else if (a == "--grid-dim" && i + 1 < args.size()) req.GridDim = static_cast<uint32_t>(std::stoul(args[++i]));
        else if (a == "--fps" && i + 1 < args.size()) req.FPS = std::stof(args[++i]);
        else if (a == "--format" && i + 1 < args.size()) {
            std::string f = args[++i];
            std::transform(f.begin(), f.end(), f.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            req.Format = (f == "fp16") ? Kite::VFXVolumeFormat::FP16 : Kite::VFXVolumeFormat::R8;
        } else if (a == "--help" || a == "-h") {
            std::cout << "Usage: KiteCooker import-volume --project <path.kiteproj> --name <Name> [--output <path.kitevol>] "
                         "[--procedural-fire-smoke] [--frames N] [--grid-dim N] [--fps F] [--format r8|fp16]\n";
            return 0;
        }
    }

    const auto res = Kite::VolumeImporter::Import(req);
    if (!res.Success) {
        std::cerr << "KiteCooker import-volume error: " << res.ErrorMessage << "\n";
        return 1;
    }

    std::cout << "Imported VolumeSequence '" << req.Name << "' -> " << res.VolumeFilePath.string()
              << " (" << res.Stats.GridDimX << "x" << res.Stats.GridDimY << "x" << res.Stats.GridDimZ
              << ", frames=" << res.Stats.FrameCount
              << ", activeBricks=" << res.Stats.TotalActiveBricks << "/" << res.Stats.TotalPossibleBricks
              << ", bytes=" << res.Stats.FileBytes << ")\n";
    return 0;
}

} // namespace KiteCookerCli
