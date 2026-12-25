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
#include <Kite/SkeletalMorphTargets.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

    void AnimationStudioPanel::SetPreviewMorphWeight(const std::string& targetName, float weight) {
        if (targetName.empty() || !std::isfinite(weight)) return;
        m_PreviewMorphWeights[targetName] = weight;
        ApplyPreviewMorphWeightsToActor();
    }

    void AnimationStudioPanel::ClearPreviewMorphWeights() {
        m_PreviewMorphWeights.clear();
        ApplyPreviewMorphWeightsToActor();
    }

    void AnimationStudioPanel::ApplyPreviewMorphWeightsToActor() {
        if (!m_PreviewScene || !m_PreviewActor || !m_PreviewActor.HasComponent<SkeletalMeshComponent>()) return;
        auto& skm = m_PreviewActor.GetComponent<SkeletalMeshComponent>();
        skm.MorphWeightOverrides.clear();
        for (const auto& [name, w] : m_PreviewMorphWeights) {
            if (std::isfinite(w) && std::abs(w) > 1e-5f) {
                skm.MorphWeightOverrides[name] = w;
            }
        }
    }

    void AnimationStudioPanel::RenderRigMorphPreviewSection() {
        const bool hasMesh = (m_PreviewScene && m_PreviewActor && m_PreviewActor.HasComponent<SkeletalMeshComponent>());
        const SkeletalMorphTargetData* morphData = (hasMesh && m_PreviewActor.GetComponent<SkeletalMeshComponent>().Mesh)
            ? m_PreviewActor.GetComponent<SkeletalMeshComponent>().Mesh->GetMorphData() : nullptr;
        const bool hasMorphs = (morphData && !morphData->Targets.empty());
        if (!EditorWidgets::BeginComponentCardSvg("RigMorphsCard", "Morph Targets", EditorIconId::Sparkles, hasMorphs)) {
            return;
        }
        if (!hasMesh) {
            ImGui::TextDisabled("No preview SkeletalMesh loaded.");
            EditorWidgets::EndComponentCard();
            return;
        }
        if (!hasMorphs) {
            ImGui::TextDisabled("No morph targets authored on this mesh.");
            EditorWidgets::EndComponentCard();
            return;
        }

        size_t activeCount = 0;
        for (const auto& [name, w] : m_PreviewMorphWeights) {
            (void)name;
            if (std::isfinite(w) && std::abs(w) > 1e-5f) ++activeCount;
        }
        const ImVec4 badgeCol = (activeCount > kMaxActiveMorphTargetsPerDraw) ? EditorTheme::WarningAmber : EditorTheme::PlayGreen;
        char cntBuf[48];
        std::snprintf(cntBuf, sizeof(cntBuf), "%zu / %u active", activeCount, kMaxActiveMorphTargetsPerDraw);
        DrawStudioMetricPill("Morphs", cntBuf, &badgeCol);
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::SmallButton("Reset All##RigMorphReset")) {
            ClearPreviewMorphWeights();
        }
        ImGui::Spacing();

        for (size_t i = 0; i < morphData->Targets.size(); ++i) {
            const auto& meta = morphData->Targets[i];
            float weight = meta.DefaultWeight;
            if (const auto it = m_PreviewMorphWeights.find(meta.Name); it != m_PreviewMorphWeights.end()) {
                weight = it->second;
            }
            ImGui::PushID(static_cast<int>(i));
            ImGui::TextColored(EditorTheme::TextSecondary, "%s", meta.Name.c_str());
            if (EditorWidgets::CleanSliderFloat("##MorphW", &weight, -1.0f, 2.0f, "%.2f")) {
                SetPreviewMorphWeight(meta.Name, weight);
            }
            ImGui::PopID();
        }
        EditorWidgets::EndComponentCard();
    }

    void AnimationStudioPanel::AppendPreviewIKAndSpringGizmos(std::vector<RenderDebugLine>& outLines) const {
        if (!m_ShowIKAndSpringGizmos || !m_PreviewScene || !m_PreviewActor || !m_Skeleton) return;

        const std::vector<glm::mat4> globals = GetCurrentPreviewGlobalMatrices();
        const glm::mat4 worldMat = m_PreviewScene->GetWorldTransform(m_PreviewActor);
        const auto& bones = m_Skeleton->GetBones();
        const float r = std::clamp(m_PreviewFocusRadius * 0.045f, 0.025f, 0.09f);

        auto jointWorldPos = [&](const std::string& boneName, glm::vec3& outPos) -> bool {
            const int idx = m_Skeleton->FindBoneIndex(boneName);
            if (idx < 0 || static_cast<size_t>(idx) >= globals.size()) return false;
            outPos = glm::vec3(worldMat * globals[static_cast<size_t>(idx)][3]);
            return true;
        };

        if (m_PreviewActor.HasComponent<LookAtIKComponent>()) {
            const auto& look = m_PreviewActor.GetComponent<LookAtIKComponent>();
            if (look.Enabled && look.TargetActive && !look.Config.Bones.empty()) {
                const glm::vec3 targetPos(look.TargetWorldPositionD);
                const glm::vec4 cyan(0.2f, 0.95f, 0.95f, 1.0f);
                AppendWireCross(outLines, targetPos, r * 1.4f, cyan);
                glm::vec3 headPos(0.0f);
                if (jointWorldPos(look.Config.Bones.back().BoneName, headPos)) {
                    outLines.push_back({ nullptr, headPos, targetPos, cyan });
                }
            }
        }

        if (m_PreviewActor.HasComponent<HandIKComponent>()) {
            const auto& hand = m_PreviewActor.GetComponent<HandIKComponent>();
            const glm::vec4 magenta(0.95f, 0.35f, 0.90f, 1.0f);
            for (size_t i = 0; i < hand.Chains.size(); ++i) {
                glm::vec3 hPos(0.0f);
                if (jointWorldPos(hand.Chains[i].HandBoneName, hPos)) {
                    AppendWireCross(outLines, hPos, r, magenta);
                    if (i < hand.TargetActives.size() && hand.TargetActives[i] && i < hand.TargetWorldPositionsD.size()) {
                        const glm::vec3 tgt(hand.TargetWorldPositionsD[i]);
                        AppendWireCross(outLines, tgt, r * 1.25f, magenta);
                        outLines.push_back({ nullptr, hPos, tgt, magenta });
                    }
                }
            }
        }

        if (m_PreviewActor.HasComponent<ChainIKComponent>()) {
            const auto& chain = m_PreviewActor.GetComponent<ChainIKComponent>();
            const glm::vec4 lime(0.55f, 0.95f, 0.30f, 1.0f);
            for (size_t i = 0; i < chain.Chains.size(); ++i) {
                glm::vec3 tipPos(0.0f);
                if (jointWorldPos(chain.Chains[i].TipBoneName, tipPos) &&
                    i < chain.TargetActives.size() && chain.TargetActives[i] && i < chain.TargetWorldPositionsD.size()) {
                    const glm::vec3 tgt(chain.TargetWorldPositionsD[i]);
                    AppendWireCross(outLines, tgt, r * 1.25f, lime);
                    outLines.push_back({ nullptr, tipPos, tgt, lime });
                }
            }
        }

        if (m_PreviewActor.HasComponent<SpringBoneComponent>()) {
            const auto& spring = m_PreviewActor.GetComponent<SpringBoneComponent>();
            const glm::vec4 amber(1.0f, 0.72f, 0.18f, 1.0f);
            const glm::vec4 colRed(1.0f, 0.35f, 0.25f, 0.9f);
            for (const auto& j : spring.Config.Joints) {
                glm::vec3 jPos(0.0f);
                if (jointWorldPos(j.BoneName, jPos)) {
                    AppendWireCross(outLines, jPos, std::max(r * 0.6f, j.ColliderRadius), amber);
                    if (!j.ChildTipBoneName.empty()) {
                        glm::vec3 tipPos(0.0f);
                        if (jointWorldPos(j.ChildTipBoneName, tipPos)) {
                            outLines.push_back({ nullptr, jPos, tipPos, amber });
                        }
                    } else {
                        const int idx = m_Skeleton->FindBoneIndex(j.BoneName);
                        if (idx >= 0 && static_cast<size_t>(idx) < bones.size() && !bones[static_cast<size_t>(idx)].Children.empty()) {
                            const int chIdx = bones[static_cast<size_t>(idx)].Children.front();
                            if (chIdx >= 0 && static_cast<size_t>(chIdx) < globals.size()) {
                                const glm::vec3 chPos = glm::vec3(worldMat * globals[static_cast<size_t>(chIdx)][3]);
                                outLines.push_back({ nullptr, jPos, chPos, amber });
                            }
                        }
                    }
                }
            }
            for (const auto& col : spring.Config.Colliders) {
                const int idx = m_Skeleton->FindBoneIndex(col.BoneName);
                if (idx >= 0 && static_cast<size_t>(idx) < globals.size()) {
                    const glm::mat4 m = worldMat * globals[static_cast<size_t>(idx)];
                    const glm::vec3 pA = glm::vec3(m * glm::vec4(col.OffsetA, 1.0f));
                    const glm::vec3 pB = glm::vec3(m * glm::vec4(col.OffsetB, 1.0f));
                    AppendWireCross(outLines, pA, std::max(0.02f, col.Radius), colRed);
                    AppendWireCross(outLines, pB, std::max(0.02f, col.Radius), colRed);
                    outLines.push_back({ nullptr, pA, pB, colRed });
                }
            }
        }
    }

    void AnimationStudioPanel::SetPreviewMotionMatchDirection(float yawDegrees, float speed) {
        m_PoseSearchDebugYawDeg = yawDegrees;
        m_PoseSearchDebugSpeed = std::max(0.0f, speed);
        if (!m_PreviewControllerAnimator || !m_PreviewControllerAnimator->GetStateMachine()) return;
        const float rad = glm::radians(m_PoseSearchDebugYawDeg);
        const glm::vec2 fwd(std::sin(rad), std::cos(rad));
        PoseSearchQuery q{};
        for (size_t h = 0; h < 3; ++h) {
            q.TrajectoryPosXZ[h] = fwd * (m_PoseSearchDebugSpeed * kPoseTrajectoryHorizons[h]);
            q.TrajectoryFacingXZ[h] = fwd;
        }
        q.PelvisVel = glm::vec3(fwd.x, 0.0f, fwd.y) * m_PoseSearchDebugSpeed;
        q.UsePoseFeatures = false;
        m_PreviewControllerAnimator->GetStateMachine()->GetMutableInstanceState().SetMotionMatchQuery(q);
    }

    void AnimationStudioPanel::RenderPoseSearchDebuggerSection() {
        if (!m_LastValidProgram) return;
        bool hasMM = false;
        const CompiledState* mmState = nullptr;
        for (const auto& s : m_LastValidProgram->States) {
            if (s.NodeType == AnimationNodeType::MotionMatching) {
                hasMM = true;
                mmState = &s;
                break;
            }
        }
        if (!hasMM) return;
        if (!EditorWidgets::BeginComponentCardSvg("PoseSearchDbgCard", "Pose Search Debugger", EditorIconId::Search, true)) {
            return;
        }
        if (mmState && mmState->PoseDatabase) {
            ImGui::TextColored(EditorTheme::TextSecondary, "%s  ·  %zu poses  ·  %zu clips",
                               mmState->PoseDatabase->GetName().c_str(),
                               mmState->PoseDatabase->GetEntryCount(),
                               mmState->PoseDatabase->GetClipCount());
        } else {
            ImGui::TextColored(EditorTheme::WarningAmber, "PoseSearchDatabase not resolved (fallback active)");
        }
        if (m_PreviewControllerAnimator && m_PreviewControllerAnimator->GetStateMachine()) {
            auto& instMut = m_PreviewControllerAnimator->GetStateMachine()->GetMutableInstanceState();
            const auto& inst = instMut;
            const PoseSearchResult& res = inst.GetLastMotionMatchResult();
            const PoseSearchCostBreakdown& bd = inst.GetLastMotionMatchCostBreakdown();
            const auto& stack = inst.GetMotionMatchBlendStack();

            ImGui::TextColored(EditorTheme::TextSecondary, "Clip %d @ %.2fs  ·  Cost %.3f  ·  Jumps %u  ·  Overflow %u",
                               inst.GetMotionMatchActiveClipIndex(), inst.GetMotionMatchActiveTime(),
                               res.Valid ? res.Cost : 0.0f, inst.GetMotionMatchJumpCount(), stack.GetOverflowCount());

            if (bd.BlockedByWindow) {
                ImGui::SameLine(0.0f, 6.0f);
                ImGui::TextColored(EditorTheme::ErrorRed, "[BLOCKED]");
            }
            if (bd.DatabaseChanged) {
                ImGui::SameLine(0.0f, 6.0f);
                ImGui::TextColored(EditorTheme::AccentPrimaryHover, "[DB SWITCH]");
            }

            // Interrupt mode selector.
            static const char* kInterruptNames[] = {
                "Force Interrupt",
                "On Database Change",
                "On Cost Threshold",
                "Never In Block Window"
            };
            int curMode = static_cast<int>(inst.GetMotionMatchInterruptMode());
            if (ImGui::Combo("Interrupt Mode##MMInterrupt", &curMode, kInterruptNames, 4)) {
                instMut.SetMotionMatchInterruptMode(static_cast<MotionMatchInterruptMode>(curMode));
            }

            // Live BlendStack layer bars.
            ImGui::Spacing();
            ImGui::TextColored(EditorTheme::TextPrimary, "BlendStack (%u / %u layers)",
                               stack.GetActiveLayerCount(), stack.GetMaxActiveLayers());
            for (uint32_t i = 0u; i < stack.GetActiveLayerCount(); ++i) {
                const auto& layer = stack.GetLayer(i);
                char lbl[64];
                std::snprintf(lbl, sizeof(lbl), "L%u Clip %d%s @ %.2fs",
                              i, layer.DbClipIndex, layer.Mirrored ? " [M]" : "",
                              static_cast<float>(layer.Time));
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram,
                                      (i + 1u == stack.GetActiveLayerCount()) ? EditorTheme::PlayGreen : EditorTheme::AccentPrimary);
                ImGui::ProgressBar(std::clamp(layer.Weight, 0.0f, 1.0f), ImVec2(-1.0f, 0.0f), lbl);
                ImGui::PopStyleColor();
            }

            // Cost breakdown rows.
            if (bd.Valid) {
                ImGui::Spacing();
                ImGui::TextColored(EditorTheme::TextPrimary, "Cost Breakdown (Total: %.3f)", bd.TotalCost);
                if (EditorWidgets::BeginPropertyGrid("##MMCostGrid", 0.50f)) {
                    EditorWidgets::PropertyRow("Past Trajectory");
                    ImGui::TextColored(EditorTheme::TextSecondary, "%.3f", bd.PastTrajectoryCost);
                    EditorWidgets::PropertyRow("Future Trajectory");
                    ImGui::TextColored(EditorTheme::TextSecondary, "%.3f", bd.FutureTrajectoryCost);
                    EditorWidgets::PropertyRow("Pose");
                    ImGui::TextColored(EditorTheme::TextSecondary, "%.3f", bd.PoseCost);
                    EditorWidgets::PropertyRow("Velocity");
                    ImGui::TextColored(EditorTheme::TextSecondary, "%.3f", bd.VelocityCost);
                    EditorWidgets::PropertyRow("Continuing Bias");
                    ImGui::TextColored(EditorTheme::TextSecondary, "%.3f", bd.ContinuingBias);
                    EditorWidgets::PropertyRow("Window Bias");
                    ImGui::TextColored(EditorTheme::TextSecondary, "%.3f", bd.WindowBias);
                    EditorWidgets::EndPropertyGrid();
                }
            }
        }
        bool changed = false;
        if (EditorWidgets::BeginPropertyGrid("##PoseSearchGrid", 0.38f)) {
            EditorWidgets::PropertyRow("Traj Yaw");
            changed |= EditorWidgets::CleanSliderFloat("##PSDYaw", &m_PoseSearchDebugYawDeg, -180.0f, 180.0f, "%.0f deg");
            EditorWidgets::PropertyRow("Traj Speed");
            changed |= EditorWidgets::CleanSliderFloat("##PSDSpd", &m_PoseSearchDebugSpeed, 0.0f, 6.0f, "%.2f m/s");
            EditorWidgets::EndPropertyGrid();
        }
        if (changed) {
            SetPreviewMotionMatchDirection(m_PoseSearchDebugYawDeg, m_PoseSearchDebugSpeed);
        }
        ImGui::Spacing();
        ImGui::Checkbox("Show 3D Trajectory Diff Gizmos##MMGizmoToggle", &m_ShowMotionMatchingGizmos);
        if (m_ActiveMMAssetKind != AssetKind::Unknown) {
            RenderActiveMotionMatchAssetEditor();
        }
        if (m_PreviewControllerAnimator && m_PreviewControllerAnimator->GetStateMachine()) {
            auto& instMut = m_PreviewControllerAnimator->GetStateMachine()->GetMutableInstanceState();
            m_RewindDebugger.RenderEmbedded(&instMut);
        }
        EditorWidgets::EndComponentCard();
    }

    void AnimationStudioPanel::AppendPreviewMotionMatchingGizmos(std::vector<RenderDebugLine>& outLines) const {
        if (!m_ShowMotionMatchingGizmos || !m_PreviewControllerAnimator || !m_PreviewControllerAnimator->GetStateMachine()) {
            return;
        }
        const auto& inst = m_PreviewControllerAnimator->GetStateMachine()->GetInstanceState();
        const glm::mat4 worldMat = (m_PreviewScene && m_PreviewActor)
            ? m_PreviewScene->GetWorldTransform(m_PreviewActor)
            : glm::mat4(1.0f);
        const glm::vec3 actorPos(worldMat[3]);
        const glm::vec3 fwd3(worldMat * glm::vec4(0.0f, 0.0f, 1.0f, 0.0f));
        glm::vec2 fwdXZ(fwd3.x, fwd3.z);
        const float fLen = glm::length(fwdXZ);
        fwdXZ = (fLen > 1e-4f) ? (fwdXZ / fLen) : glm::vec2(0.0f, 1.0f);
        const glm::vec2 rightXZ(fwdXZ.y, -fwdXZ.x);
        const auto ltw = [&](const glm::vec2& xz, float yLift) {
            const glm::vec2 w = rightXZ * xz.x + fwdXZ * xz.y;
            return glm::vec3(actorPos.x + w.x, actorPos.y + yLift, actorPos.z + w.y);
        };
        const auto addLine = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec4& col) {
            outLines.push_back({ nullptr, a, b, col });
        };

        const auto& q = inst.GetMotionMatchQuery();
        const glm::vec4 qPastCol(0.15f, 0.85f, 1.00f, 0.95f);
        const glm::vec4 qFutCol(0.20f, 0.95f, 0.35f, 0.95f);
        if (q.HasPastTrajectory && q.PastTrajectoryCount > 0u) {
            glm::vec3 prev = ltw(glm::vec2(0.0f), 0.04f);
            for (uint32_t i = q.PastTrajectoryCount; i-- > 0u;) {
                const glm::vec3 pt = ltw(q.PastTrajectoryPosXZ[i], 0.04f);
                addLine(prev, pt, qPastCol);
                prev = pt;
            }
        }
        if (q.FutureTrajectoryCount > 0u) {
            glm::vec3 prev = ltw(glm::vec2(0.0f), 0.04f);
            for (uint32_t i = 0u; i < q.FutureTrajectoryCount; ++i) {
                const glm::vec3 pt = ltw(q.FutureTrajectoryPosXZ[i], 0.04f);
                addLine(prev, pt, qFutCol);
                const glm::vec2 fd = q.FutureTrajectoryFacingXZ[i];
                if (glm::dot(fd, fd) > 1e-4f) {
                    addLine(pt, ltw(q.FutureTrajectoryPosXZ[i] + glm::normalize(fd) * 0.22f, 0.04f), qFutCol);
                }
                prev = pt;
            }
        }

        if (const auto* rec = inst.GetMotionMatchDebugRecorder(); rec && rec->GetFrameCount() > 0u) {
            if (const auto* frame = rec->GetScrubbedOrLatestFrame()) {
                auto drawCand = [&](const PoseSearchTopKCandidate& cand, const glm::vec4& col, float yLift) {
                    if (!cand.Valid) return;
                    glm::vec3 prev = ltw(glm::vec2(0.0f), yLift);
                    for (uint8_t i = cand.PastCount; i-- > 0u;) {
                        const glm::vec3 pt = ltw(cand.PastPosXZ[i], yLift);
                        addLine(prev, pt, col);
                        prev = pt;
                    }
                    prev = ltw(glm::vec2(0.0f), yLift);
                    for (uint8_t i = 0u; i < cand.FutureCount; ++i) {
                        const glm::vec3 pt = ltw(cand.FuturePosXZ[i], yLift);
                        addLine(prev, pt, col);
                        const glm::vec2 fd = cand.FutureFacingXZ[i];
                        if (glm::dot(fd, fd) > 1e-4f) {
                            addLine(pt, ltw(cand.FuturePosXZ[i] + glm::normalize(fd) * 0.22f, yLift), col);
                        }
                        prev = pt;
                    }
                };
                if (frame->CandidateCount > 0u) {
                    drawCand(frame->Candidates[0], glm::vec4(1.00f, 0.80f, 0.15f, 0.95f), 0.08f);
                }
                if (rec->SelectedCandidateIndex > 0 &&
                    rec->SelectedCandidateIndex < static_cast<int32_t>(frame->CandidateCount)) {
                    drawCand(frame->Candidates[static_cast<size_t>(rec->SelectedCandidateIndex)],
                             glm::vec4(0.95f, 0.25f, 0.90f, 0.95f), 0.12f);
                }
                const auto drawFoot = [&](const glm::vec3& lp, const glm::vec3& lv, const glm::vec4& col) {
                    const glm::vec3 wp = glm::vec3(worldMat * glm::vec4(lp, 1.0f));
                    const glm::vec3 wv = glm::vec3(worldMat * glm::vec4(lv, 0.0f));
                    constexpr float kR = 0.045f;
                    addLine(wp - glm::vec3(kR, 0.0f, 0.0f), wp + glm::vec3(kR, 0.0f, 0.0f), col);
                    addLine(wp - glm::vec3(0.0f, 0.0f, kR), wp + glm::vec3(0.0f, 0.0f, kR), col);
                    addLine(wp, wp + wv * 0.12f, col);
                };
                drawFoot(frame->LeftFootPos, frame->LeftFootVel, glm::vec4(0.25f, 0.78f, 1.00f, 0.95f));
                drawFoot(frame->RightFootPos, frame->RightFootVel, glm::vec4(1.00f, 0.52f, 0.20f, 0.95f));
            }
        }
    }

} // namespace Kite
