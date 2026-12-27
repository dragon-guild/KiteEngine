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

#include "EntityInspectorInternal.hpp"

#include <Kite/Components.hpp>
#include <Kite/DestructibleComponent.hpp>
#include <Kite/Project.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneDestructionSystem.hpp>
#include <Kite/SceneRenderSettings.hpp>

#include <glm/gtc/type_ptr.hpp>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace Kite {
namespace {

    struct FractureToolState {
        int Mode = 2; // 0=uniform, 1=radial, 2=brick, 3=planar
        int SiteCount = 12;
        int SliceCount = 6;
        int Seed = 1337;
        float AnchorHeight = 0.5f;
        float ExplodedView = 0.0f;
        bool UseAnchorBox = false;
        glm::vec3 AnchorBoxMin{ -1.5f, 0.0f, -0.5f };
        glm::vec3 AnchorBoxMax{  1.5f, 0.6f,  0.5f };
        int BrickGrid[3]{ 6, 6, 1 };
        char ExteriorMatPath[260]{ "materials/ProtoGrid_Floor.kiteasset" };
        char InteriorMatPath[260]{ "materials/Dark_Metal_Inst_Base.kiteasset" };
        char OutputAssetPath[260]{ "destruction/DEST_Custom.kiteasset" };
        std::string StatusMessage;
    };

    FractureToolState& GetFractureToolState() {
        static FractureToolState s_State;
        return s_State;
    }

    const char* FractureModeCliArg(int mode) {
        switch (mode) {
            case 1: return "radial";
            case 2: return "brick";
            case 3: return "planar";
            default: return "uniform";
        }
    }

    std::string ResolveKiteCookerExecutable() {
        const std::filesystem::path candidates[] = {
            std::filesystem::current_path() / "KiteCooker.exe",
            std::filesystem::current_path() / "build" / "Tools" / "KiteCooker" / "Release" / "KiteCooker.exe",
            std::filesystem::current_path() / "build" / "Tools" / "KiteCooker" / "Debug" / "KiteCooker.exe"
        };
        std::error_code ec;
        for (const auto& c : candidates) {
            if (std::filesystem::exists(c, ec)) {
                return "\"" + c.generic_string() + "\"";
            }
        }
        return "KiteCooker";
    }

    void DrawDestructibleInspector(const InspectorDrawContext& ctx) {
        Entity entity = ctx.SelectedEntity;
        DrawCustomComponentCard<DestructibleComponent>("DestructibleComponent", entity, [&](DestructibleComponent& dc) {
            char pathBuf[512] = {};
            std::snprintf(pathBuf, sizeof(pathBuf), "%s", dc.DestructibleAssetPath.c_str());
            if (ImGui::InputText("Asset Path", pathBuf, sizeof(pathBuf))) {
                dc.DestructibleAssetPath = pathBuf;
            }

            ImGui::DragFloat("Damage Scale", &dc.DamageScale, 0.05f, 0.01f, 20.0f);
            ImGui::DragFloat("Threshold L0 (Swap)", &dc.ThresholdL0, 1.0f, 1.0f, 5000.0f);
            ImGui::DragFloat("Threshold L1 (Sub-Fracture)", &dc.ThresholdL1, 1.0f, 1.0f, 5000.0f);
            ImGui::DragFloat("Threshold L2 (Shatter)", &dc.ThresholdL2, 1.0f, 1.0f, 5000.0f);
            ImGui::Checkbox("Spawn Debris FX", &dc.SpawnDebrisFX);
            ImGui::Checkbox("Secondary Sub-Fracture", &dc.EnableSecondarySubFracture);
            ImGui::DragFloat("Debris Lifetime (s)", &dc.DebrisLifetimeSec, 0.25f, 1.0f, 120.0f);
            ImGui::DragFloat("Fade Out (s)", &dc.FadeOutSec, 0.1f, 0.1f, 15.0f);

            ImGui::Separator();
            ImGui::Text("Runtime Intact Ratio: %.1f%%", dc.RuntimeIntactRatio * 100.0f);
            ImGui::ProgressBar(dc.RuntimeIntactRatio, ImVec2(-1.0f, 0.0f));

            if (ctx.Panel && InspectorAccess::HasActiveRenderSettings(*ctx.Panel)) {
                auto& rs = InspectorAccess::ActiveRenderSettings(*ctx.Panel);
                bool showConn = rs.ShowDestructionConnectivity;
                if (ImGui::Checkbox("Show Connectivity Overlay", &showConn)) {
                    rs.ShowDestructionConnectivity = showConn;
                    rs.DebugDraw.ShowDestructionConnectivity = showConn;
                    if (showConn) rs.DebugDraw.Enabled = true;
                }
            }

            ImGui::Separator();
            if (ImGui::CollapsingHeader("Fracture Tool", ImGuiTreeNodeFlags_DefaultOpen)) {
                auto& st = GetFractureToolState();
                const char* modeItems[] = { "Voronoi Uniform", "Voronoi Radial", "Brick / Masonry", "Planar Slice" };
                ImGui::Combo("Mode", &st.Mode, modeItems, IM_ARRAYSIZE(modeItems));
                if (st.Mode == 2) {
                    ImGui::InputInt3("Brick Grid", st.BrickGrid);
                } else if (st.Mode == 3) {
                    ImGui::SliderInt("Slice Count", &st.SliceCount, 2, 24);
                } else {
                    ImGui::SliderInt("Site Count", &st.SiteCount, 2, 64);
                }
                ImGui::InputInt("Seed", &st.Seed);
                ImGui::DragFloat("Anchor Height", &st.AnchorHeight, 0.05f, 0.0f, 10.0f);

                bool anchorBoxChanged = ImGui::Checkbox("Use Anchor Support Box", &st.UseAnchorBox);
                if (st.UseAnchorBox) {
                    anchorBoxChanged |= ImGui::DragFloat3("Anchor Box Min", glm::value_ptr(st.AnchorBoxMin), 0.05f);
                    anchorBoxChanged |= ImGui::DragFloat3("Anchor Box Max", glm::value_ptr(st.AnchorBoxMax), 0.05f);
                }
                if (anchorBoxChanged && ctx.ScenePtr) {
                    ctx.ScenePtr->GetDestructionSystem().SetPreviewAnchorBox(
                        static_cast<entt::entity>(entity), st.UseAnchorBox, st.AnchorBoxMin, st.AnchorBoxMax);
                }

                if (ImGui::SliderFloat("Exploded View", &st.ExplodedView, 0.0f, 1.0f) && ctx.ScenePtr) {
                    ctx.ScenePtr->GetDestructionSystem().SetPreviewExplodedFactor(
                        *ctx.ScenePtr, static_cast<entt::entity>(entity), st.ExplodedView);
                }

                ImGui::InputText("Exterior Material", st.ExteriorMatPath, sizeof(st.ExteriorMatPath));
                ImGui::InputText("Interior Material", st.InteriorMatPath, sizeof(st.InteriorMatPath));
                ImGui::InputText("Output Asset", st.OutputAssetPath, sizeof(st.OutputAssetPath));

                if (ImGui::Button("Generate Fracture")) {
                    const std::string cookerExe = ResolveKiteCookerExecutable();
                    std::filesystem::path outPath = st.OutputAssetPath;
                    if (auto activeProj = Project::GetActive(); activeProj && outPath.is_relative()) {
                        outPath = Project::GetAssetFileSystemPath(st.OutputAssetPath);
                    }
                    glm::vec3 boxSize{ 3.0f, 3.0f, 0.5f };
                    std::string sourceArg;
                    if (entity.HasComponent<TransformComponent>()) {
                        boxSize = glm::max(entity.GetComponent<TransformComponent>().Scale, glm::vec3(0.2f));
                    }
                    if (entity.HasComponent<MeshInstance3D>()) {
                        const auto& mp = entity.GetComponent<MeshInstance3D>().AssetPath;
                        if (!mp.empty() && mp.rfind("builtin://", 0) != 0) {
                            sourceArg = " --source \"" + mp + "\"";
                        }
                    }

                    char cmd[2048] = {};
                    const std::string assetName = outPath.stem().string().empty() ? "DEST_Custom" : outPath.stem().string();
                    const std::string anchorBoxArg = st.UseAnchorBox
                        ? (" --anchor-box " +
                           std::to_string(st.AnchorBoxMin.x) + "," + std::to_string(st.AnchorBoxMin.y) + "," + std::to_string(st.AnchorBoxMin.z) + "," +
                           std::to_string(st.AnchorBoxMax.x) + "," + std::to_string(st.AnchorBoxMax.y) + "," + std::to_string(st.AnchorBoxMax.z))
                        : "";
                    std::snprintf(cmd, sizeof(cmd),
                        "%s fracture --name \"%s\" --output \"%s\" --mode %s --box %.3f,%.3f,%.3f "
                        "--sites %d --slices %d --brick-grid %d,%d,%d --seed %d --anchor-height %.3f "
                        "--exterior-material \"%s\" --interior-material \"%s\"%s%s",
                        cookerExe.c_str(), assetName.c_str(), outPath.generic_string().c_str(),
                        FractureModeCliArg(st.Mode), boxSize.x, boxSize.y, boxSize.z,
                        st.SiteCount, st.SliceCount, st.BrickGrid[0], st.BrickGrid[1], st.BrickGrid[2],
                        st.Seed, st.AnchorHeight, st.ExteriorMatPath, st.InteriorMatPath,
                        sourceArg.c_str(), anchorBoxArg.c_str());

                    const int rc = std::system(cmd);
                    if (rc == 0) {
                        dc.DestructibleAssetPath = st.OutputAssetPath;
                        if (ctx.ScenePtr) {
                            ctx.ScenePtr->GetDestructionSystem().InvalidateAssetCache(dc.DestructibleAssetPath);
                            if (st.ExplodedView > 0.001f) {
                                ctx.ScenePtr->GetDestructionSystem().SetPreviewExplodedFactor(
                                    *ctx.ScenePtr, static_cast<entt::entity>(entity), st.ExplodedView);
                            }
                        }
                        st.StatusMessage = "Generated fracture asset cleanly.";
                    } else {
                        st.StatusMessage = "Fracture CLI returned code " + std::to_string(rc);
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button("Test Impact") && ctx.ScenePtr && entity.HasComponent<TransformComponent>()) {
                    const glm::vec3 pos = glm::vec3(entity.GetComponent<TransformComponent>().WorldMatrix[3]);
                    ctx.ScenePtr->GetDestructionSystem().SetPreviewExplodedFactor(*ctx.ScenePtr, static_cast<entt::entity>(entity), 0.0f);
                    st.ExplodedView = 0.0f;
                    ctx.ScenePtr->GetDestructionSystem().ApplyRadialDamage(
                        *ctx.ScenePtr, ctx.ScenePtr->GetPhysicsScene(), pos, 2.5f, 150.0f, 18.0f, 1.0f);
                }
                ImGui::SameLine();
                if (ImGui::Button("Reset Destructible") && ctx.ScenePtr) {
                    st.ExplodedView = 0.0f;
                    ctx.ScenePtr->GetDestructionSystem().SetPreviewExplodedFactor(*ctx.ScenePtr, static_cast<entt::entity>(entity), 0.0f);
                    ctx.ScenePtr->GetDestructionSystem().ResetDestructible(
                        *ctx.ScenePtr, ctx.ScenePtr->GetPhysicsScene(), static_cast<entt::entity>(entity));
                }
                if (!st.StatusMessage.empty()) {
                    ImGui::TextDisabled("%s", st.StatusMessage.c_str());
                }
            }
        });
    }

} // namespace

void RegisterBuiltinCustomInspector_Destruction() {
    CustomInspectorEntry entry;
    entry.DrawCardFn = DrawDestructibleInspector;
    ComponentInspectorRegistry::Get().Register("DestructibleComponent", std::move(entry));
}

} // namespace Kite
