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

#include <Kite/AICooker.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/AssetLinter.hpp>
#include <Kite/DataComponents.hpp>
#include <Kite/Entity.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/SceneData.hpp>
#include <Kite/SceneDataDocument.hpp>
#include <Kite/TerrainCooker.hpp>

#include <algorithm>
#include <cctype>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Kite::Detail {
namespace {

constexpr std::string_view kSplinePassiveSection = "KitePlugin_6b6974652e73706c696e652f53706c696e65";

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

} // namespace

void ValidateM60AIAssets(
    const CookSnapshot& snapshot,
    const CookGraph&,
    const AssetLintOptions&,
    bool,
    std::vector<CookGraphDiagnostic>& outDiagnostics) {

    const std::vector<std::string> projProv = {
        snapshot.ProjectPath.empty() ? "Project.kiteproj" : PathToUtf8(snapshot.ProjectPath.filename())
    };
    bool projectHasNavMesh = false;
    std::unordered_map<std::string, CookedBehaviorTreeAsset> validTrees;

    // 1. Validate all BehaviorTree .kiteasset files in project
    for (const auto& file : snapshot.Files) {
        const std::string lower = LowerAscii(file.RelativePath);
        if (lower.ends_with(".navmesh") || lower.ends_with(".kitenav")) {
            projectHasNavMesh = true;
        }
        if (!lower.ends_with(".kiteasset")) continue;
        const AssetKind kind = AssetDSL::PeekAssetKindFromFile(file.AbsolutePath);
        if (kind == AssetKind::NavMesh) {
            projectHasNavMesh = true;
            continue;
        }
        const std::string text = FileSystem::ReadTextFile(file.AbsolutePath);
        const bool isBt = (kind == AssetKind::BehaviorTree) ||
                          (text.find("Kind: BehaviorTree") != std::string::npos);
        if (!isBt) continue;
        CookedBehaviorTreeAsset tree{};
        std::string err;
        if (!AICooker::ParseBehaviorTreeText(text, tree, err)) {
            if (!tree.UndeclaredKeys.empty()) {
                for (const auto& badKey : tree.UndeclaredKeys) {
                    outDiagnostics.push_back(CookGraphDiagnostic{
                        CookGraphDiagnosticSeverity::Error, "I002",
                        file.RelativePath, "Blackboard." + badKey, badKey,
                        "BehaviorTree references undeclared Blackboard key '" + badKey + "'",
                        projProv
                    });
                }
            } else {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "I001",
                    file.RelativePath, "BehaviorTree", "",
                    "Malformed BehaviorTree asset: " + err,
                    projProv
                });
            }
        } else {
            validTrees[NormKey(file.RelativePath)] = std::move(tree);
        }
    }

    // 2. Validate AI passive components across scenes
    for (const auto& file : snapshot.Files) {
        if (!LowerAscii(file.RelativePath).ends_with(".kitescene")) continue;
        const std::string sceneText = FileSystem::ReadTextFile(file.AbsolutePath);
        if (sceneText.empty()) continue;

        SceneData sceneData;
        sceneData.SetPassiveOnlyDocument(true);
        if (!SceneDataDocument::Deserialize(sceneText, sceneData)) continue;

        const std::vector<std::string> sceneProv = { file.RelativePath };
        auto& reg = sceneData.GetRegistry();

        std::unordered_set<std::uint64_t> splineEntities;
        bool sceneHasNavHint = projectHasNavMesh ||
                               sceneText.find("NavMeshVolume") != std::string::npos ||
                               sceneText.find("NavMeshComponent") != std::string::npos;
        for (auto entHandle : reg.view<IDComponent>()) {
            Entity ent{ entHandle, &sceneData };
            const auto* passive = sceneData.GetPassiveSections(ent);
            if (!passive) continue;
            for (const auto& sec : *passive) {
                if (sec.SectionName == kSplinePassiveSection) {
                    splineEntities.insert(static_cast<std::uint64_t>(ent.GetComponent<IDComponent>().ID));
                }
            }
        }

        for (auto entHandle : reg.view<IDComponent>()) {
            Entity ent{ entHandle, &sceneData };
            const auto* passive = sceneData.GetPassiveSections(ent);
            if (!passive) continue;
            const std::uint64_t entId = static_cast<std::uint64_t>(ent.GetComponent<IDComponent>().ID);
            const std::string entLabel = (ent.HasComponent<TagComponent>() && !ent.GetComponent<TagComponent>().Tag.empty())
                ? ent.GetComponent<TagComponent>().Tag
                : ("Entity#" + std::to_string(entId));

            for (const auto& sec : *passive) {
                std::string payload;
                if (!TryExtractPayload(sec.Lines, payload)) continue;

                if (sec.SectionName == kAIAgentPassiveSection) {
                    ParsedPassiveAIAgent agent{};
                    if (!AICooker::ParsePassiveAIAgentPayload(payload, agent)) {
                        outDiagnostics.push_back(CookGraphDiagnostic{
                            CookGraphDiagnosticSeverity::Error, "I001",
                            file.RelativePath, entLabel + ".AIAgent", "",
                            "Malformed kite.ai/AIAgent payload", sceneProv
                        });
                        continue;
                    }

                    const CookedBehaviorTreeAsset* btPtr = nullptr;
                    if (!agent.BehaviorTreeAssetPath.empty()) {
                        const std::string norm = NormKey(agent.BehaviorTreeAssetPath);
                        const auto it = validTrees.find(norm);
                        if (it == validTrees.end()) {
                            outDiagnostics.push_back(CookGraphDiagnostic{
                                CookGraphDiagnosticSeverity::Error, "I001",
                                file.RelativePath, entLabel + ".AIAgent.BehaviorTreeAssetPath",
                                agent.BehaviorTreeAssetPath,
                                "Referenced BehaviorTree asset is missing or invalid: " + agent.BehaviorTreeAssetPath,
                                sceneProv
                            });
                        } else {
                            btPtr = &it->second;
                        }
                    }

                    if (agent.PatrolSplineUUID != 0u && !splineEntities.contains(agent.PatrolSplineUUID)) {
                        outDiagnostics.push_back(CookGraphDiagnostic{
                            CookGraphDiagnosticSeverity::Warning, "I003",
                            file.RelativePath, entLabel + ".AIAgent.PatrolSplineUUID",
                            std::to_string(agent.PatrolSplineUUID),
                            "PatrolSplineUUID does not match a spline entity in this scene",
                            sceneProv
                        });
                    } else if (btPtr && AICooker::TreeContainsNodeKind(*btPtr, CookedBTNodeKind::FollowSplinePatrol) &&
                               agent.PatrolSplineUUID == 0u) {
                        outDiagnostics.push_back(CookGraphDiagnostic{
                            CookGraphDiagnosticSeverity::Warning, "I003",
                            file.RelativePath, entLabel + ".AIAgent.PatrolSplineUUID", "",
                            "BehaviorTree uses FollowSplinePatrol but PatrolSplineUUID is 0",
                            sceneProv
                        });
                    }

                    if (btPtr && AICooker::TreeContainsNodeKind(*btPtr, CookedBTNodeKind::MoveTo) && !sceneHasNavHint) {
                        outDiagnostics.push_back(CookGraphDiagnostic{
                            CookGraphDiagnosticSeverity::Warning, "I004",
                            file.RelativePath, entLabel + ".AIAgent.NavMesh", "",
                            "BehaviorTree uses MoveTo but no NavMesh asset/volume was found; agent will use direct fallback steering",
                            sceneProv
                        });
                    }
                } else if (sec.SectionName == kAIPerceptionPassiveSection) {
                    ParsedPassiveAIPerception perc{};
                    if (AICooker::ParsePassiveAIPerceptionPayload(payload, perc)) {
                        if (perc.SightRange <= 0.0f || perc.HorizontalFovDeg <= 0.0f || perc.HorizontalFovDeg > 360.0f) {
                            outDiagnostics.push_back(CookGraphDiagnostic{
                                CookGraphDiagnosticSeverity::Warning, "I004",
                                file.RelativePath, entLabel + ".AIPerception", "",
                                "AIPerception has invalid SightRange or HorizontalFovDeg",
                                sceneProv
                            });
                        }
                    }
                }
            }
        }
    }
}

} // namespace Kite::Detail
