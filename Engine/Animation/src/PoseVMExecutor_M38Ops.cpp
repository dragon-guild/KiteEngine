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

#include "CompiledControllerProgramInternal.hpp"
#include <algorithm>
#include <cmath>

namespace Kite {

    void AnimatorInstanceState::ExecuteRuntimeRetargetOp(const CompiledPoseOp& op, PoseEvalScratch& scratch) {
        if (!m_Program || op.DataIndex < 0 ||
            static_cast<size_t>(op.DataIndex) >= m_Program->RuntimeRetargetNodes.size()) {
            return;
        }
        const auto& rtNode = m_Program->RuntimeRetargetNodes[static_cast<size_t>(op.DataIndex)];
        if (!rtNode.Table) return;

        auto& dst = scratch.Registers[op.DstReg];
        const size_t rtIdx = static_cast<size_t>(op.DataIndex);
        if (rtIdx < m_RuntimeRetargetStates.size() && m_RuntimeRetargetStates[rtIdx].HasExternalSourcePose) {
            rtNode.Table->Evaluate(m_RuntimeRetargetStates[rtIdx].ExternalSourcePose,
                                   dst.Pose, scratch.RetargetScratch);
        } else if (rtNode.SourceClip) {
            const float clipT = (rtIdx < m_RuntimeRetargetStates.size())
                ? static_cast<float>(m_RuntimeRetargetStates[rtIdx].ClipTime)
                : 0.0f;
            ChannelKeyCursor* cursors = (rtIdx < m_RuntimeRetargetStates.size() &&
                                         !m_RuntimeRetargetStates[rtIdx].SourceCursors.empty())
                ? m_RuntimeRetargetStates[rtIdx].SourceCursors.data()
                : nullptr;
            rtNode.Table->EvaluateFromClip(*rtNode.SourceClip, clipT, rtNode.Loop,
                                           dst.Pose, scratch.RetargetScratch,
                                           rtNode.SourceBoneToChannel.empty() ? nullptr : &rtNode.SourceBoneToChannel,
                                           cursors);
        }
    }

    void AnimatorInstanceState::StepMotionMatchingAndRetarget(float fixedDt, PoseEvalScratch& scratch) {
        if (!m_Program) return;

        if (m_CurrentStateIndex >= 0 && static_cast<size_t>(m_CurrentStateIndex) < m_Program->States.size()) {
            const auto& curState = m_Program->States[static_cast<size_t>(m_CurrentStateIndex)];
            if (curState.NodeType == AnimationNodeType::MotionMatching) {
                const float curSpeed = std::max(0.0f, curState.SpeedMultiplier);
                m_MotionMatchActiveTime += static_cast<double>(fixedDt) * static_cast<double>(curSpeed);
                m_MotionMatchSearchAccum += fixedDt;
                m_MotionMatchCooldown = std::max(0.0f, m_MotionMatchCooldown - fixedDt);

                int32_t activeProgClip = -1;
                double activeDur = 0.0;
                if (m_MotionMatchActiveDbClip >= 0 &&
                    static_cast<size_t>(m_MotionMatchActiveDbClip) < curState.PoseDbClipToProgramClip.size()) {
                    activeProgClip = curState.PoseDbClipToProgramClip[static_cast<size_t>(m_MotionMatchActiveDbClip)];
                    if (activeProgClip >= 0 && static_cast<size_t>(activeProgClip) < m_Program->Clips.size() &&
                        m_Program->Clips[static_cast<size_t>(activeProgClip)].Clip) {
                        activeDur = static_cast<double>(std::max(0.0f, m_Program->Clips[static_cast<size_t>(activeProgClip)].Clip->GetDuration()));
                    }
                }

                bool forceEndOfNonLoopSearch = false;
                if (m_MotionMatchActiveDbClip >= 0 && activeDur > 1e-4) {
                    if (curState.Loop && m_MotionMatchActiveClipLoop) {
                        m_MotionMatchActiveTime = std::fmod(m_MotionMatchActiveTime, activeDur);
                        if (m_MotionMatchActiveTime < 0.0) {
                            m_MotionMatchActiveTime += activeDur;
                        }
                    } else {
                        if (m_MotionMatchActiveTime >= activeDur - 0.15) {
                            forceEndOfNonLoopSearch = true;
                        }
                        m_MotionMatchActiveTime = std::min(m_MotionMatchActiveTime, activeDur);
                    }
                }

                const bool shouldSearch =
                    (m_MotionMatchActiveDbClip < 0) ||
                    forceEndOfNonLoopSearch ||
                    (m_MotionMatchCooldown <= 1e-5f && m_MotionMatchSearchAccum >= curState.MotionMatchSearchInterval);

                if (shouldSearch) {
                    m_MotionMatchSearchAccum = 0.0f;
                    ++m_MotionMatchSearchCount;
                    PoseSearchResult matchRes{};
                    if (curState.PoseDatabase && !curState.PoseDatabase->IsEmpty()) {
                        const uint32_t curDbClip = (m_MotionMatchActiveDbClip >= 0)
                            ? static_cast<uint32_t>(m_MotionMatchActiveDbClip)
                            : UINT32_MAX;
                        matchRes = curState.PoseDatabase->Query(m_MotionMatchQuery, curDbClip,
                                                                static_cast<float>(m_MotionMatchActiveTime));
                    }
                    m_LastMotionMatchResult = matchRes;
                    if (matchRes.Valid && matchRes.ClipIndex < curState.PoseDbClipToProgramClip.size()) {
                        const int32_t targetProgClip = curState.PoseDbClipToProgramClip[matchRes.ClipIndex];
                        const bool targetEntryLoop = (curState.PoseDatabase &&
                                                      matchRes.EntryIndex < curState.PoseDatabase->GetEntries().size())
                            ? ((curState.PoseDatabase->GetEntries()[matchRes.EntryIndex].Flags & 1u) != 0u)
                            : true;
                        const bool targetLoop = curState.Loop && targetEntryLoop;
                        const bool clipChanged = (static_cast<int32_t>(matchRes.ClipIndex) != m_MotionMatchActiveDbClip);
                        double timeDelta = std::abs(static_cast<double>(matchRes.SampleTime) - m_MotionMatchActiveTime);
                        if (!clipChanged && curState.Loop && targetEntryLoop && activeDur > 1e-4) {
                            timeDelta = std::min(timeDelta, activeDur - timeDelta);
                        }
                        const bool largeTimeJump = (timeDelta > 0.25);

                        if (targetProgClip >= 0 && (clipChanged || largeTimeJump)) {
                            const bool hadActiveClip = (m_MotionMatchActiveDbClip >= 0 && activeProgClip >= 0);
                            if (hadActiveClip && m_Program->Rig) {
                                const size_t boneCount = m_Program->Rig->GetBoneCount();
                                const size_t curveCount = m_Program->CurveNames.size();
                                scratch.EnsureCapacity(std::max<uint32_t>(4u, m_Program->RequiredPoseRegisters),
                                                       static_cast<uint32_t>(boneCount),
                                                       static_cast<uint32_t>(curveCount),
                                                       std::max<size_t>(1u, m_Program->Ops.size()));

                                constexpr float kEps = 1e-3f;
                                const bool oldLoop = curState.Loop && m_MotionMatchActiveClipLoop;
                                const double curT = m_MotionMatchActiveTime;
                                const double prevT = oldLoop ? (curT - kEps) : std::max(0.0, curT - kEps);

                                auto& regSrc0 = scratch.Registers[0];
                                auto& regSrcPrev = scratch.Registers[1];
                                float* curves0 = curveCount ? regSrc0.Curves.data() : nullptr;
                                float* curvesPrev = curveCount ? regSrcPrev.Curves.data() : nullptr;

                                SampleClipAndCurves(activeProgClip, static_cast<float>(curT), oldLoop,
                                                    nullptr, nullptr, &regSrc0.Pose, curves0);
                                SampleClipAndCurves(activeProgClip, static_cast<float>(prevT), oldLoop,
                                                    nullptr, nullptr, &regSrcPrev.Pose, curvesPrev);
                                StripClipRootMotionFromPose(activeProgClip, regSrc0.Pose);
                                StripClipRootMotionFromPose(activeProgClip, regSrcPrev.Pose);

                                // Fold currently active inertializer into outgoing sample + derivative so consecutive jumps stay C1 smooth.
                                if (m_Inertializer.Active && m_Inertializer.Elapsed < m_Inertializer.Duration) {
                                    const float t0 = m_Inertializer.Elapsed;
                                    const float tPrev = t0 - kEps;
                                    float h0 = 0.0f, h1 = 0.0f;
                                    Detail::EvaluateQuinticKernel(t0, m_Inertializer.Duration, h0, h1);
                                    float ph0 = 1.0f, ph1 = tPrev;
                                    if (tPrev >= 0.0f) {
                                        Detail::EvaluateQuinticKernel(tPrev, m_Inertializer.Duration, ph0, ph1);
                                    }
                                    for (size_t b = 0; b < boneCount; ++b) {
                                        regSrc0.Pose.Transforms[b].Translation += m_Inertializer.TransX0[b] * h0 + m_Inertializer.TransV0[b] * h1;
                                        regSrc0.Pose.Transforms[b].Rotation = glm::normalize(Detail::QuatExpOffset(m_Inertializer.RotX0[b] * h0 + m_Inertializer.RotV0[b] * h1) * glm::normalize(regSrc0.Pose.Transforms[b].Rotation));
                                        regSrc0.Pose.Transforms[b].Scale = glm::max(regSrc0.Pose.Transforms[b].Scale + m_Inertializer.ScaleX0[b] * h0 + m_Inertializer.ScaleV0[b] * h1, glm::vec3(1e-4f));
                                        regSrcPrev.Pose.Transforms[b].Translation += m_Inertializer.TransX0[b] * ph0 + m_Inertializer.TransV0[b] * ph1;
                                        regSrcPrev.Pose.Transforms[b].Rotation = glm::normalize(Detail::QuatExpOffset(m_Inertializer.RotX0[b] * ph0 + m_Inertializer.RotV0[b] * ph1) * glm::normalize(regSrcPrev.Pose.Transforms[b].Rotation));
                                        regSrcPrev.Pose.Transforms[b].Scale = glm::max(regSrcPrev.Pose.Transforms[b].Scale + m_Inertializer.ScaleX0[b] * ph0 + m_Inertializer.ScaleV0[b] * ph1, glm::vec3(1e-4f));
                                    }
                                    for (size_t c = 0; c < curveCount; ++c) {
                                        regSrc0.Curves[c] += m_Inertializer.CurveX0[c] * h0 + m_Inertializer.CurveV0[c] * h1;
                                        regSrcPrev.Curves[c] += m_Inertializer.CurveX0[c] * ph0 + m_Inertializer.CurveV0[c] * ph1;
                                    }
                                }

                                CaptureInertializationForClipJump(
                                    regSrc0.Pose, curves0,
                                    regSrcPrev.Pose, curvesPrev,
                                    kEps,
                                    targetProgClip,
                                    matchRes.SampleTime,
                                    targetLoop,
                                    curState.MotionMatchInertializeSeconds,
                                    scratch);
                                ++m_MotionMatchJumpCount;
                                m_MotionMatchCooldown = 0.12f;
                            }
                            m_MotionMatchActiveDbClip = static_cast<int32_t>(matchRes.ClipIndex);
                            m_MotionMatchActiveTime = static_cast<double>(matchRes.SampleTime);
                            m_MotionMatchActiveClipLoop = targetEntryLoop;
                            for (auto& ch : m_BaseSourceCursors.ChannelCursors) {
                                std::fill(ch.begin(), ch.end(), ChannelKeyCursor{});
                            }
                            for (auto& cu : m_BaseSourceCursors.CurveCursors) {
                                std::fill(cu.begin(), cu.end(), CurveKeyCursor{});
                            }
                        }
                    } else if (!matchRes.Valid) {
                        m_MotionMatchActiveDbClip = -1;
                        m_MotionMatchActiveClipLoop = true;
                    }
                }
            }
        }

        for (size_t rtIdx = 0; rtIdx < m_RuntimeRetargetStates.size() && rtIdx < m_Program->RuntimeRetargetNodes.size(); ++rtIdx) {
            const auto& rtNode = m_Program->RuntimeRetargetNodes[rtIdx];
            if (rtNode.SourceClip && !m_RuntimeRetargetStates[rtIdx].HasExternalSourcePose) {
                m_RuntimeRetargetStates[rtIdx].ClipTime += static_cast<double>(fixedDt) * static_cast<double>(rtNode.SpeedMultiplier);
            }
        }
    }

    void AnimatorInstanceState::SetRuntimeRetargetSourcePose(uint32_t nodeIndex, const AnimationPose& sourcePose) {
        if (nodeIndex >= m_RuntimeRetargetStates.size()) return;
        auto& rtState = m_RuntimeRetargetStates[nodeIndex];
        rtState.ExternalSourcePose = sourcePose;
        rtState.HasExternalSourcePose = true;
    }

    void AnimatorInstanceState::ClearRuntimeRetargetSourcePose(uint32_t nodeIndex) {
        if (nodeIndex >= m_RuntimeRetargetStates.size()) return;
        m_RuntimeRetargetStates[nodeIndex].HasExternalSourcePose = false;
    }

    void AnimatorInstanceState::SetMotionMatchQuery(const PoseSearchQuery& query) {
        m_MotionMatchQuery = query;
        m_HasMotionMatchQuery = true;
    }

    void AnimatorInstanceState::SetActorWorldTransform(const glm::vec3& worldPos, const glm::vec2& worldFwdXZ) noexcept {
        m_ActorWorldPos = worldPos;
        const float lenSq = glm::dot(worldFwdXZ, worldFwdXZ);
        if (std::isfinite(lenSq) && lenSq > 1e-8f) {
            m_ActorWorldFwdXZ = worldFwdXZ / std::sqrt(lenSq);
        }
        m_HasActorWorldTransform = true;
    }

    bool AnimatorInstanceState::BuildMotionMatchQueryFromHistory(const PoseSearchSchemaDefinition& schema,
                                                                 PoseSearchQuery& ioQuery) const noexcept {
        return m_PoseHistory.PopulateQueryFromHistory(schema, ioQuery);
    }

} // namespace Kite
