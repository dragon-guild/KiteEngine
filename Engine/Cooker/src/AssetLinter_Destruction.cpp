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

#include <Kite/AssetDSL.hpp>
#include <Kite/AssetLinter.hpp>
#include <Kite/DestructibleMeshAsset.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <unordered_set>
#include <vector>

namespace Kite::Detail {
namespace {

    std::string LowerAsciiDestr(std::string_view sv) {
        std::string out(sv);
        std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return out;
    }

    std::string NormDestrKey(std::string_view raw) {
        std::string s(raw);
        for (char& c : s) {
            if (c == '\\') c = '/';
        }
        while (s.rfind("./", 0) == 0) s.erase(0, 2);
        while (!s.empty() && s.front() == '/') s.erase(0, 1);
        s = LowerAsciiDestr(s);
        if (s.rfind("assets/", 0) == 0) s.erase(0, 7);
        if (s.rfind("content/", 0) == 0) s.erase(0, 8);
        return s;
    }

    void PushDiag(std::vector<CookGraphDiagnostic>& out,
                  CookGraphDiagnosticSeverity sev,
                  const char* code,
                  const std::string& assetPath,
                  const std::string& msg) {
        out.push_back({ sev, code, assetPath, msg });
    }

} // namespace

void ValidateM70DestructionAssets(const CookSnapshot& snapshot,
                                  const CookGraph& /*graph*/,
                                  const AssetLintOptions& /*options*/,
                                  bool isShippingProfile,
                                  std::vector<CookGraphDiagnostic>& outDiagnostics) {
    std::unordered_set<std::string> knownFiles;
    knownFiles.reserve(snapshot.Files.size());
    for (const auto& f : snapshot.Files) {
        knownFiles.insert(NormDestrKey(f.RelativePath));
    }

    const CookGraphDiagnosticSeverity warnOrErr = isShippingProfile ? CookGraphDiagnosticSeverity::Error : CookGraphDiagnosticSeverity::Warning;

    for (const auto& file : snapshot.Files) {
        const std::string ext = LowerAsciiDestr(PathToUtf8(std::filesystem::path(file.RelativePath).extension()));
        if (ext != ".kiteasset") continue;
        if (AssetDSL::PeekAssetKindFromFile(file.AbsolutePath) != AssetKind::DestructibleMesh) continue;

        const std::string text = FileSystem::ReadTextFile(file.AbsolutePath);
        DestructibleMeshData meta{};
        std::string parseErr;
        if (!meta.DeserializeAssetDSL(text, &parseErr)) {
            PushDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "K001", file.RelativePath,
                     "Invalid DestructibleMesh DSL: " + parseErr);
            continue;
        }

        // K004: InteriorMaterialPath missing or unresolved
        if (meta.InteriorMaterialPath.empty()) {
            PushDiag(outDiagnostics, warnOrErr, "K004", file.RelativePath,
                     "DestructibleMesh has empty InteriorMaterialPath; cut faces will fall back to default shader tint.");
        } else {
            const std::string relNorm = NormDestrKey(meta.InteriorMaterialPath);
            const std::filesystem::path ownerDir = std::filesystem::path(file.RelativePath).parent_path();
            const std::string sibNorm = NormDestrKey(PathToUtf8((ownerDir / PathFromUtf8(meta.InteriorMaterialPath)).lexically_normal()));
            if (knownFiles.find(relNorm) == knownFiles.end() && knownFiles.find(sibNorm) == knownFiles.end()) {
                PushDiag(outDiagnostics, warnOrErr, "K004", file.RelativePath,
                         "DestructibleMesh InteriorMaterialPath not found in project snapshot: " + meta.InteriorMaterialPath);
            }
        }

        // K001: Missing, unreadable, or corrupt .fracbin sidecar
        if (meta.FracBinPath.empty()) {
            PushDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "K001", file.RelativePath,
                     "DestructibleMesh missing FracBinPath sidecar reference.");
            continue;
        }
        const std::filesystem::path fracPath = file.AbsolutePath.parent_path() / PathFromUtf8(meta.FracBinPath);
        std::error_code ec;
        if (!std::filesystem::exists(fracPath, ec)) {
            PushDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "K001", file.RelativePath,
                     "DestructibleMesh .fracbin sidecar missing: " + meta.FracBinPath);
            continue;
        }

        DestructibleFracHeader hdr{};
        uint64_t fracFileSize = 0ull;
        std::string hdrErr;
        if (DestructibleMeshData::InspectFracBinHeader(fracPath, hdr, fracFileSize, &hdrErr) &&
            hdr.MaxHullVertexCount > kDestructibleMaxHullVertices) {
            PushDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "K002", file.RelativePath,
                     "DestructibleMesh header maxHullVertexCount=" + std::to_string(hdr.MaxHullVertexCount) +
                         " exceeds max " + std::to_string(kDestructibleMaxHullVertices) + ".");
            continue;
        }

        DestructibleMeshData loaded{};
        std::string loadErr;
        if (!loaded.LoadFracBin(fracPath, &loadErr)) {
            if (LowerAsciiDestr(loadErr).find("hull") != std::string::npos ||
                loadErr.find("24") != std::string::npos) {
                PushDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "K002", file.RelativePath,
                         "DestructibleMesh chunk hull violates 24-vertex limit: " + loadErr);
            } else {
                PushDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "K001", file.RelativePath,
                         "DestructibleMesh .fracbin sidecar corrupt or unreadable: " + loadErr);
            }
            continue;
        }

        // K002: Chunk convex hull exceeds 24 vertices
        bool hullExceeded = false;
        for (const auto& c : loaded.Chunks) {
            if (c.HullVertexCount > kDestructibleMaxHullVertices) {
                hullExceeded = true;
                PushDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "K002", file.RelativePath,
                         "Chunk " + std::to_string(c.ChunkId) + " hull has " +
                             std::to_string(c.HullVertexCount) + " vertices (max " +
                             std::to_string(kDestructibleMaxHullVertices) + ").");
                break;
            }
        }
        (void)hullExceeded;

        // K003: Zero Anchor chunks
        uint32_t anchorCount = 0u;
        for (const auto& c : loaded.Chunks) {
            if (c.IsAnchor != 0u) ++anchorCount;
        }
        if (anchorCount == 0u) {
            PushDiag(outDiagnostics, warnOrErr, "K003", file.RelativePath,
                     "DestructibleMesh has 0 Anchor chunks; entire asset will detach on first qualifying impact.");
        }
    }
}

} // namespace Kite::Detail
