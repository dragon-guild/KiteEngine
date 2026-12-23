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
#include <Kite/ControlRigStudioPanel.hpp>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

    void ControlRigStudioPanel::RenderBottomDrawerPane(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 30.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##CRBottomDrawer", ImVec2(width, height), false);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(dl, panePos, ImVec2(panePos.x + width, panePos.y + height), kHeaderH);

        ImGui::SetCursorPos(ImVec2(8.0f, 3.0f));
        const bool isGraph = (m_BottomDrawerTab == ControlRigBottomDrawerTab::RigGraph);
        if (EditorWidgets::SegmentedTextButton("##CRDrawerGraph", nullptr, "Rig Graph", isGraph,
                                               "Edit Forward/Backward Solve RigGraph nodes", 88.0f)) {
            m_BottomDrawerTab = ControlRigBottomDrawerTab::RigGraph;
        }
        ImGui::SameLine(0.0f, 3.0f);
        if (EditorWidgets::SegmentedTextButton("##CRDrawerTimeline", nullptr, "Control Timeline", !isGraph,
                                               "Keyframe controls, import clip via backward solve, and bake", 120.0f)) {
            m_BottomDrawerTab = ControlRigBottomDrawerTab::ControlTimeline;
        }

        ImGui::SetCursorPos(ImVec2(2.0f, kHeaderH + 2.0f));
        const float bodyW = std::max(40.0f, width - 4.0f);
        const float bodyH = std::max(40.0f, height - kHeaderH - 4.0f);
        if (m_BottomDrawerTab == ControlRigBottomDrawerTab::RigGraph) {
            RenderGraphCanvasPane(bodyW, bodyH);
        } else {
            RenderSequenceTimelinePane(bodyW, bodyH);
        }

        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    void ControlRigStudioPanel::RenderSequenceTimelinePane(float width, float height) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##CRSequenceTimelinePane", ImVec2(width, height), false);

        // Transport & keying bar
        ImGui::SetCursorPos(ImVec2(8.0f, 6.0f));
        if (ImGui::SmallButton(m_Playing ? "Pause##CRSeq" : "Play##CRSeq")) {
            m_Playing = !m_Playing;
        }
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::Checkbox("Loop##CRSeq", &m_Looping);
        ImGui::SameLine(0.0f, 8.0f);

        const float dur = std::max(0.1f, m_RigSequence.Duration);
        float t = m_PreviewTimeSeconds;
        ImGui::SetNextItemWidth(std::clamp(width * 0.22f, 90.0f, 190.0f));
        if (ImGui::SliderFloat("##CRSeqTime", &t, 0.0f, dur, "%.2fs")) {
            SetPreviewTimeSeconds(t);
        }
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::SetNextItemWidth(68.0f);
        if (ImGui::DragFloat("Dur##CRSeq", &m_RigSequence.Duration, 0.05f, 0.1f, 60.0f, "%.2fs")) {
            m_RigSequence.Duration = std::max(0.1f, m_RigSequence.Duration);
            m_PreviewTimeSeconds = std::min(m_PreviewTimeSeconds, m_RigSequence.Duration);
        }
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::Checkbox("Auto-Key##CRSeq", &m_RigAutoKey);
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::SmallButton("Key Sel##CRSeq")) KeySelectedRigControl(m_PreviewTimeSeconds);
        ImGui::SameLine(0.0f, 3.0f);
        if (ImGui::SmallButton("Key All##CRSeq")) KeyAllRigControls(m_PreviewTimeSeconds);
        ImGui::SameLine(0.0f, 3.0f);
        if (ImGui::SmallButton("Clear##CRSeq")) {
            m_RigSequence.Tracks.clear();
        }

        // Track lanes with diamond keyframes and playhead scrubbing
        const float tracksH = std::max(40.0f, height - 68.0f);
        ImGui::SetCursorPos(ImVec2(8.0f, 34.0f));
        ImGui::BeginChild("##CRSeqTracks", ImVec2(std::max(40.0f, width - 16.0f), tracksH), true);
        const float labelColW = std::clamp(width * 0.22f, 120.0f, 200.0f);
        const float laneW = std::max(80.0f, width - labelColW - 44.0f);
        ImDrawList* dl = ImGui::GetWindowDrawList();

        if (m_RigSequence.Tracks.empty()) {
            ImGui::TextDisabled("No control keyframes yet. Enable Auto-Key or click Key Sel / Key All, or import a clip below.");
        } else {
            constexpr float kRowH = 22.0f;
            for (const auto& track : m_RigSequence.Tracks) {
                ImGui::PushID(track.ControlName.c_str());
                const bool sel = (m_SelectedRigControlName == track.ControlName);
                const ImVec2 rowMin = ImGui::GetCursorScreenPos();
                if (ImGui::Selectable(track.ControlName.c_str(), sel, 0, ImVec2(labelColW - 6.0f, kRowH - 2.0f))) {
                    SetSelectedRigControlName(track.ControlName);
                }

                const ImVec2 laneMin(rowMin.x + labelColW, rowMin.y + 1.0f);
                const ImVec2 laneMax(laneMin.x + laneW, laneMin.y + kRowH - 3.0f);
                dl->AddRectFilled(laneMin, laneMax, EditorTheme::ToU32(EditorTheme::BgRecessed), 2.0f);
                dl->AddRect(laneMin, laneMax, EditorTheme::ToU32(EditorTheme::BorderSubtle), 2.0f);

                // Click/drag lane to scrub
                ImGui::SetCursorScreenPos(laneMin);
                ImGui::InvisibleButton("##LaneScrub", ImVec2(laneW, kRowH - 3.0f));
                if (ImGui::IsItemActive()) {
                    const float frac = std::clamp((ImGui::GetIO().MousePos.x - laneMin.x) / std::max(1.0f, laneW), 0.0f, 1.0f);
                    SetPreviewTimeSeconds(frac * dur);
                }

                // Draw keyframe diamonds across Position/Rotation/Scale/Scalar channels
                const float midY = (laneMin.y + laneMax.y) * 0.5f;
                auto drawDiamond = [&](float ts, const ImVec4& col, float d) {
                    const float frac = std::clamp(ts / dur, 0.0f, 1.0f);
                    const float x = laneMin.x + frac * laneW;
                    const ImU32 ucol = EditorTheme::ToU32(col);
                    dl->AddQuadFilled(ImVec2(x, midY - d), ImVec2(x + d, midY),
                                      ImVec2(x, midY + d), ImVec2(x - d, midY), ucol);
                };
                const ImVec4 posCol = sel ? EditorTheme::AccentPrimary : EditorTheme::TextSecondary;
                for (const auto& k : track.Positions) drawDiamond(k.TimeStamp, posCol, 4.0f);
                for (const auto& k : track.Rotations) drawDiamond(k.TimeStamp, EditorTheme::InfoBlue, 3.5f);
                for (const auto& k : track.Scales)    drawDiamond(k.TimeStamp, EditorTheme::PlayGreen, 3.0f);
                for (const auto& k : track.Scalars)   drawDiamond(k.TimeStamp, EditorTheme::CompileCyan, 3.5f);

                // Playhead line
                const float phX = laneMin.x + std::clamp(m_PreviewTimeSeconds / dur, 0.0f, 1.0f) * laneW;
                dl->AddLine(ImVec2(phX, laneMin.y), ImVec2(phX, laneMax.y),
                            EditorTheme::ToU32(EditorTheme::WarningAmber), 1.5f);

                ImGui::SetCursorScreenPos(ImVec2(rowMin.x, rowMin.y + kRowH));
                ImGui::PopID();
            }
        }
        ImGui::EndChild();

        // Footer: Import Clip (Backward Solve) & Bake to Clip
        ImGui::SetCursorPos(ImVec2(8.0f, height - 29.0f));
        if (!m_CompatibleClipPaths.empty()) {
            if (m_ImportClipComboIdx >= static_cast<int>(m_CompatibleClipPaths.size())) m_ImportClipComboIdx = 0;
            const std::string clipPreview = PathToUtf8(m_CompatibleClipPaths[static_cast<size_t>(m_ImportClipComboIdx)].filename());
            ImGui::SetNextItemWidth(std::clamp(width * 0.28f, 110.0f, 220.0f));
            if (ImGui::BeginCombo("##CRImportClipCombo", clipPreview.c_str())) {
                for (size_t i = 0; i < m_CompatibleClipPaths.size(); ++i) {
                    const bool isSel = (static_cast<int>(i) == m_ImportClipComboIdx);
                    if (ImGui::Selectable(PathToUtf8(m_CompatibleClipPaths[i].filename()).c_str(), isSel)) {
                        m_ImportClipComboIdx = static_cast<int>(i);
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine(0.0f, 4.0f);
            if (ImGui::SmallButton("Import Clip (Bwd)")) {
                std::string err;
                if (!ImportClipToControlRig(m_CompatibleClipPaths[static_cast<size_t>(m_ImportClipComboIdx)], &err)) {
                    m_StatusMessage = err;
                    m_StatusIsError = true;
                }
            }
        } else {
            ImGui::TextDisabled("No compatible clips for Backward Solve");
        }

        ImGui::SameLine(0.0f, 10.0f);
        if (ImGui::SmallButton("Bake to Clip")) {
            RigBakeOptions opts;
            opts.ClipName = m_Document.GetDefinition().Name + "_Baked";
            opts.SkeletonRef = m_Document.GetDefinition().SkeletonRef;
            std::string err;
            if (!BakeRigSequenceToClip(ComputeDefaultBakePath(), opts, &err)) {
                m_StatusMessage = err;
                m_StatusIsError = true;
            }
        }
        ImGui::SameLine(0.0f, 4.0f);
        if (EditorWidgets::AccentButton("Bake & Open in Animation Studio##CRSeq", EditorTheme::AccentPrimary, ImVec2(220.0f, 22.0f))) {
            RigBakeOptions opts;
            opts.ClipName = m_Document.GetDefinition().Name + "_Baked";
            opts.SkeletonRef = m_Document.GetDefinition().SkeletonRef;
            std::string err;
            if (!BakeAndOpenInAnimationStudio(ComputeDefaultBakePath(), opts, &err)) {
                m_StatusMessage = err;
                m_StatusIsError = true;
            }
        }

        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

} // namespace Kite
