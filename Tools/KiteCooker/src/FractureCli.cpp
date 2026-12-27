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

#include "FractureCli.hpp"
#include <Kite/AssetSerializer.hpp>
#include <Kite/DestructibleMeshAsset.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/FractureGenerator.hpp>
#include <Kite/Path.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace KiteCookerCli {
namespace {

    std::string EscapeJson(const std::string& s) {
        std::string out;
        for (char c : s) {
            if (c == '\\') out += "\\\\";
            else if (c == '"') out += "\\\"";
            else out.push_back(c);
        }
        return out;
    }

    bool ParseVec3Csv(const std::string& s, glm::vec3& out) {
        std::stringstream ss(s);
        std::string tok;
        float v[3]{};
        for (int i = 0; i < 3; ++i) {
            if (!std::getline(ss, tok, ',')) return false;
            v[i] = std::stof(tok);
        }
        out = {v[0], v[1], v[2]};
        return true;
    }

    bool ParseIVec3Csv(const std::string& s, glm::ivec3& out) {
        std::stringstream ss(s);
        std::string tok;
        int v[3]{};
        for (int i = 0; i < 3; ++i) {
            if (!std::getline(ss, tok, ',')) return false;
            v[i] = std::stoi(tok);
        }
        out = {v[0], v[1], v[2]};
        return true;
    }

    bool ParseBox6Csv(const std::string& s, glm::vec3& outMin, glm::vec3& outMax) {
        std::stringstream ss(s);
        std::string tok;
        float v[6]{};
        for (int i = 0; i < 6; ++i) {
            if (!std::getline(ss, tok, ',')) return false;
            v[i] = std::stof(tok);
        }
        outMin = {v[0], v[1], v[2]};
        outMax = {v[3], v[4], v[5]};
        return true;
    }

} // namespace

int HandleFracture(const std::vector<std::string>& args) {
    Kite::FractureRequest req;
    std::filesystem::path projectPath;
    std::filesystem::path outputPath;
    glm::vec3 boxSize{3.0f, 3.0f, 0.5f};
    bool hasExplicitBox = false;

    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--project" && i + 1 < args.size()) projectPath = args[++i];
        else if (a == "--name" && i + 1 < args.size()) req.Name = args[++i];
        else if (a == "--source" && i + 1 < args.size()) req.SourceMeshPath = args[++i];
        else if (a == "--output" && i + 1 < args.size()) outputPath = args[++i];
        else if (a == "--mode" && i + 1 < args.size()) req.Mode = Kite::DestructibleMeshData::StringToFractureMode(args[++i]);
        else if (a == "--sites" && i + 1 < args.size()) req.SiteCount = static_cast<uint32_t>(std::stoul(args[++i]));
        else if (a == "--slices" && i + 1 < args.size()) req.SliceCount = static_cast<uint32_t>(std::stoul(args[++i]));
        else if (a == "--seed" && i + 1 < args.size()) req.Seed = static_cast<uint32_t>(std::stoul(args[++i]));
        else if (a == "--anchor-height" && i + 1 < args.size()) req.AnchorHeightThreshold = std::stof(args[++i]);
        else if (a == "--interior-material" && i + 1 < args.size()) req.InteriorMaterialPath = args[++i];
        else if (a == "--exterior-material" && i + 1 < args.size()) req.ExteriorMaterialPath = args[++i];
        else if (a == "--interior-noise" && i + 1 < args.size()) {
            req.InteriorNoiseAmplitude = std::clamp(std::stof(args[++i]), 0.0f, 0.15f);
        }
        else if (a == "--box" && i + 1 < args.size()) { ParseVec3Csv(args[++i], boxSize); hasExplicitBox = true; }
        else if (a == "--brick-grid" && i + 1 < args.size()) ParseIVec3Csv(args[++i], req.BrickGrid);
        else if (a == "--anchor-box" && i + 1 < args.size()) {
            glm::vec3 bmin{0.0f}, bmax{0.0f};
            if (ParseBox6Csv(args[++i], bmin, bmax)) {
                req.UseAnchorBox = true;
                req.AnchorBoxMin = glm::min(bmin, bmax);
                req.AnchorBoxMax = glm::max(bmin, bmax);
            }
        }
        else if (a == "--help" || a == "-h") {
            std::cout << "Usage: KiteCooker fracture --name <Name> [--project <p.kiteproj>] [--output <path.kiteasset>] "
                         "[--source <mesh.kiteasset>] [--box W,H,D] [--mode uniform|radial|brick|planar] [--sites N] [--brick-grid X,Y,Z] "
                         "[--slices N] [--seed S] [--anchor-height H] [--anchor-box x0,y0,z0,x1,y1,z1] [--interior-noise A] [--exterior-material <mat>] [--interior-material <mat>]\n";
            return 0;
        }
    }

    req.BoundsMin = {-boxSize.x * 0.5f, 0.0f, -boxSize.z * 0.5f};
    req.BoundsMax = { boxSize.x * 0.5f, boxSize.y, boxSize.z * 0.5f};
    Kite::KiteMeshSource srcMesh{};
    if (!req.SourceMeshPath.empty()) {
        std::filesystem::path srcPath = Kite::PathFromUtf8(req.SourceMeshPath);
        if (srcPath.is_relative() && !projectPath.empty()) {
            srcPath = projectPath.parent_path() / "Content" / srcPath;
        }
        if (Kite::AssetSerializer::LoadFromKiteText(srcPath, srcMesh) &&
            !srcMesh.Vertices.empty() && srcMesh.Indices.size() >= 3u) {
            req.SourceMesh = &srcMesh;
            if (!hasExplicitBox) {
                glm::vec3 mn(1e30f), mx(-1e30f);
                for (const auto& v : srcMesh.Vertices) {
                    mn = glm::min(mn, v);
                    mx = glm::max(mx, v);
                }
                if (glm::all(glm::greaterThan(mx - mn, glm::vec3(1e-4f)))) {
                    req.BoundsMin = mn;
                    req.BoundsMax = mx;
                }
            }
        }
    }
    req.RadialCenter = 0.5f * (req.BoundsMin + req.BoundsMax);

    if (outputPath.empty()) {
        if (projectPath.empty()) {
            std::cerr << "KiteCooker fracture error: requires --output or --project\n";
            return 2;
        }
        outputPath = projectPath.parent_path() / "Content" / "destruction" / (req.Name + ".kiteasset");
    }
    if (outputPath.extension() != ".kiteasset") outputPath.replace_extension(".kiteasset");
    std::filesystem::path fracPath = outputPath;
    fracPath.replace_extension(".fracbin");

    Kite::DestructibleMeshData data;
    std::string err;
    if (!Kite::FractureGenerator::GenerateStandalone(req, data, &err)) {
        std::cerr << "KiteCooker fracture error: " << err << "\n";
        return 1;
    }

    data.FracBinPath = fracPath.filename().generic_string();
    if (!data.SaveFracBin(fracPath, &err)) {
        std::cerr << "KiteCooker fracture error: " << err << "\n";
        return 1;
    }
    if (!Kite::FileSystem::WriteTextFile(outputPath, data.SerializeAssetDSL())) {
        std::cerr << "KiteCooker fracture error: failed to write " << outputPath.string() << "\n";
        return 1;
    }

    const auto st = Kite::FileSystem::StatFile(fracPath);
    const auto stats = data.ComputeStats(st.Exists ? st.Size : 0ull);
    std::cout << "Fractured '" << req.Name << "' (" << Kite::DestructibleMeshData::FractureModeToString(data.Mode)
              << ") -> " << outputPath.string() << " + " << fracPath.filename().string()
              << " (chunks=" << data.Chunks.size()
              << ", anchors=" << stats.AnchorCount
              << ", maxHullVerts=" << stats.MaxHullVertices
              << ", edges=" << stats.CsrDirectedEdges
              << ", bytes=" << stats.CompressedBytes << ")\n";
    return 0;
}

int HandleFractureInspect(const std::vector<std::string>& args) {
    std::string assetPath;
    std::string format = "text";
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--format" && i + 1 < args.size()) {
            format = args[++i];
            std::transform(format.begin(), format.end(), format.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        } else if (a == "--help" || a == "-h") {
            std::cout << "Usage: KiteCooker fracture-inspect <asset.kiteasset> [--format text|json]\n";
            return 0;
        } else if (!a.empty() && a.front() != '-' && assetPath.empty()) {
            assetPath = a;
        }
    }
    if (assetPath.empty()) {
        std::cerr << "KiteCooker fracture-inspect error: missing <asset.kiteasset>\n";
        return 2;
    }

    const std::filesystem::path p = Kite::PathFromUtf8(assetPath);
    const std::string text = Kite::FileSystem::ReadTextFile(p);
    if (text.empty()) {
        std::cerr << "KiteCooker fracture-inspect error: cannot read '" << assetPath << "'\n";
        return 1;
    }

    Kite::DestructibleMeshData data;
    std::string err;
    if (!data.DeserializeAssetDSL(text, &err)) {
        std::cerr << "KiteCooker fracture-inspect error: " << err << "\n";
        return 1;
    }

    const std::filesystem::path fracPath = p.parent_path() / Kite::PathFromUtf8(data.FracBinPath);
    if (!data.LoadFracBin(fracPath, &err)) {
        std::cerr << "KiteCooker fracture-inspect error: " << err << "\n";
        return 1;
    }

    const auto st = Kite::FileSystem::StatFile(fracPath);
    const auto stats = data.ComputeStats(st.Exists ? st.Size : 0ull);

    if (format == "json") {
        std::cout << "{\n"
                  << "  \"name\": \"" << EscapeJson(data.Name) << "\",\n"
                  << "  \"mode\": \"" << Kite::DestructibleMeshData::FractureModeToString(data.Mode) << "\",\n"
                  << "  \"seed\": " << data.Seed << ",\n"
                  << "  \"chunks\": " << data.Chunks.size() << ",\n"
                  << "  \"chunksL0\": " << stats.ChunkCountL0 << ",\n"
                  << "  \"chunksL1\": " << stats.ChunkCountL1 << ",\n"
                  << "  \"chunksL2\": " << stats.ChunkCountL2 << ",\n"
                  << "  \"anchors\": " << stats.AnchorCount << ",\n"
                  << "  \"exteriorTriangles\": " << stats.ExteriorTriangles << ",\n"
                  << "  \"interiorTriangles\": " << stats.InteriorTriangles << ",\n"
                  << "  \"maxHullVertices\": " << stats.MaxHullVertices << ",\n"
                  << "  \"csrDirectedEdges\": " << stats.CsrDirectedEdges << ",\n"
                  << "  \"cookedHullBytes\": " << stats.CookedHullBytes << ",\n"
                  << "  \"uncompressedBytes\": " << stats.UncompressedBytes << ",\n"
                  << "  \"compressedBytes\": " << stats.CompressedBytes << "\n"
                  << "}\n";
    } else {
        std::cout << "DestructibleMesh: " << data.Name
                  << " mode=" << Kite::DestructibleMeshData::FractureModeToString(data.Mode)
                  << " seed=" << data.Seed
                  << " chunks=" << data.Chunks.size()
                  << " (anchors=" << stats.AnchorCount << ")"
                  << " tris(ext=" << stats.ExteriorTriangles << ", int=" << stats.InteriorTriangles << ")"
                  << " maxHullVerts=" << stats.MaxHullVertices
                  << " csrEdges=" << stats.CsrDirectedEdges
                  << " hullBytes=" << stats.CookedHullBytes
                  << " size=" << stats.CompressedBytes << "/" << stats.UncompressedBytes << " B\n";
    }
    return 0;
}

} // namespace KiteCookerCli
