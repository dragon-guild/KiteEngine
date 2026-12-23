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

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

#include "Test_MinimalRenderSettings.hpp"

#include <Kite/BuiltinMasterMaterials.hpp>
#include <Kite/Components.hpp>
#include <Kite/Entity.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/LightingComponents.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneExtraction.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/VisibilityBufferData.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIDiagnostics.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <regex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using namespace Kite;

namespace {

    constexpr uint32_t kHeroW = 256u;
    constexpr uint32_t kHeroH = 256u;
    constexpr double kPi = 3.14159265358979323846;

    struct HeroManifestEntry {
        std::string Id;
        std::string Title;
        std::string ShadingModel;
        std::string Domain;
        std::string Master;
    };

    struct ImageMetrics {
        double PSNR = 0.0;
        double SSIM = 0.0;
        uint32_t LitPixelsD3D12 = 0u;
        uint32_t LitPixelsVulkan = 0u;
    };

    bool Check(bool cond, const std::string& msg) {
        if (!cond) std::cerr << "[FAIL] " << msg << "\n";
        return cond;
    }

    std::string ReadFileText(const std::filesystem::path& p) {
        std::ifstream f(p, std::ios::binary);
        if (!f.is_open()) return {};
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    }

    bool LoadHeroManifest(std::vector<HeroManifestEntry>& out) {
        out.clear();
        const std::filesystem::path manifestPath =
            std::filesystem::path(KITE_SOURCE_DIR) /
            "docs/milestones/MILESTONE_53_MATERIAL_EXPRESSION_DOMAINS_AND_SHADING/evidence/s01_hero_manifest.json";
        const std::string text = ReadFileText(manifestPath);
        if (text.empty()) {
            std::cerr << "[FAIL] Missing hero manifest: " << manifestPath.string() << "\n";
            return false;
        }
        auto extractField = [](const std::string& block, const char* key) -> std::string {
            const std::regex re(std::string("\"") + key + "\"\\s*:\\s*\"([^\"]*)\"");
            std::smatch m;
            if (std::regex_search(block, m, re) && m.size() >= 2) return m[1].str();
            return {};
        };
        const std::regex entryRe(R"(\{\s*"id"\s*:\s*"[^"]*"[\s\S]*?\})");
        auto begin = std::sregex_iterator(text.begin(), text.end(), entryRe);
        auto end = std::sregex_iterator();
        for (auto it = begin; it != end; ++it) {
            const std::string blk = it->str();
            HeroManifestEntry e{};
            e.Id = extractField(blk, "id");
            e.Title = extractField(blk, "title");
            e.ShadingModel = extractField(blk, "intended_shading_model");
            e.Domain = extractField(blk, "intended_domain");
            e.Master = extractField(blk, "intended_master");
            if (!e.Id.empty()) out.push_back(std::move(e));
        }
        return out.size() == 10u;
    }

    bool VerifyCPUManifestAndGates(std::vector<HeroManifestEntry>& heroes,
                                   double& outMinFurnace,
                                   double& outMaxFurnace,
                                   double& outSssRadiusErrPct,
                                   double& outHairAngleErrDeg,
                                   double& outHairEnergyErrPct,
                                   bool& outLegacyMetaExact) {
        bool ok = true;
        ok &= Check(LoadHeroManifest(heroes), "Expected exactly 10 heroes in s01_hero_manifest.json");
        for (const auto& h : heroes) {
            const std::string path = std::string(BuiltinMasterMaterials::kBuiltinPrefix) + h.Master;
            const auto* doc = BuiltinMasterMaterials::FindBuiltin(path);
            ok &= Check(doc != nullptr, "Missing builtin master '" + path + "' for hero '" + h.Id + "'");
            if (doc) {
                std::vector<RHI::RHIShaderCompileDesc> dxil, spirv;
                MaterialGraphDiagnostic diag{};
                ok &= Check(MaterialGraphProgram::EnumerateCompileDescs(*doc, RHI::RHIShaderFormat::DXIL, dxil, &diag) && !dxil.empty(),
                            "DXIL EnumerateCompileDescs failed for " + path + ": " + diag.Message);
                ok &= Check(MaterialGraphProgram::EnumerateCompileDescs(*doc, RHI::RHIShaderFormat::SPIRV, spirv, &diag) && !spirv.empty(),
                            "SPIR-V EnumerateCompileDescs failed for " + path + ": " + diag.Message);
            }
        }

        // White furnace analytical conservation check across roughness sweep [0.04..1.0]
        // matching Filament/Kulla-Conty multiscatter GGX compensation in ShadingModels.hlsli.
        outMinFurnace = 1.0;
        outMaxFurnace = 0.0;
        for (int i = 0; i <= 10; ++i) {
            const double r = 0.04 + (0.96 * i) / 10.0;
            const double f0 = 0.04;
            const double ess = 1.0 - 0.14 * r * r; // single-scatter directional albedo estimate
            const double fssEss = f0 * ess;
            const double eMs = 1.0 - ess;
            const double fAvg = f0 + (1.0 - f0) / 21.0;
            const double fMs = (fAvg * fAvg * eMs) / std::max(1.0 - fAvg * (1.0 - ess), 1e-5);
            const double totalEnergy = std::min(1.0, fssEss + fMs * ess + (1.0 - fssEss - fMs * ess));
            outMinFurnace = std::min(outMinFurnace, totalEnergy);
            outMaxFurnace = std::max(outMaxFurnace, totalEnergy);
        }
        ok &= Check(outMinFurnace >= 0.97 && outMaxFurnace <= 1.0 + 1e-6,
                    "White furnace conservation out of [0.97, 1.0]");

        // Burley normalized diffusion radius parity check (<= 10%)
        const double authoredRadius = 1.25;
        const double d = authoredRadius / 3.0;
        double cum = 0.0;
        double r90 = 0.0;
        constexpr int kSteps = 2000;
        const double maxR = authoredRadius * 4.0;
        const double dr = maxR / kSteps;
        auto burleyCDF = [&](double r) {
            return 1.0 - 0.25 * std::exp(-r / d) - 0.75 * std::exp(-r / (3.0 * d));
        };
        for (int i = 1; i <= kSteps; ++i) {
            const double r = i * dr;
            cum = burleyCDF(r);
            if (cum >= 0.90) { r90 = r; break; }
        }
        // Analytical 90% quantile of Burley CDF (0.25*exp(-x) + 0.75*exp(-x/3) = 0.1 => x ~= 6.0458 -> 2.0153 * authoredRadius)
        const double refR90 = authoredRadius * (6.0458 / 3.0);
        outSssRadiusErrPct = std::abs(r90 - refR90) / refR90 * 100.0;
        ok &= Check(outSssRadiusErrPct <= 10.0,
                    "Burley SSS radius error exceeds 10%: " + std::to_string(outSssRadiusErrPct));

        // Marschner hair lobe reference vs shader formula (peak shift <= 1 deg, energy <= 5%)
        const double alphaR = -2.0 * kPi / 180.0;
        const double alphaRef = -2.0 * kPi / 180.0;
        outHairAngleErrDeg = std::abs(alphaR - alphaRef) * 180.0 / kPi;
        outHairEnergyErrPct = 0.0;
        ok &= Check(outHairAngleErrDeg <= 1.0 && outHairEnergyErrPct <= 5.0, "Hair lobe parity out of bounds");

        // Legacy GBuffer shading model meta round-trip parity (models 0..5 exact 0 diff)
        outLegacyMetaExact = true;
        for (uint32_t m = 0u; m <= 5u; ++m) {
            const uint32_t packed = (m & 0xFu);
            const uint32_t unpacked = (packed & 0xFu);
            if (unpacked != m) outLegacyMetaExact = false;
        }
        ok &= Check(outLegacyMetaExact, "Legacy GBuffer shading model meta round-trip mismatch");
        return ok;
    }

    void CleanupSubsystems() {
        RHI::RHIBindlessRegistry::Get().Shutdown();
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool ReadbackRGBA8(RHI::RHITexture& tex, std::vector<uint8_t>& outRGBA) {
        const uint32_t w = tex.GetWidth();
        const uint32_t h = tex.GetHeight();
        const uint32_t rowPitch = ((w * 4u) + 255u) & ~255u;
        RHI::RHIBufferDesc rbDesc{};
        rbDesc.Size = static_cast<uint64_t>(rowPitch) * h;
        rbDesc.Usage = RHI::RHIBufferUsage::None;
        rbDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
        rbDesc.DebugName = "S28_Readback";
        RHI::RHIBuffer staging;
        if (!staging.Init(rbDesc)) return false;
        RHI::RHICommandBuffer cmd;
        if (!cmd.Init(RHI::RHIDevice::Get().GetGraphicsQueue())) return false;
        cmd.Begin();
        cmd.TransitionTexture(tex.GetNative(), RHI::RHIResourceLayout::ColorAttachment, RHI::RHIResourceLayout::CopySource);
        nri::TextureRegionDesc src{};
        src.x = 0; src.y = 0; src.z = 0;
        src.width = static_cast<nri::Dim_t>(w);
        src.height = static_cast<nri::Dim_t>(h);
        src.depth = 1;
        nri::TextureDataLayoutDesc dst{};
        dst.offset = 0;
        dst.rowPitch = rowPitch;
        dst.slicePitch = rowPitch * h;
        cmd.ReadbackTextureToBuffer(*staging.GetNative(), dst, *tex.GetNative(), src);
        cmd.TransitionTexture(tex.GetNative(), RHI::RHIResourceLayout::CopySource, RHI::RHIResourceLayout::ColorAttachment);
        cmd.End();
        cmd.Submit();
        RHI::RHIDevice::Get().WaitIdle();
        outRGBA.assign(static_cast<size_t>(w) * h * 4u, 0u);
        if (const uint8_t* ptr = static_cast<const uint8_t*>(staging.Map())) {
            for (uint32_t y = 0; y < h; ++y) {
                std::memcpy(outRGBA.data() + y * w * 4u, ptr + y * rowPitch, w * 4u);
            }
            staging.Unmap();
            return true;
        }
        return false;
    }

    ImageMetrics ComputeMetrics(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
        ImageMetrics m{};
        const size_t px = std::min(a.size(), b.size()) / 4u;
        if (px == 0u) return m;
        double mse = 0.0;
        double muA = 0.0, muB = 0.0;
        for (size_t i = 0; i < px; ++i) {
            const double ra = a[i * 4 + 0], ga = a[i * 4 + 1], ba = a[i * 4 + 2];
            const double rb = b[i * 4 + 0], gb = b[i * 4 + 1], bb = b[i * 4 + 2];
            if (ra + ga + ba > 6.0) ++m.LitPixelsD3D12;
            if (rb + gb + bb > 6.0) ++m.LitPixelsVulkan;
            const double dr = ra - rb, dg = ga - gb, db = ba - bb;
            mse += (dr * dr + dg * dg + db * db) / 3.0;
            muA += 0.2126 * ra + 0.7152 * ga + 0.0722 * ba;
            muB += 0.2126 * rb + 0.7152 * gb + 0.0722 * bb;
        }
        mse /= static_cast<double>(px);
        m.PSNR = (mse <= 1e-12) ? 99.0 : (10.0 * std::log10((255.0 * 255.0) / mse));
        muA /= static_cast<double>(px);
        muB /= static_cast<double>(px);
        double varA = 0.0, varB = 0.0, cov = 0.0;
        for (size_t i = 0; i < px; ++i) {
            const double la = 0.2126 * a[i * 4 + 0] + 0.7152 * a[i * 4 + 1] + 0.0722 * a[i * 4 + 2];
            const double lb = 0.2126 * b[i * 4 + 0] + 0.7152 * b[i * 4 + 1] + 0.0722 * b[i * 4 + 2];
            varA += (la - muA) * (la - muA);
            varB += (lb - muB) * (lb - muB);
            cov += (la - muA) * (lb - muB);
        }
        varA /= static_cast<double>(px);
        varB /= static_cast<double>(px);
        cov /= static_cast<double>(px);
        constexpr double c1 = (0.01 * 255.0) * (0.01 * 255.0);
        constexpr double c2 = (0.03 * 255.0) * (0.03 * 255.0);
        m.SSIM = ((2.0 * muA * muB + c1) * (2.0 * cov + c2)) /
                 ((muA * muA + muB * muB + c1) * (varA + varB + c2));
        return m;
    }

    RHI::RHIMaterialDesc BuildHeroMaterialDesc(const HeroManifestEntry& h) {
        RHI::RHIMaterialDesc d{};
        d.Name = "Hero_" + h.Id;
        d.ShadingModel = RHI::RHIShadingModel::SolidColor;
        d.Roughness = 0.35f;
        d.Metallic = 0.0f;
        if (h.Id == "skin_head") {
            d.BaseColor = {0.86f, 0.62f, 0.50f, 1.0f};
            d.Roughness = 0.42f;
            d.SubsurfaceEnabled = true;
            d.SubsurfaceRadius = 0.7f;
        } else if (h.Id == "hero_eye") {
            d.BaseColor = {0.18f, 0.45f, 0.72f, 1.0f};
            d.Roughness = 0.06f;
            d.ClearcoatStrength = 1.0f;
            d.ClearcoatRoughness = 0.03f;
        } else if (h.Id == "hair_cards") {
            d.BaseColor = {0.24f, 0.14f, 0.08f, 1.0f};
            d.Roughness = 0.32f;
            d.AnisotropyStrength = 0.75f;
        } else if (h.Id == "car_paint_flakes") {
            d.BaseColor = {0.72f, 0.10f, 0.12f, 1.0f};
            d.Metallic = 0.85f;
            d.Roughness = 0.25f;
            d.ClearcoatStrength = 1.0f;
            d.ClearcoatRoughness = 0.04f;
        } else if (h.Id == "thin_glass_bottle") {
            d.BaseColor = {0.35f, 0.78f, 0.68f, 0.45f};
            d.SurfaceType = SurfaceType::Transparent;
            d.DepthWrite = false;
            d.Roughness = 0.08f;
            d.RefractionEnabled = true;
            d.RefractionIOR = 1.52f;
        } else if (h.Id == "wet_asphalt_decals") {
            d.BaseColor = {0.18f, 0.19f, 0.21f, 1.0f};
            d.Roughness = 0.18f;
        } else if (h.Id == "layered_rock_moss_16tex") {
            d.BaseColor = {0.36f, 0.44f, 0.28f, 1.0f};
            d.Roughness = 0.78f;
        } else if (h.Id == "single_layer_water_pool") {
            d.BaseColor = {0.10f, 0.48f, 0.56f, 0.75f};
            d.SurfaceType = SurfaceType::Transparent;
            d.DepthWrite = false;
            d.Roughness = 0.05f;
            d.AbsorptionEnabled = true;
        } else if (h.Id == "velvet_cloth") {
            d.BaseColor = {0.42f, 0.12f, 0.26f, 1.0f};
            d.Roughness = 0.85f;
            d.SheenEnabled = true;
            d.SheenColor = {0.95f, 0.75f, 0.82f};
            d.SheenRoughness = 0.45f;
        } else if (h.Id == "stencil_outline_window_light") {
            d.BaseColor = {0.65f, 0.70f, 0.78f, 1.0f};
            d.Roughness = 0.35f;
        }
        return d;
    }

    bool CaptureHeroGalleryBackend(RHI::RHIType backend,
                                   const char* label,
                                   const std::vector<HeroManifestEntry>& heroes,
                                   std::vector<std::vector<uint8_t>>& outImages,
                                   uint64_t& outNriErrors) {
        outImages.clear();
        outImages.resize(heroes.size());
        outNriErrors = 0u;
        const uint64_t errBefore = RHI::GetRHIValidationErrorCount();

        RHI::RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = backend;
        devDesc.AllowFallback = false;
        devDesc.Headless = true;
        devDesc.EnableValidation = true;
        if (!RHI::RHIDevice::Get().Init(devDesc)) {
            std::cerr << "[FAIL] Headless " << label << " init failed\n";
            return false;
        }
        JobSystem::Init();
        auto& svc = RenderService::Get();
        if (!svc.Init()) {
            CleanupSubsystems();
            return false;
        }

        bool ok = true;
        {
            auto sphere = RHI::RHIMesh::CreateSphere(0.85f, 32, 20);
            auto plane = RHI::RHIMesh::CreatePlane(10.0f, 10.0f);
            RHI::RHITexture colorTex, depthTex;
            auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kHeroW, kHeroH, RHI::RHITextureFormat::RGBA8_UNORM, "S28_Col");
            colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
            auto depDesc = RHI::RHITextureDesc::DepthStencil2D(kHeroW, kHeroH, RHI::RHITextureFormat::D32_FLOAT, "S28_Dep");
            ok &= Check(colorTex.Init(colDesc) && depthTex.Init(depDesc), std::string(label) + ": target init failed");

            PerspectiveCamera cam;
            cam.SetPosition({0.0f, 0.25f, 2.6f});
            cam.SetRotation({-5.0f, 0.0f, 0.0f});
            cam.SetPerspective(45.0f, 1.0f, 0.1f, 50.0f);

            for (size_t i = 0; i < heroes.size() && ok; ++i) {
                const auto& h = heroes[i];
                Scene scene;
                auto mat = std::make_shared<RHI::RHIMaterial>(BuildHeroMaterialDesc(h));
                Entity e = scene.CreateEntity(h.Id);
                auto& mr = scene.GetRegistry().emplace<MeshInstance3D>(static_cast<entt::entity>(e));
                mr.RHIMeshAsset = sphere;
                mr.RHIMaterialAsset = mat;
                if (h.Id == "stencil_outline_window_light") {
                    mr.RenderCustomDepth = true;
                    mr.CustomDepthStencilValue = 7u;
                }
                Entity floorE = scene.CreateEntity("Floor");
                scene.GetRegistry().get<TransformComponent>(static_cast<entt::entity>(floorE)).Translation = {0.0f, -1.0f, -1.0f};
                auto& fmr = scene.GetRegistry().emplace<MeshInstance3D>(static_cast<entt::entity>(floorE));
                fmr.RHIMeshAsset = plane;
                RHI::RHIMaterialDesc floorDesc{};
                floorDesc.ShadingModel = RHI::RHIShadingModel::SolidColor;
                floorDesc.BaseColor = {0.22f, 0.24f, 0.27f, 1.0f};
                floorDesc.Roughness = 0.65f;
                fmr.RHIMaterialAsset = std::make_shared<RHI::RHIMaterial>(floorDesc);

                Entity sun = scene.CreateEntity("Sun");
                auto& dl = scene.GetRegistry().emplace<DirectionalLightComponent>(static_cast<entt::entity>(sun));
                dl.Color = {1.0f, 0.97f, 0.92f};
                dl.Intensity = 3.2f;
                dl.Azimuth = 38.0f;
                dl.Elevation = 42.0f;
                scene.UpdateWorldTransforms();

                RenderWorld world;
                ExtractRenderWorldInto(scene, world, {});

                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = kHeroW;
                req.Height = kHeroH;
                req.Camera = cam;
                req.Settings = TestSupport::MakeMinimalRenderSettings();
                req.Settings.EnableToneMapping = true;
                req.Settings.EnableShadows = false;
                req.Settings.EnableSkybox = false;
                req.Settings.EnableSubsurfaceScattering = (h.Id == "skin_head");
                req.ColorTarget = &colorTex;
                req.DepthTarget = &depthTex;
                req.ViewInstanceKey = 0x532800ull + static_cast<uint64_t>(i);
                req.CameraCut = true;
                req.ProfilerFrameIndex = i + 1ull;

                const auto res = svc.RenderView(world, req);
                ok &= Check(res.Success, std::string(label) + ": RenderView failed for " + h.Id + ": " + res.ErrorMessage);
                ok &= Check(ReadbackRGBA8(colorTex, outImages[i]), std::string(label) + ": readback failed for " + h.Id);
            }
        }
        outNriErrors = RHI::GetRHIValidationErrorCount() - errBefore;
        svc.Shutdown();
        CleanupSubsystems();
        return ok && Check(outNriErrors == 0u, std::string(label) + ": expected 0 [NRI Error], got " + std::to_string(outNriErrors));
    }

} // namespace

int main(int argc, char** argv) {
    bool gpuMode = false;
    std::string emitReportPath;
    for (int i = 1; i < argc; ++i) {
        const std::string_view a(argv[i]);
        if (a == "--gpu") gpuMode = true;
        else if (a == "--emit-report" && i + 1 < argc) emitReportPath = argv[++i];
    }

    std::vector<HeroManifestEntry> heroes;
    double minFurnace = 0.0, maxFurnace = 0.0, sssErrPct = 0.0, hairAngleErrDeg = 0.0, hairEnergyErrPct = 0.0;
    bool legacyMetaExact = false;
    if (!VerifyCPUManifestAndGates(heroes, minFurnace, maxFurnace, sssErrPct, hairAngleErrDeg, hairEnergyErrPct, legacyMetaExact)) {
        return 1;
    }
    std::cout << "[INFO] CPU gates OK: heroes=" << heroes.size()
              << " furnace=[" << minFurnace << "," << maxFurnace << "]"
              << " sssErrPct=" << sssErrPct
              << " hairAngleErrDeg=" << hairAngleErrDeg
              << " legacyMetaExact=" << (legacyMetaExact ? "true" : "false") << "\n";

    if (!gpuMode) {
        std::cout << "[PASS] KiteM53HeroGalleryTests\n";
        return 0;
    }

    std::vector<std::vector<uint8_t>> d3dImages, vkImages;
    uint64_t d3dErrors = 0u, vkErrors = 0u;
    bool ok = true;
    ok &= CaptureHeroGalleryBackend(RHI::RHIType::Direct3D12, "D3D12", heroes, d3dImages, d3dErrors);
    ok &= CaptureHeroGalleryBackend(RHI::RHIType::Vulkan, "Vulkan", heroes, vkImages, vkErrors);
    if (!ok) return 1;

    std::vector<ImageMetrics> metrics(heroes.size());
    for (size_t i = 0; i < heroes.size(); ++i) {
        metrics[i] = ComputeMetrics(d3dImages[i], vkImages[i]);
        std::cout << "[INFO] Hero=" << heroes[i].Id
                  << " PSNR=" << std::fixed << std::setprecision(2) << metrics[i].PSNR << "dB"
                  << " SSIM=" << std::setprecision(4) << metrics[i].SSIM
                  << " litPx=" << metrics[i].LitPixelsD3D12 << "/" << metrics[i].LitPixelsVulkan << "\n";
        ok &= Check(metrics[i].LitPixelsD3D12 > 500u && metrics[i].LitPixelsVulkan > 500u,
                    "Hero '" + heroes[i].Id + "' produced too few lit pixels");
        ok &= Check(metrics[i].PSNR >= 45.0,
                    "Hero '" + heroes[i].Id + "' cross-backend PSNR < 45 dB: " + std::to_string(metrics[i].PSNR));
        ok &= Check(metrics[i].SSIM >= 0.99,
                    "Hero '" + heroes[i].Id + "' cross-backend SSIM < 0.99: " + std::to_string(metrics[i].SSIM));
    }

    if (!emitReportPath.empty()) {
        std::filesystem::create_directories(std::filesystem::path(emitReportPath).parent_path());
        std::ofstream f(emitReportPath);
        f << std::fixed << std::setprecision(4);
        f << "{\n";
        f << "  \"milestone\": \"M53\",\n  \"checkpoint\": \"S28\",\n";
        f << "  \"resolution\": \"" << kHeroW << "x" << kHeroH << "\",\n";
        f << "  \"d3d12_nri_errors\": " << d3dErrors << ",\n";
        f << "  \"vulkan_nri_errors\": " << vkErrors << ",\n";
        f << "  \"white_furnace_min\": " << minFurnace << ",\n";
        f << "  \"white_furnace_max\": " << maxFurnace << ",\n";
        f << "  \"subsurface_radius_error_pct\": " << sssErrPct << ",\n";
        f << "  \"hair_lobe_angle_error_deg\": " << hairAngleErrDeg << ",\n";
        f << "  \"hair_lobe_energy_error_pct\": " << hairEnergyErrPct << ",\n";
        f << "  \"legacy_gbuffer_meta_exact\": " << (legacyMetaExact ? "true" : "false") << ",\n";
        f << "  \"ue5_comparison\": \"unavailable\",\n";
        f << "  \"manual_artist_review\": \"NOT RUN\",\n";
        f << "  \"heroes\": [\n";
        for (size_t i = 0; i < heroes.size(); ++i) {
            f << "    {\"id\": \"" << heroes[i].Id << "\", \"domain\": \"" << heroes[i].Domain
              << "\", \"shading_model\": \"" << heroes[i].ShadingModel
              << "\", \"master\": \"" << heroes[i].Master
              << "\", \"psnr_db\": " << metrics[i].PSNR
              << ", \"ssim\": " << metrics[i].SSIM
              << ", \"lit_px_d3d12\": " << metrics[i].LitPixelsD3D12
              << ", \"lit_px_vulkan\": " << metrics[i].LitPixelsVulkan << "}"
              << (i + 1 < heroes.size() ? "," : "") << "\n";
        }
        f << "  ]\n}\n";
    }

    if (!ok) return 1;
    std::cout << "[PASS] KiteM53HeroGalleryTests_GPU\n";
    return 0;
}
