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

#include <array>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    constexpr std::array<RetargetChainRole, 9> kChainRoleOrder = {
        RetargetChainRole::Root,
        RetargetChainRole::Spine,
        RetargetChainRole::Head,
        RetargetChainRole::ArmLeft,
        RetargetChainRole::ArmRight,
        RetargetChainRole::LegLeft,
        RetargetChainRole::LegRight,
        RetargetChainRole::Auxiliary,
        RetargetChainRole::None
    };

    bool DrawBonePickComboRT(const char* id, std::string& ioBone, const Skeleton* skel) {
        bool changed = false;
        const char* preview = ioBone.empty() ? "<unmapped>" : ioBone.c_str();
        if (ImGui::BeginCombo(id, preview)) {
            if (ImGui::Selectable("<unmapped>", ioBone.empty())) {
                ioBone.clear();
                changed = true;
            }
            if (skel) {
                for (const auto& b : skel->GetBones()) {
                    if (ImGui::Selectable(b.Name.c_str(), ioBone == b.Name)) {
                        ioBone = b.Name;
                        changed = true;
                    }
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    }

} // namespace

    bool RetargetToolPanel::AddMapping(const RetargetJointMapping& mapping, std::string* outError) {
        if (!m_Document.AddMapping(mapping, outError)) return false;
        RefreshAfterUndoRedo();
        return true;
    }

    bool RetargetToolPanel::UpdateMapping(const RetargetJointMapping& mapping, std::string* outError) {
        if (!m_Document.UpdateMapping(mapping, outError)) return false;
        RefreshAfterUndoRedo();
        return true;
    }

    bool RetargetToolPanel::RemoveMapping(const AnimationId& mappingId, std::string* outError) {
        if (!m_Document.RemoveMapping(mappingId, outError)) return false;
        if (m_SelectedMappingId == mappingId) m_SelectedMappingId.clear();
        RefreshAfterUndoRedo();
        return true;
    }

    size_t RetargetToolPanel::AutoMapBones(std::string* outError) {
        if (outError) outError->clear();
        if (!m_SourceSkeleton || !m_TargetSkeleton) {
            const std::string msg = "Both Source and Target Skeletons must be loaded to auto-map bones.";
            if (outError) *outError = msg;
            m_StatusMessage = msg;
            m_StatusIsError = true;
            return 0;
        }

        const auto& srcBones = m_SourceSkeleton->GetBones();
        const auto& tgtBones = m_TargetSkeleton->GetBones();
        std::vector<RetargetJointMapping> generated;
        std::vector<bool> tgtUsed(tgtBones.size(), false);

        auto tryFindTarget = [&](const std::string& srcName, bool allowSubstring) -> int {
            const std::string sNorm = NormalizeRetargetJointName(srcName);
            const int sSide = DetectJointSide(srcName);
            for (size_t ti = 0; ti < tgtBones.size(); ++ti) {
                if (tgtUsed[ti]) continue;
                const std::string tNorm = NormalizeRetargetJointName(tgtBones[ti].Name);
                const int tSide = DetectJointSide(tgtBones[ti].Name);
                if (sSide != 0 && tSide != 0 && sSide != tSide) continue;
                if (sNorm == tNorm && !sNorm.empty()) return static_cast<int>(ti);
            }
            if (allowSubstring && !sNorm.empty()) {
                for (size_t ti = 0; ti < tgtBones.size(); ++ti) {
                    if (tgtUsed[ti]) continue;
                    const std::string tNorm = NormalizeRetargetJointName(tgtBones[ti].Name);
                    const int tSide = DetectJointSide(tgtBones[ti].Name);
                    if (sSide != tSide) continue;
                    if (tNorm.find(sNorm) != std::string::npos || sNorm.find(tNorm) != std::string::npos) {
                        return static_cast<int>(ti);
                    }
                }
            }
            return -1;
        };

        for (const auto& sb : srcBones) {
            int ti = tryFindTarget(sb.Name, false);
            if (ti < 0) ti = tryFindTarget(sb.Name, true);
            if (ti >= 0) {
                tgtUsed[static_cast<size_t>(ti)] = true;
                RetargetJointMapping m;
                m.MappingId = GenerateAnimationId();
                m.SourceBoneName = sb.Name;
                m.TargetBoneName = tgtBones[static_cast<size_t>(ti)].Name;
                m.ChainRole = InferRetargetChainRole(m.TargetBoneName);
                m.Required = (m.ChainRole == RetargetChainRole::Root ||
                              m.ChainRole == RetargetChainRole::Spine ||
                              m.ChainRole == RetargetChainRole::Head);
                generated.push_back(std::move(m));
            }
        }
        if (generated.empty()) {
            const std::string msg = "Auto-map found no matching joints between source and target rigs.";
            if (outError) *outError = msg;
            m_StatusMessage = msg;
            m_StatusIsError = true;
            return 0;
        }

        const bool ok = m_Document.Modify("Auto-Map Retarget Bones", [&](AnimationRetargetProfileDefinition& prof) {
            prof.JointMappings = generated;
            for (const auto& m : prof.JointMappings) {
                if (m.ChainRole == RetargetChainRole::Root) {
                    prof.SourceRootBoneName = m.SourceBoneName;
                    prof.TargetRootBoneName = m.TargetBoneName;
                    break;
                }
            }
            return true;
        }, outError);
        if (!ok) return 0;

        RefreshAfterUndoRedo();
        m_StatusMessage = "Auto-mapped " + std::to_string(generated.size()) + " joint pairs.";
        m_StatusIsError = false;
        return generated.size();
    }

    bool RetargetToolPanel::SetReferencePoseOverride(bool isSource,
                                                     const std::string& boneName,
                                                     const BoneTransform& localTransform,
                                                     std::string* outError) {
        if (boneName.empty()) {
            if (outError) *outError = "Bone name cannot be empty.";
            return false;
        }
        const bool ok = m_Document.Modify("Set Reference Pose Override", [&](AnimationRetargetProfileDefinition& prof) {
            auto& entries = isSource ? prof.SourceReferencePose : prof.TargetReferencePose;
            for (auto& e : entries) {
                if (e.BoneName == boneName) {
                    e.LocalTransform = localTransform;
                    prof.UseExplicitReferencePoses = true;
                    return true;
                }
            }
            entries.push_back({ boneName, localTransform });
            prof.UseExplicitReferencePoses = true;
            return true;
        }, outError);
        if (ok) RefreshAfterUndoRedo();
        return ok;
    }

    bool RetargetToolPanel::ClearReferencePoseOverrides(bool isSource, std::string* outError) {
        const bool ok = m_Document.Modify("Clear Reference Pose Overrides", [&](AnimationRetargetProfileDefinition& prof) {
            auto& entries = isSource ? prof.SourceReferencePose : prof.TargetReferencePose;
            if (entries.empty()) return false;
            entries.clear();
            if (prof.SourceReferencePose.empty() && prof.TargetReferencePose.empty()) {
                prof.UseExplicitReferencePoses = false;
            }
            return true;
        }, outError);
        if (ok) RefreshAfterUndoRedo();
        return ok;
    }

    void RetargetToolPanel::RenderStepMappingView(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 30.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##RTStep2MapPane", ImVec2(width, height), false);
        DrawStudioPaneShell(ImGui::GetWindowDrawList(), panePos, ImVec2(panePos.x + width, panePos.y + height), kHeaderH);

        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        ImGui::GetWindowDrawList()->AddText(
            boldFont, ImGui::GetFontSize(), ImVec2(panePos.x + 10.0f, panePos.y + 7.0f),
            EditorTheme::ToU32(EditorTheme::TextPrimary), "Step 2 — Map & Align");

        ImGui::SetCursorPos(ImVec2(10.0f, kHeaderH + 8.0f));
        ImGui::BeginChild("##RTStep2Scroll", ImVec2(std::max(40.0f, width - 20.0f), std::max(40.0f, height - kHeaderH - 16.0f)), false);

        // Top actions
        if (EditorWidgets::AccentButton("Auto-Map Bones##RTAutoMap", EditorTheme::AccentPrimary, ImVec2(138.0f, 26.0f))) {
            std::string err;
            AutoMapBones(&err);
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::SmallButton("+ Add##RTAddMap")) {
            RetargetJointMapping m;
            m.MappingId = GenerateAnimationId();
            if (m_SourceSkeleton && m_SourceSkeleton->GetBoneCount() > 0) m.SourceBoneName = m_SourceSkeleton->GetBones().front().Name;
            if (m_TargetSkeleton && m_TargetSkeleton->GetBoneCount() > 0) m.TargetBoneName = m_TargetSkeleton->GetBones().front().Name;
            m.ChainRole = RetargetChainRole::Auxiliary;
            m.Required = false;
            AddMapping(m);
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::SmallButton("Clear##RTClearMap")) {
            m_Document.Modify("Clear Mappings", [](AnimationRetargetProfileDefinition& p) {
                p.JointMappings.clear();
                return true;
            });
            RefreshAfterUndoRedo();
        }

        const auto& def = m_Document.GetDefinition();
        int mappedCoreChains = 0;
        for (size_t ci = 0; ci < 7; ++ci) {
            const RetargetChainRole role = kChainRoleOrder[ci];
            const bool found = std::any_of(def.JointMappings.begin(), def.JointMappings.end(),
                                           [&](const RetargetJointMapping& m) { return m.ChainRole == role; });
            if (found) ++mappedCoreChains;
        }
        char covBuf[32];
        std::snprintf(covBuf, sizeof(covBuf), "%d/7 core", mappedCoreChains);
        ImGui::SameLine(0.0f, 8.0f);
        const ImVec4 covCol = (mappedCoreChains >= 5) ? EditorTheme::PlayGreen
                            : (mappedCoreChains >= 2) ? EditorTheme::WarningAmber
                                                      : EditorTheme::ErrorRed;
        DrawStudioMetricPill("Coverage", covBuf, &covCol);
        ImGui::Spacing();

        // Chain-grouped mapping table with semantic status & dual-viewport hover highlight
        if (def.JointMappings.empty()) {
            ImGui::TextDisabled("No mappings yet. Click 'Auto-Map Bones' or '+ Add' to pair Source and Target joints.");
        } else {
            AnimationId deleteId;
            for (RetargetChainRole role : kChainRoleOrder) {
                std::vector<size_t> indices;
                for (size_t i = 0; i < def.JointMappings.size(); ++i) {
                    if (def.JointMappings[i].ChainRole == role) indices.push_back(i);
                }
                if (indices.empty()) continue;

                const bool allValid = std::all_of(indices.begin(), indices.end(), [&](size_t idx) {
                    const auto& m = def.JointMappings[idx];
                    return m_SourceSkeleton && m_TargetSkeleton &&
                           m_SourceSkeleton->FindBoneIndex(m.SourceBoneName) >= 0 &&
                           m_TargetSkeleton->FindBoneIndex(m.TargetBoneName) >= 0;
                });
                const ImVec4 dotCol = allValid ? EditorTheme::PlayGreen : EditorTheme::ErrorRed;
                ImGui::PushID(static_cast<int>(role));
                const std::string hdr = std::string(RetargetChainRoleLabel(role)) + " (" + std::to_string(indices.size()) + ")";
                ImGui::TextColored(dotCol, "%s", allValid ? "[OK]" : "[!]");
                ImGui::SameLine(0.0f, 6.0f);
                if (ImGui::CollapsingHeader(hdr.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                    for (size_t idx : indices) {
                        RetargetJointMapping copy = def.JointMappings[idx];
                        ImGui::PushID(copy.MappingId.c_str());

                        const bool sValid = m_SourceSkeleton && m_SourceSkeleton->FindBoneIndex(copy.SourceBoneName) >= 0;
                        const bool tValid = m_TargetSkeleton && m_TargetSkeleton->FindBoneIndex(copy.TargetBoneName) >= 0;
                        const ImVec4 rowCol = (sValid && tValid) ? EditorTheme::PlayGreen
                                            : copy.Required      ? EditorTheme::ErrorRed
                                                                 : EditorTheme::WarningAmber;
                        ImGui::GetWindowDrawList()->AddCircleFilled(
                            ImVec2(ImGui::GetCursorScreenPos().x + 5.0f, ImGui::GetCursorScreenPos().y + 10.0f),
                            3.5f, EditorTheme::ToU32(rowCol));
                        ImGui::Dummy(ImVec2(12.0f, 0.0f));
                        ImGui::SameLine(0.0f, 2.0f);

                        const float colW = std::max(60.0f, (width - 115.0f) * 0.48f);
                        bool rowChanged = false;
                        ImGui::SetNextItemWidth(colW);
                        rowChanged |= DrawBonePickComboRT("##SrcB", copy.SourceBoneName, m_SourceSkeleton.get());
                        const bool hSrc = ImGui::IsItemHovered();
                        ImGui::SameLine(0.0f, 4.0f);
                        ImGui::TextDisabled("->");
                        ImGui::SameLine(0.0f, 4.0f);
                        ImGui::SetNextItemWidth(colW);
                        rowChanged |= DrawBonePickComboRT("##TgtB", copy.TargetBoneName, m_TargetSkeleton.get());
                        const bool hTgt = ImGui::IsItemHovered();
                        ImGui::SameLine(0.0f, 4.0f);
                        if (ImGui::SmallButton("X##DelMap")) {
                            deleteId = copy.MappingId;
                        }
                        if (hSrc || hTgt || ImGui::IsItemHovered()) {
                            m_HoverHighlightSourceBone = copy.SourceBoneName;
                            m_HoverHighlightTargetBone = copy.TargetBoneName;
                        }
                        if (rowChanged) {
                            UpdateMapping(copy);
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::PopID();
            }
            if (!deleteId.empty()) RemoveMapping(deleteId);
        }

        ImGui::Spacing();

        // T-Pose / A-Pose Reference Pose Alignment
        if (EditorWidgets::BeginComponentCardSvg("RTRefPoseCard", "Reference Pose Alignment (T / A-Pose)", EditorIconId::Settings, false)) {
            bool useExplicit = def.UseExplicitReferencePoses;
            if (ImGui::Checkbox("Use Explicit Reference Poses##RTUseRef", &useExplicit)) {
                m_Document.Modify("Toggle Explicit Reference Poses", [useExplicit](AnimationRetargetProfileDefinition& p) {
                    p.UseExplicitReferencePoses = useExplicit;
                    return true;
                });
                RefreshAfterUndoRedo();
            }
            int alignSide = m_AlignSourceActive ? 0 : 1;
            ImGui::RadioButton("Align Source##RTA", &alignSide, 0);
            ImGui::SameLine(0.0f, 8.0f);
            ImGui::RadioButton("Align Target##RTA", &alignSide, 1);
            m_AlignSourceActive = (alignSide == 0);

            SkeletalPreviewViewport& activeVp = m_AlignSourceActive ? m_SourceViewport : m_TargetViewport;
            SkeletalPreviewViewport& otherVp = m_AlignSourceActive ? m_TargetViewport : m_SourceViewport;
            bool gizmoOn = activeVp.IsFKGizmoEnabled();
            if (ImGui::Checkbox("Show Alignment Gizmo##RTGiz", &gizmoOn)) {
                activeVp.SetFKGizmoEnabled(gizmoOn);
                otherVp.SetFKGizmoEnabled(false);
            }
            if (ImGui::SmallButton("Reset Source Pose##RTRstS")) {
                m_SourceViewport.ResetAllBoneOverrides();
                ClearReferencePoseOverrides(true);
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (ImGui::SmallButton("Reset Target Pose##RTRstT")) {
                m_TargetViewport.ResetAllBoneOverrides();
                ClearReferencePoseOverrides(false);
            }
            EditorWidgets::EndComponentCard();
        }

        ImGui::Spacing();
        ImGui::BeginDisabled(!IsStep2Ready());
        if (EditorWidgets::AccentButton("Next: Preview & Bake  ->##RTNext3", EditorTheme::AccentPrimary, ImVec2(-1.0f, 30.0f))) {
            m_SourceViewport.SetFKGizmoEnabled(false);
            m_TargetViewport.SetFKGizmoEnabled(false);
            m_Step = RetargetWizardStep::PreviewAndBake;
        }
        ImGui::EndDisabled();

        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

} // namespace Kite
