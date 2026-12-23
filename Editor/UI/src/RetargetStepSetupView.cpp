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

#include "AnimationStudioInternal.hpp"
#include <Kite/RetargetToolPanel.hpp>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

    void RetargetToolPanel::RenderStepSetupView(float width, float height) {
        if (m_AllSkeletonPaths.empty()) DiscoverAllSkeletonPaths();

        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 30.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##RTStep1SetupPane", ImVec2(width, height), false);
        DrawStudioPaneShell(ImGui::GetWindowDrawList(), panePos, ImVec2(panePos.x + width, panePos.y + height), kHeaderH);

        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        ImGui::GetWindowDrawList()->AddText(
            boldFont, ImGui::GetFontSize(), ImVec2(panePos.x + 10.0f, panePos.y + 7.0f),
            EditorTheme::ToU32(EditorTheme::TextPrimary), "Step 1 — Source & Target");

        ImGui::SetCursorPos(ImVec2(10.0f, kHeaderH + 8.0f));
        ImGui::BeginChild("##RTStep1Scroll", ImVec2(std::max(40.0f, width - 20.0f), std::max(40.0f, height - kHeaderH - 16.0f)), false);

        // Source Character Card
        if (EditorWidgets::BeginComponentCardSvg("RTSourceCard", "Source Character (From)", EditorIconId::Joint, m_SourceSkeleton != nullptr)) {
            const std::string srcSkelLabel = m_SourceSkeleton
                ? (m_SourceSkeletonDef.Name + " (" + PathToUtf8(m_SourceSkeletonPath.filename()) + ")")
                : "<Select Source Skeleton>";
            ImGui::TextUnformatted("Skeleton");
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::BeginCombo("##RTSrcSkel", srcSkelLabel.c_str())) {
                for (const auto& sp : m_AllSkeletonPaths) {
                    const bool sel = (sp == m_SourceSkeletonPath);
                    if (ImGui::Selectable(PathToUtf8(sp.filename()).c_str(), sel)) {
                        SetSourceSkeleton(sp);
                    }
                }
                ImGui::EndCombo();
            }

            ImGui::TextUnformatted("Preview Mesh");
            const std::string srcMeshLabel = m_SourceMeshPath.empty() ? "<None>" : PathToUtf8(m_SourceMeshPath.filename());
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::BeginCombo("##RTSrcMesh", srcMeshLabel.c_str())) {
                for (const auto& mp : m_CompatibleSourceMeshPaths) {
                    if (ImGui::Selectable(PathToUtf8(mp.filename()).c_str(), mp == m_SourceMeshPath)) {
                        SetSourceMeshPath(mp);
                    }
                }
                ImGui::EndCombo();
            }

            ImGui::TextUnformatted("Preview / Source Clip");
            const std::string srcClipLabel = m_SourceClipPath.empty() ? "<None>" : PathToUtf8(m_SourceClipPath.filename());
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::BeginCombo("##RTSrcClip", srcClipLabel.c_str())) {
                for (const auto& cp : m_CompatibleSourceClipPaths) {
                    if (ImGui::Selectable(PathToUtf8(cp.filename()).c_str(), cp == m_SourceClipPath)) {
                        SetSourceClip(cp);
                    }
                }
                ImGui::EndCombo();
            }
            if (m_SourceSkeleton) {
                ImGui::TextDisabled("Bones: %zu", m_SourceSkeleton->GetBoneCount());
            }
            EditorWidgets::EndComponentCard();
        }

        ImGui::Spacing();

        // Target Character Card
        if (EditorWidgets::BeginComponentCardSvg("RTTargetCard", "Target Character (To)", EditorIconId::Joint, m_TargetSkeleton != nullptr)) {
            const std::string tgtSkelLabel = m_TargetSkeleton
                ? (m_TargetSkeletonDef.Name + " (" + PathToUtf8(m_TargetSkeletonPath.filename()) + ")")
                : "<Select Target Skeleton>";
            ImGui::TextUnformatted("Skeleton");
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::BeginCombo("##RTTgtSkel", tgtSkelLabel.c_str())) {
                for (const auto& sp : m_AllSkeletonPaths) {
                    const bool sel = (sp == m_TargetSkeletonPath);
                    if (ImGui::Selectable(PathToUtf8(sp.filename()).c_str(), sel)) {
                        SetTargetSkeleton(sp);
                    }
                }
                ImGui::EndCombo();
            }

            ImGui::TextUnformatted("Preview Mesh");
            const std::string tgtMeshLabel = m_TargetMeshPath.empty() ? "<None>" : PathToUtf8(m_TargetMeshPath.filename());
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::BeginCombo("##RTTgtMesh", tgtMeshLabel.c_str())) {
                for (const auto& mp : m_CompatibleTargetMeshPaths) {
                    if (ImGui::Selectable(PathToUtf8(mp.filename()).c_str(), mp == m_TargetMeshPath)) {
                        SetTargetMeshPath(mp);
                    }
                }
                ImGui::EndCombo();
            }
            if (m_TargetSkeleton) {
                ImGui::TextDisabled("Bones: %zu", m_TargetSkeleton->GetBoneCount());
            }
            EditorWidgets::EndComponentCard();
        }

        ImGui::Spacing();
        if (ImGui::SmallButton("Refresh Assets##RTSetup")) {
            RefreshCompatibleAssets();
        }
        ImGui::Spacing();

        // Compatibility summary
        if (IsStep1Ready()) {
            const bool sameSig = (!m_SourceSkeletonDef.CompatibilitySignature.empty() &&
                                  m_SourceSkeletonDef.CompatibilitySignature == m_TargetSkeletonDef.CompatibilitySignature);
            DrawStudioMetricPill("Source", std::to_string(m_SourceSkeleton->GetBoneCount()).c_str());
            ImGui::SameLine(0.0f, 6.0f);
            DrawStudioMetricPill("Target", std::to_string(m_TargetSkeleton->GetBoneCount()).c_str());
            ImGui::SameLine(0.0f, 6.0f);
            DrawStudioMetricPill("Signature", sameSig ? "Identical" : "Remap Needed",
                                 sameSig ? &EditorTheme::PlayGreen : &EditorTheme::WarningAmber);
        } else {
            ImGui::TextDisabled("Select both Source and Target Skeletons to proceed to bone mapping.");
        }

        ImGui::Spacing();
        ImGui::BeginDisabled(!IsStep1Ready());
        if (EditorWidgets::AccentButton("Next: Map & Align  ->##RTNext2", EditorTheme::AccentPrimary, ImVec2(-1.0f, 30.0f))) {
            m_Step = RetargetWizardStep::MapAndAlign;
        }
        ImGui::EndDisabled();

        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

} // namespace Kite
