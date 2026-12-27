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

#include "MeshCli.hpp"

#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/AssetSerializer.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/Path.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectSerializer.hpp>
#include <Kite/SkeletalClusterData.hpp>
#include <Kite/SkeletalMeshLOD.hpp>
#include <Kite/SkeletalMorphTargets.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>

namespace KiteCookerCli {
namespace {

    std::string ToLowerAscii(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return s;
    }

    std::string JsonEscape(const std::string& s) {
        std::string out;
        out.reserve(s.size() + 4);
        for (unsigned char c : s) {
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (c < 0x20u) {
                        std::ostringstream oss;
                        oss << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(c);
                        out += oss.str();
                    } else {
                        out.push_back(static_cast<char>(c));
                    }
                    break;
            }
        }
        return out;
    }

    void AutoConfigureAssetDirectoryForMesh(const std::filesystem::path& explicitProjectPath,
                                            const std::filesystem::path& sampleAssetPath) {
        std::error_code ec;
        if (!explicitProjectPath.empty()) {
            auto proj = std::make_shared<Kite::Project>();
            Kite::ProjectSerializer ser(proj);
            if (ser.Deserialize(explicitProjectPath)) {
                Kite::Project::SetActive(proj);
                Kite::FileSystem::SetAssetDirectory(Kite::Project::GetAssetDirectory());
                return;
            }
        }
        std::filesystem::path cur = std::filesystem::absolute(sampleAssetPath, ec);
        if (ec) cur = sampleAssetPath;
        if (!std::filesystem::is_directory(cur, ec)) {
            cur = cur.parent_path();
        }
        for (int depth = 0; depth < 12 && !cur.empty(); ++depth) {
            for (const auto& entry : std::filesystem::directory_iterator(cur, ec)) {
                if (ec) break;
                if (entry.is_regular_file(ec) && ToLowerAscii(Kite::PathToUtf8(entry.path().extension())) == ".kiteproj") {
                    auto proj = std::make_shared<Kite::Project>();
                    Kite::ProjectSerializer ser(proj);
                    if (ser.Deserialize(entry.path())) {
                        Kite::Project::SetActive(proj);
                        Kite::FileSystem::SetAssetDirectory(Kite::Project::GetAssetDirectory());
                        return;
                    }
                }
            }
            ec.clear();
            if (ToLowerAscii(Kite::PathToUtf8(cur.filename())) == "content") {
                Kite::FileSystem::SetAssetDirectory(cur);
                return;
            }
            const auto parent = cur.parent_path();
            if (parent == cur) break;
            cur = parent;
        }
    }

    bool ShouldSkipDir(const std::filesystem::path& p) {
        const std::string name = ToLowerAscii(Kite::PathToUtf8(p.filename()));
        return name == "intermediate" || name == ".git" || name == "binaries" || name == "saved" || name == ".cache";
    }

    bool IsModelPackageManifest(const std::filesystem::path& path) {
        std::ifstream in(path);
        if (!in.is_open()) return false;
        std::string line;
        for (int i = 0; i < 10 && std::getline(in, line); ++i) {
            if (line.starts_with("Package:") || line.find("AssetType: ModelPackage") != std::string::npos) {
                return true;
            }
        }
        return false;
    }

    const char* DeformationSupportToString(Kite::SkeletalDeformationSupport s) {
        switch (s) {
            case Kite::SkeletalDeformationSupport::RigidOrLinearBlendSkinning: return "RigidOrLBS";
            case Kite::SkeletalDeformationSupport::MorphTargets: return "MorphTargets";
            case Kite::SkeletalDeformationSupport::UnsupportedMorphTargets: return "UnsupportedMorphTargets";
            case Kite::SkeletalDeformationSupport::UnsupportedCustomDeformer: return "UnsupportedCustomDeformer";
            default: return "Unknown";
        }
    }

    const char* SkinningModeToString(Kite::SkinningMode m) {
        switch (m) {
            case Kite::SkinningMode::LBS: return "LBS";
            case Kite::SkinningMode::DualQuaternion: return "DualQuaternion";
            case Kite::SkinningMode::HybridLBSDQS: return "HybridLBSDQS";
            default: return "Unknown";
        }
    }

    std::filesystem::path ResolveSkelGeomDiskPath(const Kite::SkeletalMeshDefinition& def,
                                                  const std::filesystem::path& meshAssetPath) {
        if (def.GeometryRef.empty()) return {};
        std::error_code ec;
        const std::filesystem::path refPath = Kite::PathFromUtf8(def.GeometryRef);
        if (refPath.is_absolute() && std::filesystem::exists(refPath, ec)) return refPath;
        const auto sib = (meshAssetPath.parent_path() / refPath).lexically_normal();
        if (std::filesystem::exists(sib, ec)) return sib;
        const std::string resolved = Kite::ResolveAnimationReference(def.GeometryRef, Kite::PathToUtf8(meshAssetPath));
        if (!resolved.empty() && std::filesystem::exists(Kite::PathFromUtf8(resolved), ec)) {
            return Kite::PathFromUtf8(resolved);
        }
        const auto nameOnly = (meshAssetPath.parent_path() / refPath.filename()).lexically_normal();
        if (std::filesystem::exists(nameOnly, ec)) return nameOnly;
        return {};
    }

} // namespace

int HandleMeshInspect(const std::vector<std::string>& args) {
    std::filesystem::path meshPath;
    std::filesystem::path projectPath;
    std::string format = "text";

    auto needVal = [&](size_t& i, const std::string& flag, std::string& out) -> bool {
        if (i + 1 >= args.size()) {
            std::cerr << "KiteCooker mesh-inspect error: Missing value for '" << flag << "'\n";
            return false;
        }
        out = args[++i];
        return true;
    };

    for (size_t i = 0; i < args.size(); ++i) {
        const auto& arg = args[i];
        if (arg == "--project") {
            std::string v; if (!needVal(i, arg, v)) return 2;
            projectPath = Kite::PathFromUtf8(v);
        } else if (arg == "--format") {
            std::string v; if (!needVal(i, arg, v)) return 2;
            format = ToLowerAscii(v);
            if (format != "text" && format != "json") {
                std::cerr << "KiteCooker mesh-inspect error: Invalid --format (expected text|json)\n";
                return 2;
            }
        } else if (!arg.empty() && arg[0] != '-' && meshPath.empty()) {
            meshPath = Kite::PathFromUtf8(arg);
        } else {
            std::cerr << "KiteCooker mesh-inspect error: Unknown option '" << arg << "'\n";
            return 2;
        }
    }

    if (meshPath.empty()) {
        std::cerr << "Usage: KiteCooker mesh-inspect <mesh.kiteasset> [--project <p.kiteproj>] [--format text|json]\n";
        return 2;
    }

    if (format == "json") {
        Kite::Log::SetCoreLevel(Kite::LogLevel::Off);
        Kite::Log::SetClientLevel(Kite::LogLevel::Off);
    }

    AutoConfigureAssetDirectoryForMesh(projectPath, meshPath);

    std::error_code ec;
    if (!std::filesystem::exists(meshPath, ec)) {
        std::cerr << "KiteCooker mesh-inspect error: File not found: " << Kite::PathToUtf8(meshPath) << "\n";
        return 1;
    }

    if (IsModelPackageManifest(meshPath)) {
        auto pkg = Kite::AssetSerializer::LoadPackage(meshPath);
        if (!pkg.Success) {
            std::cerr << "KiteCooker mesh-inspect error: Failed loading ModelPackage\n";
            return 1;
        }
        if (format == "json") {
            std::cout << "{\n"
                      << "  \"kind\": \"ModelPackage\",\n"
                      << "  \"name\": \"" << JsonEscape(pkg.Name) << "\",\n"
                      << "  \"boundingSize\": [" << pkg.BoundingSize.x << "," << pkg.BoundingSize.y << "," << pkg.BoundingSize.z << "],\n"
                      << "  \"partCount\": " << pkg.Parts.size() << ",\n"
                      << "  \"parts\": [\n";
            for (size_t i = 0; i < pkg.Parts.size(); ++i) {
                const auto& pt = pkg.Parts[i];
                if (i) std::cout << ",\n";
                std::cout << "    {\"name\": \"" << JsonEscape(pt.Name)
                          << "\", \"path\": \"" << JsonEscape(pt.RelativePath)
                          << "\", \"vertexCount\": " << pt.LoadedMesh.SourceData.Vertices.size()
                          << ", \"triangleCount\": " << (pt.LoadedMesh.SourceData.Indices.size() / 3u) << "}";
            }
            std::cout << "\n  ]\n}\n";
        } else {
            std::cout << "ModelPackage: " << pkg.Name << " (" << pkg.Parts.size() << " parts)\n"
                      << "  Bounds: (" << pkg.BoundingSize.x << ", " << pkg.BoundingSize.y << ", " << pkg.BoundingSize.z << ")\n";
            for (const auto& pt : pkg.Parts) {
                std::cout << "  - " << pt.Name << " (" << pt.RelativePath << "): "
                          << pt.LoadedMesh.SourceData.Vertices.size() << " verts, "
                          << (pt.LoadedMesh.SourceData.Indices.size() / 3u) << " tris\n";
            }
        }
        return 0;
    }

    Kite::KiteMeshSource src;
    if (!Kite::AssetSerializer::LoadFromKiteText(meshPath, src)) {
        std::cerr << "KiteCooker mesh-inspect error: Failed loading static mesh: " << Kite::PathToUtf8(meshPath) << "\n";
        return 1;
    }

    const uint64_t textBytes = std::filesystem::file_size(meshPath, ec);
    uint64_t sidecarBytes = 0u;
    if (!src.GeometryRef.empty()) {
        const auto binPath = Kite::AssetSerializer::ResolveMeshSidecarPath(meshPath, src.GeometryRef);
        if (std::filesystem::exists(binPath, ec)) sidecarBytes = std::filesystem::file_size(binPath, ec);
    }
    const auto cachePath = Kite::AssetSerializer::GetCachePathFor(meshPath);
    const uint64_t cacheBytes = std::filesystem::exists(cachePath, ec) ? std::filesystem::file_size(cachePath, ec) : 0u;

    glm::vec3 minV(0.0f), maxV(0.0f);
    if (!src.Vertices.empty()) {
        minV = glm::vec3(std::numeric_limits<float>::max());
        maxV = glm::vec3(-std::numeric_limits<float>::max());
        for (const auto& v : src.Vertices) {
            minV = glm::min(minV, v);
            maxV = glm::max(maxV, v);
        }
    }

    if (format == "json") {
        std::cout << "{\n"
                  << "  \"kind\": \"Mesh\",\n"
                  << "  \"name\": \"" << JsonEscape(src.Name) << "\",\n"
                  << "  \"geometryRef\": \"" << JsonEscape(src.GeometryRef) << "\",\n"
                  << "  \"textBytes\": " << textBytes << ",\n"
                  << "  \"sidecarBytes\": " << sidecarBytes << ",\n"
                  << "  \"cacheBytes\": " << cacheBytes << ",\n"
                  << "  \"vertexCount\": " << src.Vertices.size() << ",\n"
                  << "  \"normalCount\": " << src.Normals.size() << ",\n"
                  << "  \"uvCount\": " << src.UVs.size() << ",\n"
                  << "  \"triangleCount\": " << (src.Indices.size() / 3u) << ",\n"
                  << "  \"boundsMin\": [" << minV.x << "," << minV.y << "," << minV.z << "],\n"
                  << "  \"boundsMax\": [" << maxV.x << "," << maxV.y << "," << maxV.z << "],\n"
                  << "  \"boundingSize\": [" << src.BoundingSize.x << "," << src.BoundingSize.y << "," << src.BoundingSize.z << "],\n"
                  << "  \"patternMode\": " << src.PatternMode << ",\n"
                  << "  \"tileScale\": " << src.TileScale << "\n"
                  << "}\n";
        return 0;
    }

    std::cout << "Mesh: " << src.Name << "\n"
              << "  File:        " << Kite::PathToUtf8(meshPath) << " (" << textBytes << " B)\n"
              << "  GeometryRef: " << (src.GeometryRef.empty() ? "<inline>" : src.GeometryRef);
    if (!src.GeometryRef.empty()) std::cout << " (" << sidecarBytes << " B)";
    std::cout << "\n"
              << "  Cache:       " << cacheBytes << " B (.cache/*.kitebin)\n"
              << "  Geometry:    " << src.Vertices.size() << " verts, "
              << (src.Indices.size() / 3u) << " tris, "
              << "normals=" << src.Normals.size() << ", uvs=" << src.UVs.size() << "\n"
              << std::fixed << std::setprecision(4)
              << "  BoundsMin:   (" << minV.x << ", " << minV.y << ", " << minV.z << ")\n"
              << "  BoundsMax:   (" << maxV.x << ", " << maxV.y << ", " << maxV.z << ")\n"
              << "  BoundsSize:  (" << src.BoundingSize.x << ", " << src.BoundingSize.y << ", " << src.BoundingSize.z << ")\n"
              << "  Surface:     patternMode=" << src.PatternMode << " tileScale=" << src.TileScale << "\n";
    return 0;
}

int HandleMeshUnpack(const std::vector<std::string>& args) {
    std::filesystem::path meshPath;
    std::filesystem::path outPath;
    std::filesystem::path projectPath;
    bool inPlace = false;

    auto needVal = [&](size_t& i, const std::string& flag, std::string& out) -> bool {
        if (i + 1 >= args.size()) {
            std::cerr << "KiteCooker mesh-unpack error: Missing value for '" << flag << "'\n";
            return false;
        }
        out = args[++i];
        return true;
    };

    for (size_t i = 0; i < args.size(); ++i) {
        const auto& arg = args[i];
        if (arg == "--out") {
            std::string v; if (!needVal(i, arg, v)) return 2;
            outPath = Kite::PathFromUtf8(v);
        } else if (arg == "--project") {
            std::string v; if (!needVal(i, arg, v)) return 2;
            projectPath = Kite::PathFromUtf8(v);
        } else if (arg == "--in-place") {
            inPlace = true;
        } else if (!arg.empty() && arg[0] != '-' && meshPath.empty()) {
            meshPath = Kite::PathFromUtf8(arg);
        } else {
            std::cerr << "KiteCooker mesh-unpack error: Unknown option '" << arg << "'\n";
            return 2;
        }
    }

    if (meshPath.empty() || (!inPlace && outPath.empty())) {
        std::cerr << "Usage: KiteCooker mesh-unpack <mesh.kiteasset> (--out <file.kiteasset> | --in-place) [--project <p.kiteproj>]\n";
        return 2;
    }

    AutoConfigureAssetDirectoryForMesh(projectPath, meshPath);

    Kite::KiteMeshSource src;
    if (!Kite::AssetSerializer::LoadFromKiteText(meshPath, src)) {
        std::cerr << "KiteCooker mesh-unpack error: Failed loading mesh\n";
        return 1;
    }

    const std::filesystem::path target = inPlace ? meshPath : outPath;
    if (!target.parent_path().empty()) {
        std::error_code ec;
        std::filesystem::create_directories(target.parent_path(), ec);
    }
    if (!Kite::AssetSerializer::SaveToKiteTextInline(target, src)) {
        std::cerr << "KiteCooker mesh-unpack error: Failed writing unpacked mesh\n";
        return 1;
    }

    std::cout << "Unpacked " << src.Vertices.size() << " verts (" << (src.Indices.size() / 3u)
              << " tris) -> " << Kite::PathToUtf8(target) << "\n";
    return 0;
}

int HandleMeshPack(const std::vector<std::string>& args) {
    std::filesystem::path inputPath;
    std::filesystem::path outPath;
    std::filesystem::path dirPath;
    std::filesystem::path projectPath;
    bool recursive = false;
    bool force = false;

    auto needVal = [&](size_t& i, const std::string& flag, std::string& out) -> bool {
        if (i + 1 >= args.size()) {
            std::cerr << "KiteCooker mesh-pack error: Missing value for '" << flag << "'\n";
            return false;
        }
        out = args[++i];
        return true;
    };

    for (size_t i = 0; i < args.size(); ++i) {
        const auto& arg = args[i];
        if (arg == "--out") {
            std::string v; if (!needVal(i, arg, v)) return 2;
            outPath = Kite::PathFromUtf8(v);
        } else if (arg == "--dir") {
            std::string v; if (!needVal(i, arg, v)) return 2;
            dirPath = Kite::PathFromUtf8(v);
        } else if (arg == "--project") {
            std::string v; if (!needVal(i, arg, v)) return 2;
            projectPath = Kite::PathFromUtf8(v);
        } else if (arg == "--recursive") {
            recursive = true;
        } else if (arg == "--force") {
            force = true;
        } else if (!arg.empty() && arg[0] != '-' && inputPath.empty()) {
            inputPath = Kite::PathFromUtf8(arg);
        } else {
            std::cerr << "KiteCooker mesh-pack error: Unknown option '" << arg << "'\n";
            return 2;
        }
    }

    if (!dirPath.empty()) {
        std::error_code ec;
        if (!std::filesystem::exists(dirPath, ec) || !std::filesystem::is_directory(dirPath, ec)) {
            std::cerr << "KiteCooker mesh-pack error: Directory not found: " << Kite::PathToUtf8(dirPath) << "\n";
            return 2;
        }
        AutoConfigureAssetDirectoryForMesh(projectPath, dirPath);

        std::vector<std::filesystem::path> meshFiles;
        auto visitEntry = [&](const std::filesystem::directory_entry& entry) {
            if (!entry.is_regular_file(ec)) return;
            const auto& p = entry.path();
            if (ToLowerAscii(Kite::PathToUtf8(p.extension())) == ".kiteasset" &&
                Kite::AssetDSL::PeekAssetKindFromFile(Kite::PathToUtf8(p)) == Kite::AssetKind::Mesh &&
                !IsModelPackageManifest(p)) {
                meshFiles.push_back(p);
            }
        };
        if (recursive) {
            std::filesystem::recursive_directory_iterator it(
                dirPath, std::filesystem::directory_options::skip_permission_denied, ec);
            const std::filesystem::recursive_directory_iterator end;
            while (!ec && it != end) {
                if (it->is_directory(ec)) {
                    if (ShouldSkipDir(it->path())) it.disable_recursion_pending();
                    it.increment(ec);
                    continue;
                }
                visitEntry(*it);
                it.increment(ec);
            }
        } else {
            for (const auto& entry : std::filesystem::directory_iterator(dirPath, ec)) {
                visitEntry(entry);
            }
        }

        size_t converted = 0, skipped = 0, failed = 0;
        uint64_t bytesBefore = 0, bytesAfter = 0;
        for (const auto& p : meshFiles) {
            if (!force && !Kite::AssetSerializer::PeekMeshGeometryRef(p).empty()) {
                ++skipped;
                continue;
            }
            const uint64_t beforeSize = std::filesystem::file_size(p, ec);
            Kite::KiteMeshSource src;
            if (!Kite::AssetSerializer::LoadFromKiteText(p, src)) {
                std::cerr << "  [FAIL load] " << Kite::PathToUtf8(p) << "\n";
                ++failed;
                continue;
            }
            const size_t vCnt = src.Vertices.size();
            const size_t nCnt = src.Normals.size();
            const size_t uvCnt = src.UVs.size();
            const size_t iCnt = src.Indices.size();

            src.GeometryRef = Kite::PathToUtf8(p.stem()) + ".meshbin";
            if (!Kite::AssetSerializer::SaveToKiteTextWithSidecar(p, src)) {
                std::cerr << "  [FAIL save] " << Kite::PathToUtf8(p) << "\n";
                ++failed;
                continue;
            }
            Kite::KiteMeshSource verify;
            if (!Kite::AssetSerializer::LoadFromKiteText(p, verify) ||
                verify.Vertices.size() != vCnt || verify.Normals.size() != nCnt ||
                verify.UVs.size() != uvCnt || verify.Indices.size() != iCnt) {
                std::cerr << "  [FAIL verify] " << Kite::PathToUtf8(p) << "\n";
                ++failed;
                continue;
            }
            const uint64_t afterText = std::filesystem::file_size(p, ec);
            const auto binP = Kite::AssetSerializer::ResolveMeshSidecarPath(p, verify.GeometryRef);
            const uint64_t afterBin = std::filesystem::exists(binP, ec) ? std::filesystem::file_size(binP, ec) : 0u;
            bytesBefore += beforeSize;
            bytesAfter += afterText + afterBin;
            ++converted;
        }

        const double mbBefore = static_cast<double>(bytesBefore) / (1024.0 * 1024.0);
        const double mbAfter = static_cast<double>(bytesAfter) / (1024.0 * 1024.0);
        const double ratio = (bytesAfter > 0) ? (static_cast<double>(bytesBefore) / static_cast<double>(bytesAfter)) : 1.0;
        std::cout << "mesh-pack --dir summary: converted=" << converted
                  << " skipped=" << skipped
                  << " failed=" << failed
                  << " size=" << std::fixed << std::setprecision(2)
                  << mbBefore << " MB -> " << mbAfter << " MB"
                  << " (" << std::setprecision(1) << ratio << "x)\n";
        return (failed == 0) ? 0 : 1;
    }

    if (inputPath.empty()) {
        std::cerr << "Usage:\n"
                  << "  KiteCooker mesh-pack <mesh.kiteasset> [--out <target.kiteasset>] [--project <p.kiteproj>]\n"
                  << "  KiteCooker mesh-pack --dir <folder> [--recursive] [--force] [--project <p.kiteproj>]\n";
        return 2;
    }

    AutoConfigureAssetDirectoryForMesh(projectPath, inputPath);

    Kite::KiteMeshSource src;
    if (!Kite::AssetSerializer::LoadFromKiteText(inputPath, src)) {
        std::cerr << "KiteCooker mesh-pack error: Failed loading mesh\n";
        return 1;
    }
    const size_t vCnt = src.Vertices.size();
    const size_t iCnt = src.Indices.size();

    const std::filesystem::path dest = outPath.empty() ? inputPath : outPath;
    if (!dest.parent_path().empty()) {
        std::error_code ec;
        std::filesystem::create_directories(dest.parent_path(), ec);
    }
    src.GeometryRef = Kite::PathToUtf8(dest.stem()) + ".meshbin";
    if (!Kite::AssetSerializer::SaveToKiteTextWithSidecar(dest, src)) {
        std::cerr << "KiteCooker mesh-pack error: Failed writing packed mesh\n";
        return 1;
    }
    Kite::KiteMeshSource verify;
    if (!Kite::AssetSerializer::LoadFromKiteText(dest, verify) ||
        verify.Vertices.size() != vCnt || verify.Indices.size() != iCnt) {
        std::cerr << "KiteCooker mesh-pack error: Round-trip verification failed\n";
        return 1;
    }
    std::cout << "Packed " << verify.Vertices.size() << " verts (" << (verify.Indices.size() / 3u)
              << " tris) -> " << Kite::PathToUtf8(dest) << " + " << verify.GeometryRef << "\n";
    return 0;
}

int HandleSkelInspect(const std::vector<std::string>& args) {
    std::filesystem::path meshAssetPath;
    std::filesystem::path projectPath;
    bool showBones = false;
    std::string format = "text";

    auto needVal = [&](size_t& i, const std::string& flag, std::string& out) -> bool {
        if (i + 1 >= args.size()) {
            std::cerr << "KiteCooker skel-inspect error: Missing value for '" << flag << "'\n";
            return false;
        }
        out = args[++i];
        return true;
    };

    for (size_t i = 0; i < args.size(); ++i) {
        const auto& arg = args[i];
        if (arg == "--project") {
            std::string v; if (!needVal(i, arg, v)) return 2;
            projectPath = Kite::PathFromUtf8(v);
        } else if (arg == "--bones") {
            showBones = true;
        } else if (arg == "--format") {
            std::string v; if (!needVal(i, arg, v)) return 2;
            format = ToLowerAscii(v);
            if (format != "text" && format != "json") {
                std::cerr << "KiteCooker skel-inspect error: Invalid --format (expected text|json)\n";
                return 2;
            }
        } else if (!arg.empty() && arg[0] != '-' && meshAssetPath.empty()) {
            meshAssetPath = Kite::PathFromUtf8(arg);
        } else {
            std::cerr << "KiteCooker skel-inspect error: Unknown option '" << arg << "'\n";
            return 2;
        }
    }

    if (meshAssetPath.empty()) {
        std::cerr << "Usage: KiteCooker skel-inspect <skeletal_mesh.kiteasset> [--project <p.kiteproj>] [--bones] [--format text|json]\n";
        return 2;
    }

    if (format == "json") {
        Kite::Log::SetCoreLevel(Kite::LogLevel::Off);
        Kite::Log::SetClientLevel(Kite::LogLevel::Off);
    }

    AutoConfigureAssetDirectoryForMesh(projectPath, meshAssetPath);

    std::string err;
    Kite::SkeletalMeshDefinition def;
    if (!Kite::AnimationAssetCodec::LoadSkeletalMesh(Kite::PathToUtf8(meshAssetPath), def, &err)) {
        std::cerr << "KiteCooker skel-inspect error: " << (err.empty() ? "Failed loading SkeletalMesh" : err) << "\n";
        return 1;
    }

    const auto geomPath = ResolveSkelGeomDiskPath(def, meshAssetPath);
    if (geomPath.empty()) {
        std::cerr << "KiteCooker skel-inspect error: Missing .skelgeom referenced by '" << def.GeometryRef << "'\n";
        return 1;
    }

    Kite::SkeletalMeshData geom;
    std::string geomSig;
    if (!Kite::AnimationAssetCodec::LoadSkeletalMeshGeometry(Kite::PathToUtf8(geomPath), geom, &geomSig, &err)) {
        std::cerr << "KiteCooker skel-inspect error: " << (err.empty() ? "Failed loading .skelgeom" : err) << "\n";
        return 1;
    }

    Kite::SkeletonDefinition skelDef;
    bool hasSkel = false;
    if (!def.SkeletonRef.empty()) {
        const std::string skelPath = Kite::ResolveAnimationReference(def.SkeletonRef, Kite::PathToUtf8(meshAssetPath));
        if (!skelPath.empty() && Kite::FileSystem::Exists(skelPath)) {
            hasSkel = Kite::AnimationAssetCodec::LoadSkeleton(skelPath, skelDef, nullptr);
        }
    }

    std::error_code ec;
    const uint64_t textBytes = std::filesystem::file_size(meshAssetPath, ec);
    const uint64_t geomBytes = std::filesystem::file_size(geomPath, ec);
    const glm::vec3 size = geom.BoundsMax - geom.BoundsMin;
    const size_t lodCount = geom.LODChain ? geom.LODChain->Levels.size() : 0u;
    const size_t morphCount = geom.MorphData ? geom.MorphData->Targets.size() : 0u;
    const size_t clusterCount = geom.ClusterData ? geom.ClusterData->Clusters.size() : 0u;

    if (format == "json") {
        std::cout << "{\n"
                  << "  \"name\": \"" << JsonEscape(def.Name) << "\",\n"
                  << "  \"id\": \"" << JsonEscape(def.Id) << "\",\n"
                  << "  \"skeletonRef\": \"" << JsonEscape(def.SkeletonRef) << "\",\n"
                  << "  \"geometryRef\": \"" << JsonEscape(def.GeometryRef) << "\",\n"
                  << "  \"signature\": \"" << JsonEscape(geomSig) << "\",\n"
                  << "  \"textBytes\": " << textBytes << ",\n"
                  << "  \"skelgeomBytes\": " << geomBytes << ",\n"
                  << "  \"vertexCount\": " << geom.Vertices.size() << ",\n"
                  << "  \"triangleCount\": " << (geom.Indices.size() / 3u) << ",\n"
                  << "  \"boundsMin\": [" << geom.BoundsMin.x << "," << geom.BoundsMin.y << "," << geom.BoundsMin.z << "],\n"
                  << "  \"boundsMax\": [" << geom.BoundsMax.x << "," << geom.BoundsMax.y << "," << geom.BoundsMax.z << "],\n"
                  << "  \"boundsSize\": [" << size.x << "," << size.y << "," << size.z << "],\n"
                  << "  \"deformationSupport\": \"" << DeformationSupportToString(geom.DeformationSupport) << "\",\n"
                  << "  \"skinningMode\": \"" << SkinningModeToString(geom.PreferredSkinningMode) << "\",\n"
                  << "  \"boneCount\": " << (hasSkel ? skelDef.Bones.size() : 0u) << ",\n"
                  << "  \"clusterCount\": " << clusterCount << ",\n"
                  << "  \"submeshes\": [\n";
        for (size_t i = 0; i < geom.Submeshes.size(); ++i) {
            const auto& sm = geom.Submeshes[i];
            std::string slotName, matRef;
            if (sm.MaterialSlot < def.MaterialSlots.size()) {
                slotName = def.MaterialSlots[sm.MaterialSlot].Name;
                matRef = def.MaterialSlots[sm.MaterialSlot].DefaultMaterialRef;
            }
            if (i) std::cout << ",\n";
            std::cout << "    {\"index\": " << i
                      << ", \"firstIndex\": " << sm.FirstIndex
                      << ", \"triangleCount\": " << (sm.IndexCount / 3u)
                      << ", \"materialSlot\": " << sm.MaterialSlot
                      << ", \"slotName\": \"" << JsonEscape(slotName)
                      << "\", \"materialRef\": \"" << JsonEscape(matRef) << "\"}";
        }
        std::cout << "\n  ],\n  \"lods\": [\n";
        for (size_t i = 0; i < lodCount; ++i) {
            const auto& lv = geom.LODChain->Levels[i];
            if (i) std::cout << ",\n";
            std::cout << "    {\"level\": " << lv.LevelIndex
                      << ", \"triangles\": " << lv.TriangleCount()
                      << ", \"vertices\": " << lv.Vertices.size()
                      << ", \"activeBones\": " << lv.ActiveBoneCount << "}";
        }
        std::cout << "\n  ],\n  \"morphTargets\": [";
        for (size_t i = 0; i < morphCount; ++i) {
            if (i) std::cout << ", ";
            std::cout << "\"" << JsonEscape(geom.MorphData->Targets[i].Name) << "\"";
        }
        std::cout << "]";
        if (showBones && hasSkel) {
            std::cout << ",\n  \"bones\": [";
            for (size_t i = 0; i < skelDef.Bones.size(); ++i) {
                if (i) std::cout << ", ";
                std::cout << "\"" << JsonEscape(skelDef.Bones[i].Name) << "\"";
            }
            std::cout << "]";
        }
        std::cout << "\n}\n";
        return 0;
    }

    std::cout << "SkeletalMesh: " << def.Name << " (" << def.Id << ")\n"
              << "  File:        " << Kite::PathToUtf8(meshAssetPath) << " (" << textBytes << " B)\n"
              << "  GeometryRef: " << def.GeometryRef << " (" << geomBytes << " B)\n"
              << "  SkeletonRef: " << def.SkeletonRef << " (sig=" << geomSig << ", bones=" << (hasSkel ? skelDef.Bones.size() : 0u) << ")\n"
              << "  Geometry:    " << geom.Vertices.size() << " verts, " << (geom.Indices.size() / 3u) << " tris, "
              << "clusters=" << clusterCount << ", morphs=" << morphCount << "\n"
              << "  Deform:      " << DeformationSupportToString(geom.DeformationSupport)
              << ", skinning=" << SkinningModeToString(geom.PreferredSkinningMode) << "\n"
              << std::fixed << std::setprecision(4)
              << "  BoundsMin:   (" << geom.BoundsMin.x << ", " << geom.BoundsMin.y << ", " << geom.BoundsMin.z << ")\n"
              << "  BoundsMax:   (" << geom.BoundsMax.x << ", " << geom.BoundsMax.y << ", " << geom.BoundsMax.z << ")\n"
              << "  Submeshes (" << geom.Submeshes.size() << "):\n";
    for (size_t i = 0; i < geom.Submeshes.size(); ++i) {
        const auto& sm = geom.Submeshes[i];
        std::string slotName = (sm.MaterialSlot < def.MaterialSlots.size()) ? def.MaterialSlots[sm.MaterialSlot].Name : "";
        std::string matRef = (sm.MaterialSlot < def.MaterialSlots.size()) ? def.MaterialSlots[sm.MaterialSlot].DefaultMaterialRef : "";
        std::cout << "    [" << i << "] slot=" << sm.MaterialSlot << " (" << slotName << ") "
                  << (sm.IndexCount / 3u) << " tris  mat=" << matRef << "\n";
    }
    if (lodCount > 0u) {
        std::cout << "  LODs (" << lodCount << "):\n";
        for (const auto& lv : geom.LODChain->Levels) {
            std::cout << "    LOD" << lv.LevelIndex << ": " << lv.TriangleCount() << " tris, "
                      << lv.Vertices.size() << " verts, activeBones=" << lv.ActiveBoneCount << "\n";
        }
    }
    if (morphCount > 0u) {
        std::cout << "  MorphTargets (" << morphCount << "):";
        for (const auto& mt : geom.MorphData->Targets) std::cout << " " << mt.Name;
        std::cout << "\n";
    }
    if (showBones && hasSkel) {
        std::cout << "  Bones (" << skelDef.Bones.size() << "):\n";
        for (size_t i = 0; i < skelDef.Bones.size(); ++i) {
            std::cout << "    [" << i << "] " << skelDef.Bones[i].Name
                      << " (parent=" << skelDef.Bones[i].ParentID << ")\n";
        }
    }
    return 0;
}

int HandleSkelCookClusters(const std::vector<std::string>& args) {
    std::filesystem::path meshAssetPath;
    std::filesystem::path projectPath;

    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "--project") {
            if (i + 1 >= args.size()) {
                std::cerr << "KiteCooker skel-cook-clusters error: Missing value for '--project'\n";
                return 2;
            }
            projectPath = Kite::PathFromUtf8(args[++i]);
        } else if (!arg.empty() && arg[0] != '-' && meshAssetPath.empty()) {
            meshAssetPath = Kite::PathFromUtf8(arg);
        } else {
            std::cerr << "KiteCooker skel-cook-clusters error: Unknown option '" << arg << "'\n";
            return 2;
        }
    }

    if (meshAssetPath.empty()) {
        std::cerr << "Usage: KiteCooker skel-cook-clusters <skeletal_mesh.kiteasset> [--project <p.kiteproj>]\n";
        return 2;
    }

    AutoConfigureAssetDirectoryForMesh(projectPath, meshAssetPath);

    std::string err;
    Kite::SkeletalMeshDefinition def;
    if (!Kite::AnimationAssetCodec::LoadSkeletalMesh(Kite::PathToUtf8(meshAssetPath), def, &err)) {
        std::cerr << "KiteCooker skel-cook-clusters error: " << (err.empty() ? "Failed loading SkeletalMesh" : err) << "\n";
        return 1;
    }

    const auto geomPath = ResolveSkelGeomDiskPath(def, meshAssetPath);
    if (geomPath.empty()) {
        std::cerr << "KiteCooker skel-cook-clusters error: Missing .skelgeom referenced by '" << def.GeometryRef << "'\n";
        return 1;
    }

    Kite::SHA256Digest productKey{};
    {
        std::ifstream fin(geomPath, std::ios::binary);
        if (fin.is_open()) {
            std::vector<uint8_t> raw((std::istreambuf_iterator<char>(fin)), std::istreambuf_iterator<char>());
            Kite::SectionedBinaryReader reader;
            if (reader.Parse(raw, "SKLG")) {
                productKey = reader.ProductKey();
            }
        }
    }

    Kite::SkeletalMeshData geom;
    std::string geomSig;
    if (!Kite::AnimationAssetCodec::LoadSkeletalMeshGeometry(Kite::PathToUtf8(geomPath), geom, &geomSig, &err)) {
        std::cerr << "KiteCooker skel-cook-clusters error: " << (err.empty() ? "Failed loading .skelgeom" : err) << "\n";
        return 1;
    }

    // Clear stale clusters so EncodeGeometryWithLODs rebuilds SCLU while preserving existing LODChain and MorphData.
    geom.ClusterData.reset();
    std::vector<uint8_t> outBytes;
    Kite::SkeletalClusterData builtClusters;
    if (!Kite::AnimationAssetCodec::EncodeGeometryWithLODs(
            geom, geomSig, productKey, Kite::SkeletalMeshLODProfile{}, /*generateLODs=*/false,
            outBytes, &err, nullptr, /*generateClusters=*/true, &builtClusters)) {
        std::cerr << "KiteCooker skel-cook-clusters error: "
                  << (err.empty() ? "Failed building/encoding SCLU clusters" : err) << "\n";
        return 1;
    }

    const std::filesystem::path tmpPath = geomPath.parent_path() / (geomPath.filename().string() + ".tmp");
    {
        std::ofstream fout(tmpPath, std::ios::binary | std::ios::trunc);
        if (!fout.is_open()) {
            std::cerr << "KiteCooker skel-cook-clusters error: Failed opening temp output '"
                      << Kite::PathToUtf8(tmpPath) << "'\n";
            return 1;
        }
        fout.write(reinterpret_cast<const char*>(outBytes.data()), static_cast<std::streamsize>(outBytes.size()));
        fout.flush();
        if (!fout.good()) {
            fout.close();
            std::error_code rmEc;
            std::filesystem::remove(tmpPath, rmEc);
            std::cerr << "KiteCooker skel-cook-clusters error: Failed writing temp output '"
                      << Kite::PathToUtf8(tmpPath) << "'\n";
            return 1;
        }
    }

    std::error_code ec;
    std::filesystem::rename(tmpPath, geomPath, ec);
    if (ec) {
        std::error_code rmEc;
        std::filesystem::remove(geomPath, rmEc);
        ec.clear();
        std::filesystem::rename(tmpPath, geomPath, ec);
        if (ec) {
            std::filesystem::remove(tmpPath, rmEc);
            std::cerr << "KiteCooker skel-cook-clusters error: Failed replacing '"
                      << Kite::PathToUtf8(geomPath) << "': " << ec.message() << "\n";
            return 1;
        }
    }

    auto alignUp64 = [](uint64_t v, uint64_t align) -> uint64_t {
        return (v + (align - 1ull)) & ~(align - 1ull);
    };
    const uint64_t vertBytes = alignUp64(static_cast<uint64_t>(builtClusters.SourceVertexCount) * 64ull, 64ull);
    const uint64_t prevPosBytes = alignUp64(static_cast<uint64_t>(builtClusters.SourceVertexCount) * 16ull, 64ull);
    const uint64_t cbvhPayload =
        64ull +
        alignUp64(static_cast<uint64_t>(builtClusters.BVHNodes.size()) * 256ull, 64ull) +
        alignUp64(static_cast<uint64_t>(builtClusters.BVHClusterIndices.size()) * 4ull, 16ull) +
        alignUp64(static_cast<uint64_t>(builtClusters.Clusters.size()) * 96ull, 16ull) +
        alignUp64(static_cast<uint64_t>(builtClusters.Clusters.size()) * 4ull, 16ull) +
        alignUp64(static_cast<uint64_t>(builtClusters.ClusterLocalTriangles.size()) * 4ull, 64ull);
    const uint64_t singleSlotBytes = vertBytes + prevPosBytes + alignUp64(cbvhPayload, 64ull);
    const uint64_t threeSlotBytes = 3ull * singleSlotBytes;
    const double singleMB = static_cast<double>(singleSlotBytes) / (1024.0 * 1024.0);
    const double threeMB = static_cast<double>(threeSlotBytes) / (1024.0 * 1024.0);
    const uint64_t recBudgetMB = (threeSlotBytes + (1024ull * 1024ull) - 1ull) / (1024ull * 1024ull);

    std::cout << "Cooked SCLU clusters for '" << def.Name << "' -> " << Kite::PathToUtf8(geomPath) << "\n"
              << "  OutputSize:   " << outBytes.size() << " B\n"
              << "  Clusters:     " << builtClusters.Clusters.size() << "\n"
              << "  BVHNodes:     " << builtClusters.BVHNodes.size() << " (MaxBVHDepth=" << builtClusters.MaxBVHDepth << ")\n"
              << "  LODsKept:     " << (geom.LODChain ? geom.LODChain->Levels.size() : 0u) << "\n"
              << "  MorphsKept:   " << (geom.MorphData ? geom.MorphData->Targets.size() : 0u) << "\n"
              << std::fixed << std::setprecision(2)
              << "  ArenaEst:     singleSlot=" << singleMB << " MB, 3-slot=" << threeMB
              << " MB (minBudget=" << recBudgetMB << " MB)\n";
    return 0;
}

} // namespace KiteCookerCli
