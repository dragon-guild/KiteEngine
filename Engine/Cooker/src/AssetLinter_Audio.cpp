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
#include <Kite/AudioCooker.hpp>
#include <Kite/DataComponents.hpp>
#include <Kite/Entity.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectSerializer.hpp>
#include <Kite/SceneData.hpp>
#include <Kite/SceneDataDocument.hpp>
#include <Kite/SoundCue.hpp>
#include <Kite/SurfaceAudioTable.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>
#include <unordered_set>
#include <vector>

namespace Kite::Detail {
namespace {

std::string LowerAscii(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

std::string NormKey(std::string_view raw) {
    std::string s(raw);
    for (char& c : s) {
        if (c == '\\') c = '/';
    }
    while (s.rfind("./", 0) == 0) s.erase(0, 2);
    while (!s.empty() && s.front() == '/') s.erase(0, 1);
    s = LowerAscii(s);
    if (s.rfind("assets/", 0) == 0) s.erase(0, 7);
    if (s.rfind("content/", 0) == 0) s.erase(0, 8);
    return s;
}

bool HasKnownBus(const std::string& busName, const std::unordered_set<std::string>& customBuses) {
    if (busName.empty()) return false;
    if (AudioCooker::IsKnownBuiltinBusName(busName)) return true;
    return customBuses.contains(LowerAscii(busName));
}

bool ExtractFloatKV(const std::vector<std::string>& lines, std::string_view key, float& outVal) {
    for (const auto& l : lines) {
        const auto pos = l.find(':');
        if (pos == std::string::npos) continue;
        std::string k = l.substr(0, pos);
        while (!k.empty() && std::isspace(static_cast<unsigned char>(k.front()))) k.erase(k.begin());
        while (!k.empty() && std::isspace(static_cast<unsigned char>(k.back()))) k.pop_back();
        if (k != key) continue;
        std::string v = l.substr(pos + 1);
        outVal = std::strtof(v.c_str(), nullptr);
        return true;
    }
    return false;
}

bool ExtractStringKV(const std::vector<std::string>& lines, std::string_view key, std::string& outVal) {
    for (const auto& l : lines) {
        const auto pos = l.find(':');
        if (pos == std::string::npos) continue;
        std::string k = l.substr(0, pos);
        while (!k.empty() && std::isspace(static_cast<unsigned char>(k.front()))) k.erase(k.begin());
        while (!k.empty() && std::isspace(static_cast<unsigned char>(k.back()))) k.pop_back();
        if (k != key) continue;
        std::string v = l.substr(pos + 1);
        while (!v.empty() && std::isspace(static_cast<unsigned char>(v.front()))) v.erase(v.begin());
        while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.pop_back();
        if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
        outVal = v;
        return true;
    }
    return false;
}

} // namespace

void ValidateM61AudioAssets(
    const CookSnapshot& snapshot,
    const CookGraph&,
    const AssetLintOptions&,
    bool,
    std::vector<CookGraphDiagnostic>& outDiagnostics) {

    const std::vector<std::string> projProv = {
        snapshot.ProjectPath.empty() ? "Project.kiteproj" : PathToUtf8(snapshot.ProjectPath.filename())
    };

    // Index all existing files in project snapshot by normalized key.
    std::unordered_set<std::string> knownFiles;
    std::unordered_set<std::string> knownSoundCues;
    for (const auto& f : snapshot.Files) {
        knownFiles.insert(NormKey(f.RelativePath));
        knownFiles.insert(LowerAscii(f.RelativePath));
    }

    // Load custom bus names from project AudioSettings if available.
    std::unordered_set<std::string> customBuses;
    if (!snapshot.ProjectPath.empty() && FileSystem::Exists(snapshot.ProjectPath)) {
        auto proj = std::make_shared<Project>();
        ProjectSerializer ser(proj);
        if (ser.Deserialize(snapshot.ProjectPath)) {
            for (const auto& b : proj->GetConfig().AudioSettings.BusDefaults) {
                if (!b.Name.empty()) customBuses.insert(LowerAscii(b.Name));
            }
        }
    }

    // Pass 1: Validate SoundCue .kiteasset files (S001, S002).
    for (const auto& file : snapshot.Files) {
        const std::string lower = LowerAscii(file.RelativePath);
        if (!lower.ends_with(".kiteasset")) continue;
        const std::string text = FileSystem::ReadTextFile(file.AbsolutePath);
        const AssetKind kind = AssetDSL::PeekAssetKind(text);
        const bool isSoundCue = (kind == AssetKind::SoundCue) || (text.find("SoundCue {") != std::string::npos);
        if (!isSoundCue) continue;

        SoundCueAsset cue{};
        std::string parseErr;
        if (!SoundCueCodec::ParseText(text, cue, &parseErr)) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error, "S002",
                file.RelativePath, "SoundCue", "",
                "Malformed SoundCue asset: " + parseErr,
                projProv
            });
            continue;
        }

        std::vector<std::string> valErrors;
        if (!SoundCueCodec::Validate(cue, valErrors)) {
            for (const auto& verr : valErrors) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "S002",
                    file.RelativePath, "SoundCue.Nodes", "",
                    verr, projProv
                });
            }
        } else {
            knownSoundCues.insert(NormKey(file.RelativePath));
        }

        if (!HasKnownBus(cue.Bus, customBuses)) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error, "S001",
                file.RelativePath, "SoundCue.Bus", cue.Bus,
                "SoundCue references unknown audio bus '" + cue.Bus + "'",
                projProv
            });
        }

        for (const auto& clipPath : AudioCooker::CollectReferencedClipPaths(cue)) {
            const std::string normClip = NormKey(clipPath);
            if (!knownFiles.contains(normClip) && !knownFiles.contains(LowerAscii(clipPath))) {
                const auto resolved = FileSystem::ResolveAssetPath(PathFromUtf8(clipPath));
                if (resolved.empty() || !FileSystem::Exists(resolved)) {
                    outDiagnostics.push_back(CookGraphDiagnostic{
                        CookGraphDiagnosticSeverity::Error, "S001",
                        file.RelativePath, "SoundCue.WavePlayer.ClipPath", clipPath,
                        "SoundCue references missing audio clip '" + clipPath + "'",
                        projProv
                    });
                }
            }
        }
    }

    // Pass 2: Validate SurfaceAudioTable files (S003).
    for (const auto& file : snapshot.Files) {
        const std::string lower = LowerAscii(file.RelativePath);
        if (!lower.ends_with(".kiteasset")) continue;
        const std::string text = FileSystem::ReadTextFile(file.AbsolutePath);
        if (text.find("SurfaceAudioTable {") == std::string::npos) continue;

        SurfaceAudioTable table{};
        std::string parseErr;
        if (!SurfaceAudioTable::ParseText(text, table, &parseErr)) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error, "S003",
                file.RelativePath, "SurfaceAudioTable", "",
                "Malformed SurfaceAudioTable: " + parseErr,
                projProv
            });
            continue;
        }
        for (const auto& e : table.GetEntries()) {
            if (e.SoundCuePath.empty()) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Warning, "S003",
                    file.RelativePath, "SurfaceAudioTable." + e.EventCategory, e.SurfaceTag,
                    "SurfaceAudioTable entry has empty SoundCuePath",
                    projProv
                });
                continue;
            }
            const std::string normCue = NormKey(e.SoundCuePath);
            if (!knownFiles.contains(normCue) && !knownSoundCues.contains(normCue)) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "S003",
                    file.RelativePath, "SurfaceAudioTable." + e.EventCategory, e.SoundCuePath,
                    "SurfaceAudioTable references missing SoundCue '" + e.SoundCuePath + "'",
                    projProv
                });
            }
        }
    }

    // Pass 3: Validate ReverbZoneComponent in scenes (S003).
    for (const auto& file : snapshot.Files) {
        if (!LowerAscii(file.RelativePath).ends_with(".kitescene")) continue;
        const std::string sceneText = FileSystem::ReadTextFile(file.AbsolutePath);
        if (sceneText.find("ReverbZoneComponent") == std::string::npos) continue;

        SceneData sceneData;
        sceneData.SetPassiveOnlyDocument(true);
        if (!SceneDataDocument::Deserialize(sceneText, sceneData)) continue;
        const std::vector<std::string> sceneProv = { file.RelativePath };
        auto& reg = sceneData.GetRegistry();

        for (auto entHandle : reg.view<IDComponent>()) {
            Entity ent{ entHandle, &sceneData };
            const auto* passive = sceneData.GetPassiveSections(ent);
            if (!passive) continue;
            const std::string entLabel = (ent.HasComponent<TagComponent>() && !ent.GetComponent<TagComponent>().Tag.empty())
                ? ent.GetComponent<TagComponent>().Tag
                : ("Entity#" + std::to_string(static_cast<uint64_t>(ent.GetComponent<IDComponent>().ID)));

            for (const auto& sec : *passive) {
                if (sec.SectionName != "ReverbZoneComponent") continue;
                std::string targetBus = "SFX";
                ExtractStringKV(sec.Lines, "TargetBus", targetBus);
                if (!HasKnownBus(targetBus, customBuses)) {
                    outDiagnostics.push_back(CookGraphDiagnostic{
                        CookGraphDiagnosticSeverity::Error, "S003",
                        file.RelativePath, entLabel + ".ReverbZoneComponent.TargetBus", targetBus,
                        "ReverbZoneComponent references unknown audio bus '" + targetBus + "'",
                        sceneProv
                    });
                }
                float radius = 10.0f;
                if (ExtractFloatKV(sec.Lines, "Radius", radius) && radius <= 0.0f) {
                    outDiagnostics.push_back(CookGraphDiagnostic{
                        CookGraphDiagnosticSeverity::Error, "S003",
                        file.RelativePath, entLabel + ".ReverbZoneComponent.Radius", std::to_string(radius),
                        "ReverbZoneComponent Radius must be > 0",
                        sceneProv
                    });
                }
            }
        }
    }
}

} // namespace Kite::Detail
