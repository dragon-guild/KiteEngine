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
#include <Kite/DataComponents.hpp>
#include <Kite/Entity.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/SceneData.hpp>
#include <Kite/SceneDataDocument.hpp>
#include <Kite/TerrainCooker.hpp>
#include <Kite/WeatherCooker.hpp>
#include <Kite/WeatherProfile.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <unordered_map>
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

bool TryExtractPayload(const std::vector<std::string>& lines, std::string& outText) {
    outText.clear();
    for (const auto& line : lines) {
        const auto pos = line.find("Payload:");
        if (pos == std::string::npos) continue;
        std::string hex = line.substr(pos + 8u);
        while (!hex.empty() && std::isspace(static_cast<unsigned char>(hex.front()))) hex.erase(hex.begin());
        while (!hex.empty() && std::isspace(static_cast<unsigned char>(hex.back()))) hex.pop_back();
        if (!hex.empty()) return TerrainCooker::HexDecode(hex, outText);
    }
    return false;
}

bool AssetPathExists(const std::unordered_set<std::string>& knownFiles, const std::string& refPath) {
    if (refPath.empty()) return true;
    if (refPath.rfind("builtin://", 0) == 0) return true;
    if (knownFiles.contains(NormKey(refPath)) || knownFiles.contains(LowerAscii(refPath))) {
        return true;
    }
    const auto resolved = FileSystem::ResolveAssetPath(PathFromUtf8(refPath));
    return !resolved.empty() && FileSystem::Exists(resolved);
}

struct VolumeBoundsEntry {
    std::string EntityLabel;
    int32_t Priority = 0;
    float Min[3]{};
    float Max[3]{};
    bool ValidBounds = false;
};

bool AabbOverlaps(const VolumeBoundsEntry& a, const VolumeBoundsEntry& b) noexcept {
    return a.Min[0] < b.Max[0] && a.Max[0] > b.Min[0] &&
           a.Min[1] < b.Max[1] && a.Max[1] > b.Min[1] &&
           a.Min[2] < b.Max[2] && a.Max[2] > b.Min[2];
}

} // namespace

void ValidateM62WeatherAssets(
    const CookSnapshot& snapshot,
    const CookGraph&,
    const AssetLintOptions&,
    bool,
    std::vector<CookGraphDiagnostic>& outDiagnostics) {

    const std::vector<std::string> projProv = {
        snapshot.ProjectPath.empty() ? "Project.kiteproj" : PathToUtf8(snapshot.ProjectPath.filename())
    };

    std::unordered_set<std::string> knownFiles;
    for (const auto& f : snapshot.Files) {
        knownFiles.insert(NormKey(f.RelativePath));
        knownFiles.insert(LowerAscii(f.RelativePath));
    }

    // Pass 1: Validate WeatherProfile .kiteasset files (E002 syntax/range, E001 missing refs).
    for (const auto& file : snapshot.Files) {
        if (!LowerAscii(file.RelativePath).ends_with(".kiteasset")) continue;
        const std::string text = FileSystem::ReadTextFile(file.AbsolutePath);
        const AssetKind kind = AssetDSL::PeekAssetKind(text);
        const bool isWeatherProfile = (kind == AssetKind::WeatherProfile) ||
                                      (text.find("WeatherProfile {") != std::string::npos);
        if (!isWeatherProfile) continue;

        WeatherProfileData profile{};
        std::string err;
        if (!WeatherProfileCodec::ParseText(text, profile, &err)) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error, "E002",
                file.RelativePath, "WeatherProfile", "",
                "Malformed WeatherProfile asset: " + err,
                projProv
            });
            continue;
        }
        if (!WeatherProfileCodec::Validate(profile, &err)) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error, "E002",
                file.RelativePath, "WeatherProfile", "",
                "Invalid WeatherProfile parameters: " + err,
                projProv
            });
            continue;
        }

        for (const auto& ref : WeatherCooker::CollectReferencedAssetPaths(profile)) {
            if (!AssetPathExists(knownFiles, ref)) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "E001",
                    file.RelativePath, "WeatherProfile.AssetRef", ref,
                    "WeatherProfile references missing asset '" + ref + "'",
                    projProv
                });
            }
        }
    }

    // Pass 2: Validate scene passive Weather plugin components (E001, E003, E004).
    for (const auto& file : snapshot.Files) {
        if (!LowerAscii(file.RelativePath).ends_with(".kitescene")) continue;
        const std::string sceneText = FileSystem::ReadTextFile(file.AbsolutePath);
        const bool hasWeatherSection =
            sceneText.find(kWeatherControllerPassiveSection) != std::string::npos ||
            sceneText.find(kWeatherVolumePassiveSection) != std::string::npos ||
            sceneText.find(kLightningEmitterPassiveSection) != std::string::npos;
        if (!hasWeatherSection) continue;

        SceneData sceneData;
        sceneData.SetPassiveOnlyDocument(true);
        if (!SceneDataDocument::Deserialize(sceneText, sceneData)) continue;
        const std::vector<std::string> sceneProv = { file.RelativePath };
        auto& reg = sceneData.GetRegistry();

        std::unordered_map<int32_t, std::vector<std::string>> activeControllerPriority;
        std::vector<VolumeBoundsEntry> activeVolumes;

        for (auto entHandle : reg.view<IDComponent>()) {
            Entity ent{ entHandle, &sceneData };
            const auto* passive = sceneData.GetPassiveSections(ent);
            if (!passive) continue;
            const std::string entLabel = (ent.HasComponent<TagComponent>() && !ent.GetComponent<TagComponent>().Tag.empty())
                ? ent.GetComponent<TagComponent>().Tag
                : ("Entity#" + std::to_string(static_cast<uint64_t>(ent.GetComponent<IDComponent>().ID)));

            float pos[3]{ 0.0f, 0.0f, 0.0f };
            if (ent.HasComponent<TransformComponent>()) {
                const auto& t = ent.GetComponent<TransformComponent>().Translation;
                pos[0] = t.x; pos[1] = t.y; pos[2] = t.z;
            }

            for (const auto& sec : *passive) {
                std::string payload;
                if (sec.SectionName == kWeatherControllerPassiveSection) {
                    if (!TryExtractPayload(sec.Lines, payload)) continue;
                    ParsedPassiveWeatherController ctrl{};
                    if (!WeatherCooker::ParsePassiveControllerPayload(payload, ctrl)) continue;
                    if (ctrl.Enabled) {
                        activeControllerPriority[ctrl.Priority].push_back(entLabel);
                    }
                    auto checkRef = [&](const char* field, const std::string& ref) {
                        if (!ref.empty() && !AssetPathExists(knownFiles, ref)) {
                            outDiagnostics.push_back(CookGraphDiagnostic{
                                CookGraphDiagnosticSeverity::Error, "E001",
                                file.RelativePath, entLabel + ".WeatherController." + field, ref,
                                "WeatherController references missing asset '" + ref + "'",
                                sceneProv
                            });
                        }
                    };
                    checkRef("ProfilePath", ctrl.ProfilePath);
                    checkRef("RainSoundCue", ctrl.RainSoundCuePath);
                    checkRef("WindSoundCue", ctrl.WindSoundCuePath);
                    checkRef("ThunderSoundCue", ctrl.ThunderSoundCuePath);
                    checkRef("PrecipitationVfx", ctrl.PrecipitationVfxPath);
                } else if (sec.SectionName == kWeatherVolumePassiveSection) {
                    if (!TryExtractPayload(sec.Lines, payload)) continue;
                    ParsedPassiveWeatherVolume vol{};
                    if (!WeatherCooker::ParsePassiveVolumePayload(payload, vol)) continue;
                    if (!vol.OverrideProfilePath.empty() && !AssetPathExists(knownFiles, vol.OverrideProfilePath)) {
                        outDiagnostics.push_back(CookGraphDiagnostic{
                            CookGraphDiagnosticSeverity::Error, "E001",
                            file.RelativePath, entLabel + ".WeatherVolume.OverrideProfilePath", vol.OverrideProfilePath,
                            "WeatherVolume references missing WeatherProfile '" + vol.OverrideProfilePath + "'",
                            sceneProv
                        });
                    }
                    const bool isSphere = (vol.Shape == 1u);
                    const bool validExtents = isSphere
                        ? (std::isfinite(vol.Radius) && vol.Radius > 0.0f)
                        : (std::isfinite(vol.HalfExtents[0]) && std::isfinite(vol.HalfExtents[1]) && std::isfinite(vol.HalfExtents[2]) &&
                           vol.HalfExtents[0] > 0.0f && vol.HalfExtents[1] > 0.0f && vol.HalfExtents[2] > 0.0f);
                    if (vol.ShelterMode && !validExtents) {
                        outDiagnostics.push_back(CookGraphDiagnostic{
                            CookGraphDiagnosticSeverity::Warning, "E004",
                            file.RelativePath, entLabel + ".WeatherVolume", isSphere ? "Radius" : "HalfExtents",
                            "Shelter WeatherVolume has zero or invalid extents/radius",
                            sceneProv
                        });
                    }
                    if (vol.Enabled && validExtents) {
                        VolumeBoundsEntry entry{};
                        entry.EntityLabel = entLabel;
                        entry.Priority = vol.Priority;
                        entry.ValidBounds = true;
                        const float ex = isSphere ? vol.Radius : vol.HalfExtents[0];
                        const float ey = isSphere ? vol.Radius : vol.HalfExtents[1];
                        const float ez = isSphere ? vol.Radius : vol.HalfExtents[2];
                        entry.Min[0] = pos[0] - ex; entry.Max[0] = pos[0] + ex;
                        entry.Min[1] = pos[1] - ey; entry.Max[1] = pos[1] + ey;
                        entry.Min[2] = pos[2] - ez; entry.Max[2] = pos[2] + ez;
                        activeVolumes.push_back(std::move(entry));
                    }
                } else if (sec.SectionName == kLightningEmitterPassiveSection) {
                    if (!TryExtractPayload(sec.Lines, payload)) continue;
                    ParsedPassiveLightningEmitter em{};
                    if (!WeatherCooker::ParsePassiveLightningPayload(payload, em)) continue;
                    if (!em.ThunderSoundCuePath.empty() && !AssetPathExists(knownFiles, em.ThunderSoundCuePath)) {
                        outDiagnostics.push_back(CookGraphDiagnostic{
                            CookGraphDiagnosticSeverity::Error, "E001",
                            file.RelativePath, entLabel + ".LightningEmitter.ThunderSoundCue", em.ThunderSoundCuePath,
                            "LightningEmitter references missing thunder SoundCue '" + em.ThunderSoundCuePath + "'",
                            sceneProv
                        });
                    }
                }
            }
        }

        // E003: Multiple active global WeatherController entities sharing the same priority.
        for (const auto& [prio, entities] : activeControllerPriority) {
            if (entities.size() > 1u) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Warning, "E003",
                    file.RelativePath, "WeatherController.Priority", std::to_string(prio),
                    "Multiple active WeatherController entities share priority " + std::to_string(prio) +
                        " (" + std::to_string(entities.size()) + " controllers)",
                    sceneProv
                });
            }
        }

        // E004: Overlapping WeatherVolume entities with identical priority.
        for (size_t i = 0u; i < activeVolumes.size(); ++i) {
            for (size_t j = i + 1u; j < activeVolumes.size(); ++j) {
                if (activeVolumes[i].Priority == activeVolumes[j].Priority &&
                    AabbOverlaps(activeVolumes[i], activeVolumes[j])) {
                    outDiagnostics.push_back(CookGraphDiagnostic{
                        CookGraphDiagnosticSeverity::Warning, "E004",
                        file.RelativePath,
                        activeVolumes[i].EntityLabel + "," + activeVolumes[j].EntityLabel,
                        std::to_string(activeVolumes[i].Priority),
                        "Overlapping WeatherVolume entities share identical priority " +
                            std::to_string(activeVolumes[i].Priority),
                        sceneProv
                    });
                }
            }
        }
    }
}

} // namespace Kite::Detail
