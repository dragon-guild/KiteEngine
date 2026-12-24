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

#include "AnimClipCli.hpp"

#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationDefinition.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/Path.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectSerializer.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <unordered_set>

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

    std::vector<std::string> SplitCsvLower(const std::string& csv) {
        std::vector<std::string> out;
        size_t start = 0;
        while (start <= csv.size()) {
            const size_t comma = csv.find(',', start);
            std::string tok = (comma == std::string::npos) ? csv.substr(start) : csv.substr(start, comma - start);
            while (!tok.empty() && std::isspace(static_cast<unsigned char>(tok.front()))) tok.erase(tok.begin());
            while (!tok.empty() && std::isspace(static_cast<unsigned char>(tok.back()))) tok.pop_back();
            if (!tok.empty()) out.push_back(ToLowerAscii(tok));
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
        return out;
    }

    bool BoneMatchesFilter(const std::string& boneName, const std::vector<std::string>& filters) {
        if (filters.empty()) return true;
        const std::string lower = ToLowerAscii(boneName);
        for (const auto& f : filters) {
            if (lower == f || lower.find(f) != std::string::npos) {
                return true;
            }
        }
        return false;
    }

    void AutoConfigureAssetDirectory(const std::filesystem::path& explicitProjectPath,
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

    std::filesystem::path ResolveSidecarDiskPath(const Kite::AnimationClipDefinition& def,
                                                 const std::filesystem::path& clipPath) {
        if (def.ChannelDataRef.empty()) return {};
        const std::string resolved = Kite::ResolveAnimationReference(def.ChannelDataRef, Kite::PathToUtf8(clipPath));
        std::error_code ec;
        if (!resolved.empty() && std::filesystem::exists(Kite::PathFromUtf8(resolved), ec)) {
            return Kite::PathFromUtf8(resolved);
        }
        const auto rel = (clipPath.parent_path() / Kite::PathFromUtf8(def.ChannelDataRef)).lexically_normal();
        if (std::filesystem::exists(rel, ec)) return rel;
        const auto sib = (clipPath.parent_path() / Kite::PathFromUtf8(def.ChannelDataRef).filename()).lexically_normal();
        if (std::filesystem::exists(sib, ec)) return sib;
        return {};
    }

    size_t CountTotalKeys(const Kite::AnimationClipDefinition& def) {
        size_t total = 0;
        for (const auto& ch : def.Channels) {
            total += ch.Positions.size() + ch.Rotations.size() + ch.Scales.size();
        }
        return total;
    }

    std::vector<size_t> SampleIndices(size_t count, size_t maxKeys, bool allKeys) {
        std::vector<size_t> idx;
        if (count == 0) return idx;
        if (allKeys || count <= maxKeys) {
            idx.reserve(count);
            for (size_t i = 0; i < count; ++i) idx.push_back(i);
            return idx;
        }
        if (maxKeys <= 1) {
            idx.push_back(0);
            return idx;
        }
        idx.reserve(maxKeys);
        for (size_t k = 0; k < maxKeys; ++k) {
            const size_t i = static_cast<size_t>(std::llround(
                static_cast<double>(k) * static_cast<double>(count - 1) / static_cast<double>(maxKeys - 1)));
            if (idx.empty() || idx.back() != i) idx.push_back(i);
        }
        return idx;
    }

    bool ShouldSkipDir(const std::filesystem::path& p) {
        const std::string name = ToLowerAscii(Kite::PathToUtf8(p.filename()));
        return name == "intermediate" || name == ".git" || name == "binaries" || name == "saved";
    }

} // namespace

int HandleAnimInspect(const std::vector<std::string>& args) {
    std::filesystem::path clipPath;
    std::filesystem::path projectPath;
    std::vector<std::string> boneFilters;
    bool showKeys = false;
    bool allKeys = false;
    size_t maxKeys = 8;
    std::string format = "text";

    auto needVal = [&](size_t& i, const std::string& flag, std::string& out) -> bool {
        if (i + 1 >= args.size()) {
            std::cerr << "KiteCooker anim-inspect error: Missing value for '" << flag << "'\n";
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
            std::string v; if (!needVal(i, arg, v)) return 2;
            boneFilters = SplitCsvLower(v);
        } else if (arg == "--keys") {
            showKeys = true;
        } else if (arg == "--all-keys") {
            showKeys = true;
            allKeys = true;
        } else if (arg == "--max-keys") {
            std::string v; if (!needVal(i, arg, v)) return 2;
            maxKeys = static_cast<size_t>(std::max(1, std::atoi(v.c_str())));
        } else if (arg == "--format") {
            std::string v; if (!needVal(i, arg, v)) return 2;
            format = ToLowerAscii(v);
            if (format != "text" && format != "json") {
                std::cerr << "KiteCooker anim-inspect error: Invalid --format (expected text|json)\n";
                return 2;
            }
        } else if (!arg.empty() && arg[0] != '-' && clipPath.empty()) {
            clipPath = Kite::PathFromUtf8(arg);
        } else {
            std::cerr << "KiteCooker anim-inspect error: Unknown option '" << arg << "'\n";
            return 2;
        }
    }

    if (clipPath.empty()) {
        std::cerr << "Usage: KiteCooker anim-inspect <clip.kiteasset> [--project <p.kiteproj>] [--bones a,b] [--keys] [--max-keys N] [--all-keys] [--format text|json]\n";
        return 2;
    }

    if (format == "json") {
        Kite::Log::SetCoreLevel(Kite::LogLevel::Off);
        Kite::Log::SetClientLevel(Kite::LogLevel::Off);
    }

    AutoConfigureAssetDirectory(projectPath, clipPath);

    std::string err;
    Kite::AnimationClipDefinition def;
    if (!Kite::AnimationAssetCodec::LoadAnimationClip(Kite::PathToUtf8(clipPath), def, &err)) {
        std::cerr << "KiteCooker anim-inspect error: " << (err.empty() ? "Failed loading clip" : err) << "\n";
        return 1;
    }

    std::error_code ec;
    const uint64_t textBytes = std::filesystem::exists(clipPath, ec) ? std::filesystem::file_size(clipPath, ec) : 0u;
    const auto binPath = ResolveSidecarDiskPath(def, clipPath);
    const uint64_t binBytes = (!binPath.empty() && std::filesystem::exists(binPath, ec)) ? std::filesystem::file_size(binPath, ec) : 0u;

    if (format == "json") {
        std::cout << "{\n"
                  << "  \"name\": \"" << JsonEscape(def.Name) << "\",\n"
                  << "  \"id\": \"" << JsonEscape(def.Id) << "\",\n"
                  << "  \"skeletonRef\": \"" << JsonEscape(def.SkeletonRef) << "\",\n"
                  << "  \"channelDataRef\": \"" << JsonEscape(def.ChannelDataRef) << "\",\n"
                  << "  \"duration\": " << std::setprecision(7) << def.Duration << ",\n"
                  << "  \"frameRate\": " << def.FrameRate << ",\n"
                  << "  \"textBytes\": " << textBytes << ",\n"
                  << "  \"sidecarBytes\": " << binBytes << ",\n"
                  << "  \"channelCount\": " << def.Channels.size() << ",\n"
                  << "  \"eventCount\": " << def.Events.size() << ",\n"
                  << "  \"syncMarkerCount\": " << def.SyncMarkers.size() << ",\n"
                  << "  \"curveCount\": " << def.Curves.size() << ",\n"
                  << "  \"channels\": [\n";
        bool firstCh = true;
        for (const auto& ch : def.Channels) {
            if (!BoneMatchesFilter(ch.BoneName, boneFilters)) continue;
            if (!firstCh) std::cout << ",\n";
            firstCh = false;
            std::cout << "    {\"boneName\": \"" << JsonEscape(ch.BoneName)
                      << "\", \"boneIndex\": " << ch.BoneIndex
                      << ", \"posKeys\": " << ch.Positions.size()
                      << ", \"rotKeys\": " << ch.Rotations.size()
                      << ", \"scaleKeys\": " << ch.Scales.size();
            if (showKeys) {
                std::cout << ", \"pos\": [";
                const auto pIdx = SampleIndices(ch.Positions.size(), maxKeys, allKeys);
                for (size_t j = 0; j < pIdx.size(); ++j) {
                    const auto& k = ch.Positions[pIdx[j]];
                    if (j) std::cout << ", ";
                    std::cout << "{\"t\":" << k.TimeStamp << ",\"v\":[" << k.Value.x << "," << k.Value.y << "," << k.Value.z << "]}";
                }
                std::cout << "], \"rot\": [";
                const auto rIdx = SampleIndices(ch.Rotations.size(), maxKeys, allKeys);
                for (size_t j = 0; j < rIdx.size(); ++j) {
                    const auto& k = ch.Rotations[rIdx[j]];
                    if (j) std::cout << ", ";
                    std::cout << "{\"t\":" << k.TimeStamp << ",\"v\":[" << k.Value.x << "," << k.Value.y << "," << k.Value.z << "," << k.Value.w << "]}";
                }
                std::cout << "]";
            }
            std::cout << "}";
        }
        std::cout << "\n  ]\n}\n";
        return 0;
    }

    std::cout << "Clip: " << def.Name << " (" << def.Id << ")\n"
              << "  File:           " << Kite::PathToUtf8(clipPath) << " (" << textBytes << " B)\n"
              << "  ChannelDataRef: " << (def.ChannelDataRef.empty() ? "<inline>" : def.ChannelDataRef);
    if (!def.ChannelDataRef.empty()) {
        std::cout << " (" << binBytes << " B)";
    }
    std::cout << "\n"
              << "  SkeletonRef:    " << def.SkeletonRef << "\n"
              << "  Duration/FPS:   " << std::fixed << std::setprecision(4) << def.Duration << "s @ "
              << std::setprecision(2) << def.FrameRate << " fps\n"
              << "  Counts:         " << def.Channels.size() << " channels, "
              << def.Events.size() << " events, "
              << def.SyncMarkers.size() << " syncMarkers, "
              << def.Curves.size() << " curves\n";

    size_t matched = 0;
    for (const auto& ch : def.Channels) {
        if (!BoneMatchesFilter(ch.BoneName, boneFilters)) continue;
        ++matched;
        glm::vec3 minP(std::numeric_limits<float>::max());
        glm::vec3 maxP(-std::numeric_limits<float>::max());
        for (const auto& k : ch.Positions) {
            minP = glm::min(minP, k.Value);
            maxP = glm::max(maxP, k.Value);
        }
        std::cout << "  - " << ch.BoneName << " [idx=" << ch.BoneIndex << "]"
                  << " pos=" << ch.Positions.size()
                  << " rot=" << ch.Rotations.size()
                  << " scale=" << ch.Scales.size();
        if (!ch.Positions.empty()) {
            std::cout << std::setprecision(4)
                      << " posRange=[(" << minP.x << "," << minP.y << "," << minP.z << ")..("
                      << maxP.x << "," << maxP.y << "," << maxP.z << ")]";
        }
        std::cout << "\n";
        if (showKeys) {
            for (size_t idx : SampleIndices(ch.Positions.size(), maxKeys, allKeys)) {
                const auto& k = ch.Positions[idx];
                std::cout << "      pos[" << idx << "] t=" << k.TimeStamp
                          << " (" << k.Value.x << ", " << k.Value.y << ", " << k.Value.z << ")\n";
            }
            for (size_t idx : SampleIndices(ch.Rotations.size(), maxKeys, allKeys)) {
                const auto& k = ch.Rotations[idx];
                std::cout << "      rot[" << idx << "] t=" << k.TimeStamp
                          << " (" << k.Value.x << ", " << k.Value.y << ", " << k.Value.z << ", " << k.Value.w << ")\n";
            }
            for (size_t idx : SampleIndices(ch.Scales.size(), maxKeys, allKeys)) {
                const auto& k = ch.Scales[idx];
                std::cout << "      scl[" << idx << "] t=" << k.TimeStamp
                          << " (" << k.Value.x << ", " << k.Value.y << ", " << k.Value.z << ")\n";
            }
        }
    }
    if (!boneFilters.empty() && matched == 0) {
        std::cout << "  (no bones matched filter)\n";
    }
    return 0;
}

int HandleAnimUnpack(const std::vector<std::string>& args) {
    std::filesystem::path clipPath;
    std::filesystem::path outPath;
    std::filesystem::path projectPath;
    std::vector<std::string> boneFilters;
    bool inPlace = false;

    auto needVal = [&](size_t& i, const std::string& flag, std::string& out) -> bool {
        if (i + 1 >= args.size()) {
            std::cerr << "KiteCooker anim-unpack error: Missing value for '" << flag << "'\n";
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
        } else if (arg == "--bones") {
            std::string v; if (!needVal(i, arg, v)) return 2;
            boneFilters = SplitCsvLower(v);
        } else if (arg == "--in-place") {
            inPlace = true;
        } else if (!arg.empty() && arg[0] != '-' && clipPath.empty()) {
            clipPath = Kite::PathFromUtf8(arg);
        } else {
            std::cerr << "KiteCooker anim-unpack error: Unknown option '" << arg << "'\n";
            return 2;
        }
    }

    if (clipPath.empty() || (!inPlace && outPath.empty())) {
        std::cerr << "Usage: KiteCooker anim-unpack <clip.kiteasset> (--out <file.kiteasset> | --in-place) [--bones a,b] [--project <p.kiteproj>]\n";
        return 2;
    }
    if (inPlace && !boneFilters.empty()) {
        std::cerr << "KiteCooker anim-unpack error: Refusing --in-place combined with --bones (would drop unfiltered bones); use --out instead.\n";
        return 2;
    }

    AutoConfigureAssetDirectory(projectPath, clipPath);

    std::string err;
    Kite::AnimationClipDefinition def;
    if (!Kite::AnimationAssetCodec::LoadAnimationClip(Kite::PathToUtf8(clipPath), def, &err)) {
        std::cerr << "KiteCooker anim-unpack error: " << (err.empty() ? "Failed loading clip" : err) << "\n";
        return 1;
    }

    if (!boneFilters.empty()) {
        std::vector<Kite::AnimationChannel> filtered;
        for (auto& ch : def.Channels) {
            if (BoneMatchesFilter(ch.BoneName, boneFilters)) {
                filtered.push_back(std::move(ch));
            }
        }
        def.Channels = std::move(filtered);
        if (def.Channels.empty()) {
            std::cerr << "KiteCooker anim-unpack error: No bone channels matched --bones filter.\n";
            return 1;
        }
    }

    const std::filesystem::path target = inPlace ? clipPath : outPath;
    if (!target.parent_path().empty()) {
        std::error_code ec;
        std::filesystem::create_directories(target.parent_path(), ec);
    }
    if (!Kite::AnimationAssetCodec::SaveAnimationClipInline(Kite::PathToUtf8(target), def, &err)) {
        std::cerr << "KiteCooker anim-unpack error: " << (err.empty() ? "Failed writing unpacked clip" : err) << "\n";
        return 1;
    }

    std::cout << "Unpacked " << def.Channels.size() << " channel(s) (" << CountTotalKeys(def)
              << " keys) -> " << Kite::PathToUtf8(target) << "\n";
    return 0;
}

int HandleAnimPack(const std::vector<std::string>& args) {
    std::filesystem::path inputPath;
    std::filesystem::path outPath;
    std::filesystem::path patchPath;
    std::filesystem::path dirPath;
    std::filesystem::path projectPath;
    bool recursive = false;
    bool force = false;

    auto needVal = [&](size_t& i, const std::string& flag, std::string& out) -> bool {
        if (i + 1 >= args.size()) {
            std::cerr << "KiteCooker anim-pack error: Missing value for '" << flag << "'\n";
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
        } else if (arg == "--patch") {
            std::string v; if (!needVal(i, arg, v)) return 2;
            patchPath = Kite::PathFromUtf8(v);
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
            std::cerr << "KiteCooker anim-pack error: Unknown option '" << arg << "'\n";
            return 2;
        }
    }

    // Mode 3: Batch directory conversion
    if (!dirPath.empty()) {
        std::error_code ec;
        if (!std::filesystem::exists(dirPath, ec) || !std::filesystem::is_directory(dirPath, ec)) {
            std::cerr << "KiteCooker anim-pack error: Directory does not exist: " << Kite::PathToUtf8(dirPath) << "\n";
            return 2;
        }
        AutoConfigureAssetDirectory(projectPath, dirPath);

        std::vector<std::filesystem::path> clipFiles;
        auto visitEntry = [&](const std::filesystem::directory_entry& entry) {
            if (!entry.is_regular_file(ec)) return;
            const auto& p = entry.path();
            if (ToLowerAscii(Kite::PathToUtf8(p.extension())) == ".kiteasset" &&
                Kite::AssetDSL::PeekAssetKindFromFile(Kite::PathToUtf8(p)) == Kite::AssetKind::AnimationClip) {
                clipFiles.push_back(p);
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
        for (const auto& p : clipFiles) {
            const std::string pStr = Kite::PathToUtf8(p);
            if (!force) {
                const auto st = Kite::FileSystem::StatFile(p);
                const uint64_t peekBytes = (st.Exists && st.Size > 0u) ? std::min<uint64_t>(st.Size, 2048ull) : 0ull;
                std::vector<uint8_t> head;
                if (peekBytes > 0u && Kite::FileSystem::ReadFileRange(p, 0u, peekBytes, head) && !head.empty()) {
                    const std::string_view sv(reinterpret_cast<const char*>(head.data()), head.size());
                    if (sv.find("channelDataRef:") != std::string_view::npos) {
                        ++skipped;
                        continue;
                    }
                }
            }
            const uint64_t beforeSize = std::filesystem::file_size(p, ec);
            std::string err;
            Kite::AnimationClipDefinition def;
            if (!Kite::AnimationAssetCodec::LoadAnimationClip(pStr, def, &err)) {
                std::cerr << "  [FAIL load] " << pStr << ": " << err << "\n";
                ++failed;
                continue;
            }
            const size_t origChanCount = def.Channels.size();
            const size_t origKeyCount = CountTotalKeys(def);

            if (!Kite::AnimationAssetCodec::SaveAnimationClipWithSidecar(pStr, def, &err)) {
                std::cerr << "  [FAIL save] " << pStr << ": " << err << "\n";
                ++failed;
                continue;
            }

            Kite::AnimationClipDefinition verify;
            if (!Kite::AnimationAssetCodec::LoadAnimationClip(pStr, verify, &err) ||
                verify.Channels.size() != origChanCount ||
                CountTotalKeys(verify) != origKeyCount) {
                std::cerr << "  [FAIL verify] " << pStr << ": " << err << "\n";
                ++failed;
                continue;
            }

            const uint64_t afterText = std::filesystem::file_size(p, ec);
            const auto binP = ResolveSidecarDiskPath(verify, p);
            const uint64_t afterBin = (!binP.empty() && std::filesystem::exists(binP, ec)) ? std::filesystem::file_size(binP, ec) : 0u;
            bytesBefore += beforeSize;
            bytesAfter += afterText + afterBin;
            ++converted;
        }

        const double mbBefore = static_cast<double>(bytesBefore) / (1024.0 * 1024.0);
        const double mbAfter = static_cast<double>(bytesAfter) / (1024.0 * 1024.0);
        const double ratio = (bytesAfter > 0) ? (static_cast<double>(bytesBefore) / static_cast<double>(bytesAfter)) : 1.0;
        std::cout << "anim-pack --dir summary: converted=" << converted
                  << " skipped=" << skipped
                  << " failed=" << failed
                  << " size=" << std::fixed << std::setprecision(2)
                  << mbBefore << " MB -> " << mbAfter << " MB"
                  << " (" << std::setprecision(1) << ratio << "x)\n";
        return (failed == 0) ? 0 : 1;
    }

    if (inputPath.empty()) {
        std::cerr << "Usage:\n"
                  << "  KiteCooker anim-pack <clip.kiteasset> [--out <target.kiteasset>] [--project <p.kiteproj>]\n"
                  << "  KiteCooker anim-pack --patch <bones_patch.kiteasset> <target.kiteasset> [--project <p.kiteproj>]\n"
                  << "  KiteCooker anim-pack --dir <folder> [--recursive] [--force] [--project <p.kiteproj>]\n";
        return 2;
    }

    AutoConfigureAssetDirectory(projectPath, inputPath);

    // Mode 2: Selective bone patch into existing target clip
    if (!patchPath.empty()) {
        std::string err;
        Kite::AnimationClipDefinition targetDef;
        if (!Kite::AnimationAssetCodec::LoadAnimationClip(Kite::PathToUtf8(inputPath), targetDef, &err)) {
            std::cerr << "KiteCooker anim-pack --patch error (target): " << err << "\n";
            return 1;
        }
        Kite::AnimationClipDefinition patchDef;
        if (!Kite::AnimationAssetCodec::LoadAnimationClip(Kite::PathToUtf8(patchPath), patchDef, &err)) {
            std::cerr << "KiteCooker anim-pack --patch error (patch): " << err << "\n";
            return 1;
        }
        size_t replaced = 0, added = 0;
        for (auto& pch : patchDef.Channels) {
            bool found = false;
            for (auto& tch : targetDef.Channels) {
                if (tch.BoneName == pch.BoneName) {
                    tch = std::move(pch);
                    ++replaced;
                    found = true;
                    break;
                }
            }
            if (!found) {
                targetDef.Channels.push_back(std::move(pch));
                ++added;
            }
        }
        const std::filesystem::path dest = outPath.empty() ? inputPath : outPath;
        if (!Kite::AnimationAssetCodec::SaveAnimationClipWithSidecar(Kite::PathToUtf8(dest), targetDef, &err)) {
            std::cerr << "KiteCooker anim-pack --patch error (save): " << err << "\n";
            return 1;
        }
        Kite::AnimationClipDefinition verify;
        if (!Kite::AnimationAssetCodec::LoadAnimationClip(Kite::PathToUtf8(dest), verify, &err)) {
            std::cerr << "KiteCooker anim-pack --patch error (verify): " << err << "\n";
            return 1;
        }
        std::cout << "Patched " << Kite::PathToUtf8(dest)
                  << " (replaced=" << replaced << ", added=" << added
                  << ", totalChannels=" << verify.Channels.size() << ")\n";
        return 0;
    }

    // Mode 1: Single file inline -> .kiteasset + .animbin
    std::string err;
    Kite::AnimationClipDefinition def;
    if (!Kite::AnimationAssetCodec::LoadAnimationClip(Kite::PathToUtf8(inputPath), def, &err)) {
        std::cerr << "KiteCooker anim-pack error (load): " << err << "\n";
        return 1;
    }
    const size_t origChanCount = def.Channels.size();
    const size_t origKeyCount = CountTotalKeys(def);

    const std::filesystem::path dest = outPath.empty() ? inputPath : outPath;
    if (!dest.parent_path().empty()) {
        std::error_code ec;
        std::filesystem::create_directories(dest.parent_path(), ec);
    }
    if (!Kite::AnimationAssetCodec::SaveAnimationClipWithSidecar(Kite::PathToUtf8(dest), def, &err)) {
        std::cerr << "KiteCooker anim-pack error (save): " << err << "\n";
        return 1;
    }
    Kite::AnimationClipDefinition verify;
    if (!Kite::AnimationAssetCodec::LoadAnimationClip(Kite::PathToUtf8(dest), verify, &err) ||
        verify.Channels.size() != origChanCount ||
        CountTotalKeys(verify) != origKeyCount) {
        std::cerr << "KiteCooker anim-pack error (verify): " << err << "\n";
        return 1;
    }
    std::cout << "Packed " << verify.Channels.size() << " channel(s) (" << origKeyCount
              << " keys) -> " << Kite::PathToUtf8(dest) << " + " << verify.ChannelDataRef << "\n";
    return 0;
}

} // namespace KiteCookerCli
