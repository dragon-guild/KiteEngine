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
#include <Kite/DistanceMatching.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>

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

    namespace {
        float QueryProgramClipDuration(const void* userData, int32_t programClipIndex) {
            const auto* prog = static_cast<const CompiledControllerProgram*>(userData);
            if (!prog || programClipIndex < 0 || static_cast<size_t>(programClipIndex) >= prog->Clips.size()) {
                return 0.0f;
            }
            const auto& clip = prog->Clips[static_cast<size_t>(programClipIndex)].Clip;
            return clip ? std::max(0.0f, clip->GetDuration()) : 0.0f;
        }

        float ComputeClipHorizontalSpeed(const CompiledClipEntry& entry,
                                         float timeSec,
                                         bool loop) noexcept {
            if (!entry.Clip) return 0.0f;
            const float dur = std::max(0.0f, entry.Clip->GetDuration());
            if (dur <= 1e-4f) return 0.0f;
            if (entry.LocomotionBoneIndex < 0 ||
                static_cast<size_t>(entry.LocomotionBoneIndex) >= entry.BoneToChannel.size()) {
                return 0.0f;
            }
            const int chIdx = entry.BoneToChannel[static_cast<size_t>(entry.LocomotionBoneIndex)];
            if (chIdx < 0 || static_cast<size_t>(chIdx) >= entry.Clip->GetChannels().size()) {
                return 0.0f;
            }
            const auto& ch = entry.Clip->GetChannels()[static_cast<size_t>(chIdx)];
            if (ch.Positions.size() < 2u) return 0.0f;

            constexpr float kHalfWindow = 0.05f;
            float t0 = timeSec - kHalfWindow;
            float t1 = timeSec + kHalfWindow;
            if (loop) {
                t0 = std::fmod(t0, dur);
                if (t0 < 0.0f) t0 += dur;
                t1 = std::fmod(t1, dur);
                if (t1 < 0.0f) t1 += dur;
            } else {
                t0 = std::clamp(t0, 0.0f, dur);
                t1 = std::clamp(t1, 0.0f, dur);
            }
            if (loop && t1 < t0) {
                // Handle wrap seamlessly using forward/backward half-step avoiding jump across end->0.
                t0 = std::clamp(timeSec, 0.0f, std::max(0.0f, dur - kHalfWindow));
                t1 = std::min(dur, t0 + kHalfWindow);
            }
            const float span = t1 - t0;
            if (span <= 1e-4f) return 0.0f;
            const glm::vec3 p0 = ch.InterpolatePosition(t0);
            const glm::vec3 p1 = ch.InterpolatePosition(t1);
            // Apply full parent bind transform (including unit scale such as 0.01 cm->m)
            // to match AccumulateRootMotion().
            const glm::vec3 d = glm::vec3(entry.LocomotionParentBindGlobal * glm::vec4(p1 - p0, 0.0f));
            return std::hypot(d.x, d.z) / span;
        }
    }

    void AnimatorInstanceState::ConfigureMotionMatchPlayRateWarping(bool enabled,
                                                                    float minRate,
                                                                    float maxRate,
                                                                    float smoothingHz) noexcept {
        m_MMPlayRateWarpEnabled = enabled;
        const float lo = (std::isfinite(minRate) && minRate > 0.1f) ? minRate : 0.80f;
        const float hi = (std::isfinite(maxRate) && maxRate >= lo) ? maxRate : std::max(lo, 1.25f);
        m_MMPlayRateMin = lo;
        m_MMPlayRateMax = hi;
        m_MMPlayRateSmoothingHz = (std::isfinite(smoothingHz) && smoothingHz > 0.0f) ? smoothingHz : 12.0f;
        if (!enabled) {
            m_MMCurrentPlayRate = 1.0f;
        }
    }

    void AnimatorInstanceState::SetMotionMatchGroundSpeed(float groundSpeedMetersPerSec) noexcept {
        if (std::isfinite(groundSpeedMetersPerSec) && groundSpeedMetersPerSec >= 0.0f) {
            m_MMGroundSpeed = groundSpeedMetersPerSec;
            m_MMHasGroundSpeed = true;
        }
    }

    float AnimatorInstanceState::GetMotionMatchActivePlayRate() const noexcept {
        return m_MMCurrentPlayRate;
    }

    void AnimatorInstanceState::SetMotionMatchBlendProfile(const std::vector<std::pair<std::string, float>>& boneTimeScales) {
        if (!m_Program || !m_Program->Rig || boneTimeScales.empty()) {
            ClearMotionMatchBlendProfile();
            return;
        }
        const size_t boneCount = m_Program->Rig->GetBoneCount();
        m_MMBlendProfileBoneScales.assign(boneCount, 1.0f);
        float maxScale = 1.0f;
        bool anyMatched = false;
        for (const auto& [name, rawScale] : boneTimeScales) {
            const int idx = m_Program->Rig->FindBoneIndex(name);
            if (idx >= 0 && static_cast<size_t>(idx) < boneCount && std::isfinite(rawScale)) {
                const float clamped = std::clamp(rawScale, 0.15f, 3.0f);
                m_MMBlendProfileBoneScales[static_cast<size_t>(idx)] = clamped;
                maxScale = std::max(maxScale, clamped);
                anyMatched = true;
            }
        }
        if (!anyMatched) {
            ClearMotionMatchBlendProfile();
            return;
        }
        m_MMHasBlendProfile = true;
        m_MMBlendProfileMaxScale = maxScale;
        m_MotionMatchBlendStack.SetMaxProfileTimeScale(maxScale);
    }

    void AnimatorInstanceState::ClearMotionMatchBlendProfile() noexcept {
        m_MMBlendProfileBoneScales.clear();
        m_MMHasBlendProfile = false;
        m_MMBlendProfileMaxScale = 1.0f;
        m_MotionMatchBlendStack.SetMaxProfileTimeScale(1.0f);
    }

    bool AnimatorInstanceState::IsMotionMatchPlayRateWarpingEnabled() const noexcept {
        return m_MMPlayRateWarpEnabled;
    }

    void AnimatorInstanceState::ConfigureMotionMatchDistanceMatching(DistanceMatchMode mode,
                                                                     float distanceValue,
                                                                     const char* curveName,
                                                                     float minPlayRate,
                                                                     float maxPlayRate) noexcept {
        m_MMDistanceMatchMode = mode;
        m_MMDistanceMatchValue = (std::isfinite(distanceValue) && distanceValue >= 0.0f) ? distanceValue : 0.0f;
        const float lo = (std::isfinite(minPlayRate) && minPlayRate > 0.05f) ? minPlayRate : 0.25f;
        const float hi = (std::isfinite(maxPlayRate) && maxPlayRate >= lo) ? maxPlayRate : std::max(lo, 2.5f);
        m_MMDistanceMatchMinRate = lo;
        m_MMDistanceMatchMaxRate = hi;
        if (curveName && curveName[0] != '\0') {
            const size_t len = std::min(std::strlen(curveName), m_MMDistanceMatchCurveName.size() - 1u);
            std::memcpy(m_MMDistanceMatchCurveName.data(), curveName, len);
            m_MMDistanceMatchCurveName[len] = '\0';
        }
    }

    void AnimatorInstanceState::SetMotionMatchEventTagOverride(uint32_t tagHash,
                                                               float costBias,
                                                               bool requireExact) noexcept {
        m_MMOverrideEventTagHash = tagHash;
        m_MMOverrideEventCostBias = std::isfinite(costBias) ? costBias : 0.0f;
        m_MMOverrideRequireEventTag = requireExact && (tagHash != 0u);
    }

    void AnimatorInstanceState::ClearMotionMatchEventTagOverride() noexcept {
        m_MMOverrideEventTagHash = 0u;
        m_MMOverrideEventCostBias = 0.0f;
        m_MMOverrideRequireEventTag = false;
    }

    void AnimatorInstanceState::SetMotionMatchBranchInOverride(bool branchInOnly,
                                                               float branchInBias) noexcept {
        m_MMOverrideBranchInOnly = branchInOnly;
        m_MMOverrideBranchInCostBias = std::isfinite(branchInBias) ? branchInBias : 0.0f;
    }

    void AnimatorInstanceState::SetMotionMatchDebugRecordingEnabled(bool enabled) {
        if (enabled && !m_MMDebugRecorder) {
            m_MMDebugRecorder = std::make_shared<MotionMatchDebugRecorder>();
        } else if (!enabled) {
            m_MMDebugRecorder.reset();
        }
    }

    void AnimatorInstanceState::ConfigureMotionMatchBlendStack(uint32_t maxLayers,
                                                               BlendStackCurveMode curveMode) noexcept {
        m_MotionMatchBlendStack.Configure(maxLayers, curveMode);
    }

    void AnimatorInstanceState::SetMotionMatchBlendMode(MotionMatchBlendMode mode) noexcept {
        m_MotionMatchBlendMode = mode;
        if (mode != MotionMatchBlendMode::DeadBlend) {
            m_DeadBlend.Reset();
        }
    }

    void AnimatorInstanceState::SetDeadBlendDecayRate(float decayRate) noexcept {
        if (std::isfinite(decayRate) && decayRate >= 0.0f) {
            m_DeadBlendDecayRate = decayRate;
            m_DeadBlend.DecayRate = decayRate;
        }
    }

    void AnimatorInstanceState::SetMotionMatchInterruptMode(MotionMatchInterruptMode mode) noexcept {
        m_MotionMatchInterruptMode = mode;
    }

    void AnimatorInstanceState::SetMotionMatchInterruptCostThreshold(float threshold) noexcept {
        m_MotionMatchInterruptCostThreshold = (std::isfinite(threshold) && threshold > 0.0f) ? threshold : 0.0f;
    }

    void AnimatorInstanceState::SetActivePoseSearchDatabaseWithPrebuiltMap(
        std::shared_ptr<const PoseSearchDatabase> db,
        const std::vector<int32_t>* prebuiltMap) noexcept {
        const bool dbChanged = (m_ActivePoseDatabaseOverride != db);
        if (!dbChanged && m_ActivePoseDbPrebuiltMapPtr == prebuiltMap) return;
        m_ActivePoseDatabaseOverride = std::move(db);
        m_ActivePoseDbPrebuiltMapPtr = prebuiltMap;
        if (dbChanged) {
            m_MotionMatchDatabaseChanged = true;
        }
    }

    void AnimatorInstanceState::SetActivePoseSearchDatabase(std::shared_ptr<const PoseSearchDatabase> db) {
        const bool dbChanged = (m_ActivePoseDatabaseOverride != db);
        if (!dbChanged && !m_ActivePoseDbPrebuiltMapPtr) return;
        m_ActivePoseDatabaseOverride = std::move(db);
        m_ActivePoseDbPrebuiltMapPtr = nullptr;
        m_ActivePoseDbOverrideClipMap.clear();
        if (m_ActivePoseDatabaseOverride && m_Program) {
            const auto& refs = m_ActivePoseDatabaseOverride->GetClipRefs();
            m_ActivePoseDbOverrideClipMap.reserve(refs.size());
            for (const auto& ref : refs) {
                int32_t foundIdx = -1;
                for (size_t i = 0; i < m_Program->Clips.size(); ++i) {
                    if (m_Program->Clips[i].Reference == ref ||
                        (m_Program->Clips[i].Clip && m_Program->Clips[i].Clip->GetName() == ref)) {
                        foundIdx = static_cast<int32_t>(i);
                        break;
                    }
                }
                m_ActivePoseDbOverrideClipMap.push_back(foundIdx);
            }
        }
        if (dbChanged) {
            m_MotionMatchDatabaseChanged = true;
        }
    }

    void AnimatorInstanceState::ClearActivePoseSearchDatabase() noexcept {
        if (!m_ActivePoseDatabaseOverride && !m_ActivePoseDbPrebuiltMapPtr) return;
        m_ActivePoseDatabaseOverride.reset();
        m_ActivePoseDbPrebuiltMapPtr = nullptr;
        m_ActivePoseDbOverrideClipMap.clear();
        m_ActiveCandidateDbCount = 0u;
        m_MotionMatchDatabaseChanged = true;
    }

    void AnimatorInstanceState::EvaluateChooserDatabaseOverrides() {
        if (!m_Program || m_Program->ChooserNodes.empty()) return;
        for (const auto& cNode : m_Program->ChooserNodes) {
            if (!cNode.Table) continue;
            ChooserEvalContext ctx;
            for (const auto& p : m_Program->Parameters) {
                if (p.Type == AnimatorParameterType::Bool && p.TypedSlotIndex < m_BoolValues.size()) {
                    ctx.SetBoolHash(p.NameHash, m_BoolValues[p.TypedSlotIndex] != 0u);
                } else if (p.Type == AnimatorParameterType::Int && p.TypedSlotIndex < m_IntValues.size()) {
                    ctx.SetIntHash(p.NameHash, m_IntValues[p.TypedSlotIndex]);
                } else if (p.Type == AnimatorParameterType::Float && p.TypedSlotIndex < m_FloatValues.size()) {
                    ctx.SetFloatHash(p.NameHash, m_FloatValues[p.TypedSlotIndex]);
                }
            }
            if (cNode.Table->GetDefinition().MultiSelect) {
                ChooserMultiEvalResult mRes{};
                if (!cNode.Table->EvaluateMulti(ctx, mRes)) continue;
                std::array<std::shared_ptr<const PoseSearchDatabase>, kMaxChooserMultiResults> nextDbs{};
                std::array<const std::vector<int32_t>*, kMaxChooserMultiResults> nextMaps{};
                std::array<float, kMaxChooserMultiResults> nextBiases{};
                uint32_t nextCount = 0u;
                bool activeStillPresent = false;
                for (uint32_t i = 0u; i < mRes.Count && nextCount < kMaxChooserMultiResults; ++i) {
                    const auto& e = mRes.Entries[i];
                    if (e.ResultKind != ChooserResultKind::PoseSearchDatabase ||
                        e.ResultAssetIndex >= cNode.BoundDatabases.size() ||
                        !cNode.BoundDatabases[e.ResultAssetIndex]) {
                        continue;
                    }
                    const auto& db = cNode.BoundDatabases[e.ResultAssetIndex];
                    const std::vector<int32_t>* mapPtr = (e.ResultAssetIndex < cNode.BoundDatabaseClipMaps.size() &&
                                                          !cNode.BoundDatabaseClipMaps[e.ResultAssetIndex].empty())
                        ? &cNode.BoundDatabaseClipMaps[e.ResultAssetIndex]
                        : nullptr;
                    nextDbs[nextCount] = db;
                    nextMaps[nextCount] = mapPtr;
                    nextBiases[nextCount] = mRes.CostBiases[i];
                    if (db == m_ActivePoseDatabaseOverride) activeStillPresent = true;
                    ++nextCount;
                }
                if (nextCount == 0u) continue;
                bool setChanged = (nextCount != m_ActiveCandidateDbCount);
                if (!setChanged) {
                    for (uint32_t i = 0u; i < nextCount; ++i) {
                        if (nextDbs[i] != m_ActiveCandidateDatabases[i] ||
                            std::abs(nextBiases[i] - m_ActiveCandidateDbCostBiases[i]) > 1e-5f) {
                            setChanged = true;
                            break;
                        }
                    }
                }
                m_ActiveCandidateDatabases = nextDbs;
                m_ActiveCandidateDbClipMaps = nextMaps;
                m_ActiveCandidateDbCostBiases = nextBiases;
                m_ActiveCandidateDbCount = nextCount;
                if (!activeStillPresent) {
                    if (nextMaps[0]) {
                        SetActivePoseSearchDatabaseWithPrebuiltMap(nextDbs[0], nextMaps[0]);
                    } else {
                        SetActivePoseSearchDatabase(nextDbs[0]);
                    }
                } else if (setChanged) {
                    m_MotionMatchSearchAccum = std::max(m_MotionMatchSearchAccum, 10.0f);
                }
            } else {
                m_ActiveCandidateDbCount = 0u;
                ChooserEvalResult cRes{};
                if (cNode.Table->Evaluate(ctx, cRes) &&
                    cRes.ResultKind == ChooserResultKind::PoseSearchDatabase &&
                    cRes.ResultAssetIndex < cNode.BoundDatabases.size() &&
                    cNode.BoundDatabases[cRes.ResultAssetIndex]) {
                    const std::vector<int32_t>* mapPtr = (cRes.ResultAssetIndex < cNode.BoundDatabaseClipMaps.size() &&
                                                          !cNode.BoundDatabaseClipMaps[cRes.ResultAssetIndex].empty())
                        ? &cNode.BoundDatabaseClipMaps[cRes.ResultAssetIndex]
                        : nullptr;
                    if (mapPtr) {
                        SetActivePoseSearchDatabaseWithPrebuiltMap(cNode.BoundDatabases[cRes.ResultAssetIndex], mapPtr);
                    } else {
                        SetActivePoseSearchDatabase(cNode.BoundDatabases[cRes.ResultAssetIndex]);
                    }
                }
            }
        }
    }

    void AnimatorInstanceState::StepMotionMatchingAndRetarget(float fixedDt, PoseEvalScratch& scratch) {
        if (!m_Program) return;

        if (m_CurrentStateIndex >= 0 && static_cast<size_t>(m_CurrentStateIndex) < m_Program->States.size()) {
            const auto& curState = m_Program->States[static_cast<size_t>(m_CurrentStateIndex)];
            if (curState.NodeType == AnimationNodeType::MotionMatching) {
                // Zero-lag Chooser evaluation so DB switches occur on the same tick before searching.
                if (!m_MotionMatchSimulatedProxy) {
                    EvaluateChooserDatabaseOverrides();
                }

                const PoseSearchDatabase* activeDb = m_ActivePoseDatabaseOverride
                    ? m_ActivePoseDatabaseOverride.get()
                    : curState.PoseDatabase.get();
                const std::vector<int32_t>* activeClipMapPtr = m_ActivePoseDatabaseOverride
                    ? (m_ActivePoseDbPrebuiltMapPtr ? m_ActivePoseDbPrebuiltMapPtr : &m_ActivePoseDbOverrideClipMap)
                    : &curState.PoseDbClipToProgramClip;
                const std::vector<int32_t>& clipMap = *activeClipMapPtr;

                const float baseCurSpeed = std::max(0.0f, curState.SpeedMultiplier);
                float clipSpeed = 0.0f;
                if (const auto* top = m_MotionMatchBlendStack.GetTopLayer();
                    top && !top->IsBlendSpace && top->ProgramClipIndex >= 0 &&
                    static_cast<size_t>(top->ProgramClipIndex) < m_Program->Clips.size()) {
                    clipSpeed = ComputeClipHorizontalSpeed(
                        m_Program->Clips[static_cast<size_t>(top->ProgramClipIndex)],
                        static_cast<float>(top->Time),
                        curState.Loop && top->Loop);
                }
                m_MMActiveClipSpeed = clipSpeed;

                float targetPlayRate = 1.0f;
                if (m_MMPlayRateWarpEnabled && m_MMHasGroundSpeed) {
                    if (clipSpeed > 0.25f && m_MMGroundSpeed > 0.10f) {
                        targetPlayRate = std::clamp(m_MMGroundSpeed / clipSpeed, m_MMPlayRateMin, m_MMPlayRateMax);
                    }
                    const float smoothAlpha = (fixedDt > 0.0f)
                        ? (1.0f - std::exp(-m_MMPlayRateSmoothingHz * fixedDt))
                        : 1.0f;
                    m_MMCurrentPlayRate += (targetPlayRate - m_MMCurrentPlayRate) * std::clamp(smoothAlpha, 0.0f, 1.0f);
                } else {
                    m_MMCurrentPlayRate = 1.0f;
                }
                const float curSpeed = baseCurSpeed * m_MMCurrentPlayRate;
                m_MMLastStepDistanceMatched = false;
                bool distMatchedTop = false;
                double distMatchedTopAdv = 0.0;
                double distMatchedTopNextTime = 0.0;
                std::array<MotionMatchBlendLayer, kMaxMotionMatchBlendStackLayers> preLayers{};
                const uint32_t preLayerCount = std::min<uint32_t>(
                    m_MotionMatchBlendStack.GetActiveLayerCount(), kMaxMotionMatchBlendStackLayers);
                for (uint32_t li = 0u; li < preLayerCount; ++li) {
                    preLayers[li] = m_MotionMatchBlendStack.GetLayer(li);
                }

                if (m_MMDistanceMatchMode != DistanceMatchMode::None && fixedDt > 1e-6f && preLayerCount > 0u) {
                    const auto& preTop = preLayers[preLayerCount - 1u];
                    if (preTop.Active && !preTop.IsBlendSpace && preTop.ProgramClipIndex >= 0 &&
                        static_cast<size_t>(preTop.ProgramClipIndex) < m_Program->Clips.size()) {
                        const auto& clipPtr = m_Program->Clips[static_cast<size_t>(preTop.ProgramClipIndex)].Clip;
                        if (clipPtr && clipPtr->GetDuration() > 1e-4f) {
                            const AnimationFloatCurve* distCurve = nullptr;
                            const char* targetName = m_MMDistanceMatchCurveName.data();
                            for (const auto& c : clipPtr->GetCurves()) {
                                if (c.Name == targetName && c.Keys.size() >= 2u) {
                                    distCurve = &c;
                                    break;
                                }
                            }
                            if (distCurve) {
                                const double effDur = static_cast<double>(clipPtr->GetDuration());
                                const double prevT = std::clamp(preTop.Time, 0.0, effDur);
                                const double minAdv = static_cast<double>(m_MMDistanceMatchMinRate) * static_cast<double>(fixedDt);
                                const double maxAdv = static_cast<double>(m_MMDistanceMatchMaxRate) * static_cast<double>(fixedDt);
                                if (m_MMDistanceMatchMode == DistanceMatchMode::ToTarget) {
                                    if (m_MMDistanceMatchValue > 1e-4f) {
                                        const double matchedT = std::clamp(
                                            static_cast<double>(DistanceMatching::FindTimeForDistance(*distCurve, -m_MMDistanceMatchValue)),
                                            0.0, effDur);
                                        const double rawDelta = std::max(0.0, matchedT - prevT);
                                        distMatchedTopAdv = std::clamp(rawDelta, minAdv, maxAdv);
                                    } else {
                                        distMatchedTopAdv = std::clamp(static_cast<double>(fixedDt) * static_cast<double>(baseCurSpeed), 0.0, maxAdv);
                                    }
                                    distMatchedTopNextTime = std::min(effDur, prevT + distMatchedTopAdv);
                                    distMatchedTop = true;
                                } else if (m_MMDistanceMatchMode == DistanceMatchMode::AdvanceByDistance && m_MMDistanceMatchValue > 1e-5f) {
                                    const float curDist = distCurve->Evaluate(static_cast<float>(prevT));
                                    const float curveMax = distCurve->Keys.back().Value;
                                    if (curDist < curveMax - 1e-4f) {
                                        const double targetT = std::clamp(
                                            static_cast<double>(DistanceMatching::FindTimeForDistance(*distCurve, curDist + m_MMDistanceMatchValue)),
                                            0.0, effDur);
                                        distMatchedTopAdv = std::clamp(std::max(0.0, targetT - prevT), minAdv, maxAdv);
                                        distMatchedTopNextTime = std::min(effDur, prevT + distMatchedTopAdv);
                                        distMatchedTop = true;
                                    }
                                }
                            }
                        }
                    }
                }

                m_MotionMatchBlendStack.Step(fixedDt, curSpeed, m_Program.get(), &QueryProgramClipDuration);
                if (distMatchedTop) {
                    if (auto* postTop = m_MotionMatchBlendStack.GetTopLayerMutable();
                        postTop && preLayerCount > 0u &&
                        postTop->ProgramClipIndex == preLayers[preLayerCount - 1u].ProgramClipIndex) {
                        postTop->Time = distMatchedTopNextTime;
                        m_MMLastStepDistanceMatched = true;
                    } else {
                        distMatchedTop = false;
                    }
                }
                if (fixedDt > 1e-6f && (curSpeed > 1e-6f || distMatchedTop)) {
                    for (uint32_t li = 0u; li < preLayerCount; ++li) {
                        const auto& layer = preLayers[li];
                        if (layer.Active && !layer.IsBlendSpace && layer.ProgramClipIndex >= 0 && layer.Weight > 1e-5f) {
                            const bool isTopDistMatched = distMatchedTop && (li + 1u == preLayerCount);
                            const double layerAdv = isTopDistMatched
                                ? distMatchedTopAdv
                                : (static_cast<double>(fixedDt) * static_cast<double>(curSpeed * layer.Speed));
                            if (layerAdv > 1e-6) {
                                AccumulateRootMotion(layer.ProgramClipIndex, layer.Time, layerAdv, layer.Loop, layer.Weight, layer.Mirrored);
                            }
                        }
                    }
                }
                m_MotionMatchSearchAccum += fixedDt;
                m_MotionMatchCooldown = std::max(0.0f, m_MotionMatchCooldown - fixedDt);
                if (m_DeadBlend.Active) {
                    m_DeadBlend.Elapsed += fixedDt;
                    if (m_DeadBlend.Elapsed >= m_DeadBlend.Duration) {
                        m_DeadBlend.Active = false;
                    }
                }

                bool prevTopMirrored = false;
                if (const auto* top = m_MotionMatchBlendStack.GetTopLayer()) {
                    m_MotionMatchActiveDbClip = top->DbClipIndex;
                    m_MotionMatchActiveTime = top->Time;
                    m_MotionMatchActiveClipLoop = top->Loop;
                    prevTopMirrored = top->Mirrored;
                } else {
                    m_MotionMatchActiveTime += static_cast<double>(fixedDt) * static_cast<double>(curSpeed);
                }

                int32_t activeProgClip = -1;
                double activeDur = 0.0;
                bool isInsideBlockWindow = false;
                if (const auto* top = m_MotionMatchBlendStack.GetTopLayer()) {
                    activeProgClip = top->ProgramClipIndex;
                } else if (m_MotionMatchActiveDbClip >= 0 &&
                           static_cast<size_t>(m_MotionMatchActiveDbClip) < clipMap.size()) {
                    activeProgClip = clipMap[static_cast<size_t>(m_MotionMatchActiveDbClip)];
                }
                if (activeProgClip >= 0 && static_cast<size_t>(activeProgClip) < m_Program->Clips.size() &&
                    m_Program->Clips[static_cast<size_t>(activeProgClip)].Clip) {
                    const auto& activeClip = *m_Program->Clips[static_cast<size_t>(activeProgClip)].Clip;
                    activeDur = static_cast<double>(std::max(0.0f, activeClip.GetDuration()));
                    const float curTf = static_cast<float>(m_MotionMatchActiveTime);
                    for (const auto& win : activeClip.GetPoseSearchWindows()) {
                        if (win.Kind == PoseSearchWindowKind::BlockTransition &&
                            curTf >= win.StartTime - 1e-4f && curTf <= win.EndTime + 1e-4f) {
                            isInsideBlockWindow = true;
                            break;
                        }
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

                const bool dbChangedNow = m_MotionMatchDatabaseChanged;
                const bool isForceMode = (m_MotionMatchInterruptMode == MotionMatchInterruptMode::ForceInterrupt);
                const bool respectBlockWindow =
                    (m_MotionMatchInterruptMode == MotionMatchInterruptMode::NeverInterruptDuringBlockWindow ||
                     m_MotionMatchInterruptMode == MotionMatchInterruptMode::InterruptOnDatabaseChange) &&
                    isInsideBlockWindow && !forceEndOfNonLoopSearch && !dbChangedNow;

                // M64-E1.2: Simulated proxies replicate server choices and never execute local DB queries.
                if (m_MotionMatchSimulatedProxy) {
                    m_LastMotionMatchCostBreakdown.ActiveLayerCount = m_MotionMatchBlendStack.GetActiveLayerCount();
                    m_LastMotionMatchCostBreakdown.BlockedByWindow = false;
                    return;
                }

                const uint32_t jumpsBeforeStep = m_MotionMatchJumpCount;
                const bool inActiveDeadBlend =
                    m_DeadBlend.Active && (m_DeadBlend.Elapsed < m_DeadBlend.Duration * 0.75f);
                const bool shouldSearch =
                    (m_MotionMatchActiveDbClip < 0) ||
                    forceEndOfNonLoopSearch ||
                    dbChangedNow ||
                    isForceMode ||
                    (!inActiveDeadBlend && m_MotionMatchCooldown <= 1e-5f &&
                     m_MotionMatchSearchAccum >= curState.MotionMatchSearchInterval);

                if (shouldSearch) {
                    m_MotionMatchSearchAccum = 0.0f;
                    ++m_MotionMatchSearchCount;
                    PoseSearchQuery effectiveQuery = m_MotionMatchQuery;
                    if (m_MMOverrideEventTagHash != 0u) {
                        effectiveQuery.DesiredEventTagHash = m_MMOverrideEventTagHash;
                        effectiveQuery.EventCostBias = m_MMOverrideEventCostBias;
                        effectiveQuery.RequireEventTag = m_MMOverrideRequireEventTag;
                    }
                    if (m_MMOverrideBranchInOnly) {
                        effectiveQuery.BranchInOnly = true;
                    }
                    if (std::abs(m_MMOverrideBranchInCostBias) > 1e-6f) {
                        effectiveQuery.BranchInCostBias = m_MMOverrideBranchInCostBias;
                    }
                    PoseSearchResult matchRes{};
                    PoseSearchCostBreakdown breakdown{};
                    uint32_t winningCandIdx = UINT32_MAX;
                    const PoseSearchDatabase* searchWinnerDb = activeDb;
                    const std::vector<int32_t>* searchWinnerClipMap = &clipMap;
                    if (m_ActiveCandidateDbCount > 1u) {
                        for (uint32_t di = 0u; di < m_ActiveCandidateDbCount; ++di) {
                            const auto& candDb = m_ActiveCandidateDatabases[di];
                            if (!candDb || candDb->IsEmpty()) continue;
                            const bool isCurrentOwner = (!dbChangedNow && candDb == m_ActivePoseDatabaseOverride && m_MotionMatchActiveDbClip >= 0);
                            const uint32_t curDbClip = isCurrentOwner ? static_cast<uint32_t>(m_MotionMatchActiveDbClip) : UINT32_MAX;
                            PoseSearchCostBreakdown candBd{};
                            PoseSearchResult candRes = candDb->Query(
                                effectiveQuery, curDbClip,
                                isCurrentOwner ? static_cast<float>(m_MotionMatchActiveTime) : 0.0f,
                                &candBd, isCurrentOwner ? prevTopMirrored : false);
                            if (!candRes.Valid) continue;
                            candRes.Cost += m_ActiveCandidateDbCostBiases[di];
                            candBd.TotalCost = candRes.Cost;
                            candBd.WindowBias += m_ActiveCandidateDbCostBiases[di];
                            if (!matchRes.Valid || candRes.Cost < matchRes.Cost) {
                                matchRes = candRes;
                                breakdown = candBd;
                                winningCandIdx = di;
                                searchWinnerDb = candDb.get();
                                if (m_ActiveCandidateDbClipMaps[di]) {
                                    searchWinnerClipMap = m_ActiveCandidateDbClipMaps[di];
                                }
                            }
                        }
                    } else if (activeDb && !activeDb->IsEmpty()) {
                        const uint32_t curDbClip = (!dbChangedNow && m_MotionMatchActiveDbClip >= 0)
                            ? static_cast<uint32_t>(m_MotionMatchActiveDbClip)
                            : UINT32_MAX;
                        matchRes = activeDb->Query(effectiveQuery, curDbClip,
                                                   static_cast<float>(m_MotionMatchActiveTime),
                                                   &breakdown, prevTopMirrored);
                    }
                    const bool winnerSwitchedDb =
                        (winningCandIdx != UINT32_MAX &&
                         m_ActiveCandidateDatabases[winningCandIdx] != m_ActivePoseDatabaseOverride);
                    breakdown.DatabaseChanged = dbChangedNow || winnerSwitchedDb;
                    breakdown.BlockedByWindow = respectBlockWindow;
                    breakdown.ActiveLayerCount = m_MotionMatchBlendStack.GetActiveLayerCount();
                    m_LastMotionMatchResult = matchRes;
                    m_LastMotionMatchCostBreakdown = breakdown;
                    m_MotionMatchDatabaseChanged = false;

                    const std::vector<int32_t>& winnerMap = *searchWinnerClipMap;
                    if (matchRes.Valid && (matchRes.IsBlendSpace || matchRes.ClipIndex < winnerMap.size())) {
                        const uint32_t targetEntryFlags = (searchWinnerDb &&
                                                           matchRes.EntryIndex < searchWinnerDb->GetEntries().size())
                            ? searchWinnerDb->GetEntries()[matchRes.EntryIndex].Flags
                            : kPoseEntryFlagLooping;
                        const bool targetIsBS = (targetEntryFlags & kPoseEntryFlagBlendSpace) != 0u;
                        const int32_t targetProgClip = targetIsBS ? -1 : winnerMap[matchRes.ClipIndex];
                        const bool targetEntryLoop = (targetEntryFlags & kPoseEntryFlagLooping) != 0u;
                        const bool targetMirrored = (targetEntryFlags & kPoseEntryFlagMirrored) != 0u;
                        const bool targetLoop = curState.Loop && targetEntryLoop;
                        const bool clipChanged =
                            dbChangedNow || winnerSwitchedDb ||
                            (static_cast<int32_t>(matchRes.ClipIndex) != m_MotionMatchActiveDbClip) ||
                            (targetMirrored != prevTopMirrored);
                        double timeDelta = std::abs(static_cast<double>(matchRes.SampleTime) - m_MotionMatchActiveTime);
                        if (!clipChanged && curState.Loop && targetEntryLoop && activeDur > 1e-4) {
                            timeDelta = std::min(timeDelta, activeDur - timeDelta);
                        }
                        const bool largeTimeJump = (timeDelta > 0.25);

                        bool allowTransition = !respectBlockWindow;
                        if (allowTransition &&
                            !dbChangedNow && !forceEndOfNonLoopSearch &&
                            m_MotionMatchActiveDbClip >= 0 &&
                            (clipChanged || largeTimeJump)) {
                            if (m_MotionMatchInterruptMode == MotionMatchInterruptMode::InterruptOnCostThreshold &&
                                m_MotionMatchInterruptCostThreshold > 0.0f &&
                                matchRes.Cost > m_MotionMatchInterruptCostThreshold) {
                                // Keep current clip if candidate does not meet cost improvement requirement.
                                allowTransition = false;
                            } else if (m_MotionMatchInterruptMode == MotionMatchInterruptMode::InterruptOnDatabaseChange &&
                                       activeDb) {
                                float contRawCost = -1.0f;
                                float contBiasedCost = -1.0f;
                                if (activeDb->EvaluateContinuingPoseCost(
                                        m_MotionMatchQuery,
                                        static_cast<uint32_t>(m_MotionMatchActiveDbClip),
                                        static_cast<float>(m_MotionMatchActiveTime),
                                        prevTopMirrored,
                                        contRawCost,
                                        contBiasedCost)) {
                                    breakdown.ContinuingPoseCost = contRawCost;
                                    m_LastMotionMatchCostBreakdown.ContinuingPoseCost = contRawCost;
                                    float ownerCostBias = 0.0f;
                                    if (m_ActiveCandidateDbCount > 1u) {
                                        for (uint32_t di = 0u; di < m_ActiveCandidateDbCount; ++di) {
                                            if (m_ActiveCandidateDatabases[di] == m_ActivePoseDatabaseOverride) {
                                                ownerCostBias = m_ActiveCandidateDbCostBiases[di];
                                                break;
                                            }
                                        }
                                    }
                                    const float hysteresisMargin = std::max(0.5f, 0.12f * std::max(0.0f, contRawCost));
                                    if (matchRes.Cost >= (contBiasedCost + ownerCostBias) - hysteresisMargin) {
                                        allowTransition = false;
                                    }
                                }
                            }
                        }

                        if (allowTransition && (targetIsBS || targetProgClip >= 0) && (clipChanged || largeTimeJump)) {
                            const bool hadActiveClip = (m_MotionMatchActiveDbClip >= 0 && activeProgClip >= 0);
                            const bool useDeadBlend = (m_MotionMatchBlendMode == MotionMatchBlendMode::DeadBlend) && hadActiveClip && m_Program->Rig;
                            const bool willOverflow =
                                (m_MotionMatchBlendStack.GetActiveLayerCount() >= m_MotionMatchBlendStack.GetMaxActiveLayers());
                            const float dbBlendSec = (searchWinnerDb && searchWinnerDb->GetInertializeDuration() > 1e-4f)
                                ? searchWinnerDb->GetInertializeDuration()
                                : curState.MotionMatchBlendSeconds;
                            const float blendSec = hadActiveClip
                                ? std::max(0.05f, dbBlendSec)
                                : 0.0f;

                            if (useDeadBlend) {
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

                                if (prevTopMirrored && curves0 && curvesPrev) {
                                    Detail::SwapMirroredCurves(curves0, curveCount, m_Program->MirroredCurvePartner);
                                    Detail::SwapMirroredCurves(curvesPrev, curveCount, m_Program->MirroredCurvePartner);
                                }
                                const MirrorDataTable* activeMirror = m_ActivePoseDatabaseOverride
                                    ? m_ActivePoseDatabaseOverride->GetRuntimeMirrorTable().get()
                                    : curState.PoseDbMirrorTable.get();
                                if (prevTopMirrored && activeMirror &&
                                    scratch.BlendStackMirrorPose.GetBoneCount() == boneCount) {
                                    regSrc0.Pose.BindSkeleton(*m_Program->Rig);
                                    activeMirror->MirrorPose(regSrc0.Pose, scratch.BlendStackMirrorPose);
                                    regSrc0.Pose.Transforms = scratch.BlendStackMirrorPose.Transforms;
                                    regSrc0.Pose.BindSkeleton(*m_Program->Rig);

                                    regSrcPrev.Pose.BindSkeleton(*m_Program->Rig);
                                    activeMirror->MirrorPose(regSrcPrev.Pose, scratch.BlendStackMirrorPose);
                                    regSrcPrev.Pose.Transforms = scratch.BlendStackMirrorPose.Transforms;
                                    regSrcPrev.Pose.BindSkeleton(*m_Program->Rig);
                                }

                                if (m_DeadBlend.Active && m_DeadBlend.Elapsed < m_DeadBlend.Duration) {
                                    const float t0 = m_DeadBlend.Elapsed;
                                    const float tPrev = std::max(0.0f, t0 - kEps);
                                    ApplyDeadBlendAtElapsed(t0, regSrc0.Pose, curves0, false, nullptr);
                                    ApplyDeadBlendAtElapsed(tPrev, regSrcPrev.Pose, curvesPrev, false, nullptr);
                                }

                                CaptureDeadBlendSnapshot(regSrc0.Pose, curves0, regSrcPrev.Pose, curvesPrev, kEps, blendSec);
                                // Keep BlendStack strictly at 1 active layer when DeadBlend handles the transition.
                                m_MotionMatchBlendStack.Reset();
                                m_Inertializer.Active = false;
                            } else if (!targetIsBS && hadActiveClip && willOverflow && m_Program->Rig) {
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
                            }

                            const float pushBlendSec = useDeadBlend ? 0.0f : blendSec;
                            bool overflowed = false;
                            if (targetIsBS) {
                                m_MotionMatchBlendStack.PushBlendSpaceLayer(
                                    static_cast<int32_t>(matchRes.ClipIndex),
                                    matchRes.ParamX,
                                    matchRes.ParamY,
                                    static_cast<double>(matchRes.SampleTime),
                                    pushBlendSec,
                                    targetLoop,
                                    targetMirrored,
                                    targetEntryFlags,
                                    overflowed);
                            } else {
                                m_MotionMatchBlendStack.PushLayer(
                                    static_cast<int32_t>(matchRes.ClipIndex),
                                    targetProgClip,
                                    static_cast<double>(matchRes.SampleTime),
                                    pushBlendSec,
                                    targetLoop,
                                    targetMirrored,
                                    targetEntryFlags,
                                    overflowed);
                            }
                            if (hadActiveClip) {
                                ++m_MotionMatchJumpCount;
                                m_MotionMatchCooldown = isForceMode ? 0.0f : 0.22f;
                            }
                            if (winnerSwitchedDb && winningCandIdx != UINT32_MAX) {
                                m_ActivePoseDatabaseOverride = m_ActiveCandidateDatabases[winningCandIdx];
                                m_ActivePoseDbPrebuiltMapPtr = m_ActiveCandidateDbClipMaps[winningCandIdx];
                            }
                            m_MotionMatchActiveDbClip = static_cast<int32_t>(matchRes.ClipIndex);
                            m_MotionMatchActiveTime = static_cast<double>(matchRes.SampleTime);
                            m_MotionMatchActiveClipLoop = targetEntryLoop;
                            m_LastMotionMatchCostBreakdown.ActiveLayerCount = m_MotionMatchBlendStack.GetActiveLayerCount();
                            for (auto& ch : m_BaseSourceCursors.ChannelCursors) {
                                std::fill(ch.begin(), ch.end(), ChannelKeyCursor{});
                            }
                            for (auto& cu : m_BaseSourceCursors.CurveCursors) {
                                std::fill(cu.begin(), cu.end(), CurveKeyCursor{});
                            }
                        }
                    } else if (!matchRes.Valid && !respectBlockWindow) {
                        m_MotionMatchBlendStack.Reset();
                        m_MotionMatchActiveDbClip = -1;
                        m_MotionMatchActiveClipLoop = true;
                        m_LastMotionMatchCostBreakdown.ActiveLayerCount = 0u;
                    }
                } else {
                    m_LastMotionMatchCostBreakdown.ActiveLayerCount = m_MotionMatchBlendStack.GetActiveLayerCount();
                    m_LastMotionMatchCostBreakdown.BlockedByWindow = respectBlockWindow;
                }

                // M64B-C0.1: Opt-in zero-allocation debug ring-buffer capture (0 B / 0 allocs when disabled).
                if (m_MMDebugRecorder) {
                    MotionMatchDebugFrame dbg{};
                    dbg.FrameIndex = m_MMDebugFrameCounter++;
                    dbg.TimestampSec = static_cast<float>(m_GraphTime);
                    const PoseSearchDatabase* recDb = m_ActivePoseDatabaseOverride
                        ? m_ActivePoseDatabaseOverride.get()
                        : curState.PoseDatabase.get();
                    if (recDb) {
                        MotionMatchDebugFrame::CopyName(dbg.ActiveDatabaseName, recDb->GetName());
                    }
                    dbg.ActiveClipIndex = (m_MotionMatchActiveDbClip >= 0) ? static_cast<uint32_t>(m_MotionMatchActiveDbClip) : 0u;
                    dbg.ActiveTime = static_cast<float>(m_MotionMatchActiveTime);
                    dbg.ActivePlayRate = m_MMCurrentPlayRate;
                    dbg.Jumped = (m_MotionMatchJumpCount > jumpsBeforeStep);
                    dbg.DatabaseChanged = m_LastMotionMatchCostBreakdown.DatabaseChanged;
                    dbg.BlockedByWindow = respectBlockWindow;
                    dbg.SearchedThisFrame = shouldSearch;
                    dbg.Query = m_MotionMatchQuery;
                    if (m_MMOverrideEventTagHash != 0u) {
                        dbg.Query.DesiredEventTagHash = m_MMOverrideEventTagHash;
                        dbg.Query.EventCostBias = m_MMOverrideEventCostBias;
                        dbg.Query.RequireEventTag = m_MMOverrideRequireEventTag;
                    }
                    if (m_MMOverrideBranchInOnly) dbg.Query.BranchInOnly = true;
                    if (std::abs(m_MMOverrideBranchInCostBias) > 1e-6f) {
                        dbg.Query.BranchInCostBias = m_MMOverrideBranchInCostBias;
                    }

                    if (recDb && !recDb->IsEmpty() && (shouldSearch || m_MMDebugRecorder->GetFrameCount() == 0u)) {
                        const uint32_t curDbClip = (m_MotionMatchActiveDbClip >= 0)
                            ? static_cast<uint32_t>(m_MotionMatchActiveDbClip)
                            : UINT32_MAX;
                        dbg.CandidateCount = recDb->QueryTopK(
                            dbg.Query, curDbClip, static_cast<float>(m_MotionMatchActiveTime), prevTopMirrored,
                            dbg.Candidates.data(), kMotionMatchDebugTopK);
                        const auto& clipRefs = recDb->GetClipRefs();
                        for (uint32_t ci = 0u; ci < dbg.CandidateCount; ++ci) {
                            const uint32_t cIdx = dbg.Candidates[ci].ClipIndex;
                            if (cIdx < clipRefs.size()) {
                                MotionMatchDebugFrame::CopyName(dbg.CandidateClipNames[ci], clipRefs[cIdx]);
                            }
                        }
                    } else if (const auto* prev = m_MMDebugRecorder->GetLatestFrame()) {
                        dbg.CandidateCount = prev->CandidateCount;
                        dbg.Candidates = prev->Candidates;
                        std::memcpy(dbg.CandidateClipNames, prev->CandidateClipNames, sizeof(dbg.CandidateClipNames));
                    }

                    const uint32_t chCount = std::min<uint32_t>(m_ActiveCandidateDbCount, kMotionMatchDebugMaxChooserDbs);
                    dbg.MatchedChooserDbCount = chCount;
                    for (uint32_t di = 0u; di < chCount; ++di) {
                        if (m_ActiveCandidateDatabases[di]) {
                            MotionMatchDebugFrame::CopyName(dbg.MatchedChooserDbNames[di], m_ActiveCandidateDatabases[di]->GetName());
                        }
                        dbg.MatchedChooserDbBiases[di] = m_ActiveCandidateDbCostBiases[di];
                    }

                    dbg.BlendLayerCount = std::min<uint32_t>(m_MotionMatchBlendStack.GetActiveLayerCount(), kMaxMotionMatchBlendStackLayers);
                    for (uint32_t li = 0u; li < dbg.BlendLayerCount; ++li) {
                        dbg.BlendLayers[li] = m_MotionMatchBlendStack.GetLayer(li);
                    }

                    dbg.LeftFootPos = dbg.Query.LeftFootPos;
                    dbg.RightFootPos = dbg.Query.RightFootPos;
                    dbg.LeftFootVel = dbg.Query.LeftFootVel;
                    dbg.RightFootVel = dbg.Query.RightFootVel;
                    m_MMDebugRecorder->Record(dbg);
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

    void AnimatorInstanceState::SetMotionMatchSimulatedProxy(bool enabled) noexcept {
        m_MotionMatchSimulatedProxy = enabled;
        if (!enabled) {
            m_HasAppliedMotionMatchSeq = false;
            m_LastAppliedMotionMatchSeq = 0u;
        }
    }

    void AnimatorInstanceState::GetMotionMatchActiveBlendSpaceParams(float& outParamX, float& outParamY) const noexcept {
        outParamX = 0.0f;
        outParamY = 0.0f;
        if (const auto* top = m_MotionMatchBlendStack.GetTopLayer()) {
            if (top->IsBlendSpace) {
                outParamX = top->ParamX;
                outParamY = top->ParamY;
            }
        }
    }

    ReplicatedMotionMatchState AnimatorInstanceState::BuildReplicatedMotionMatchState(uint16_t sequence) const noexcept {
        std::string_view dbName;
        float blendSec = 0.2f;
        if (m_ActivePoseDatabaseOverride) {
            dbName = m_ActivePoseDatabaseOverride->GetName();
        }
        if (m_Program && m_CurrentStateIndex >= 0 && static_cast<size_t>(m_CurrentStateIndex) < m_Program->States.size()) {
            const auto& st = m_Program->States[static_cast<size_t>(m_CurrentStateIndex)];
            if (dbName.empty() && st.PoseDatabase) dbName = st.PoseDatabase->GetName();
            blendSec = std::max(0.0f, st.MotionMatchBlendSeconds);
        }
        bool mirrored = false;
        bool isBS = false;
        bool loop = m_MotionMatchActiveClipLoop;
        if (const auto* top = m_MotionMatchBlendStack.GetTopLayer()) {
            mirrored = top->Mirrored;
            isBS = top->IsBlendSpace;
            loop = top->Loop;
        }
        return PackReplicatedMotionMatchState(
            dbName,
            m_MotionMatchActiveDbClip,
            static_cast<float>(m_MotionMatchActiveTime),
            blendSec,
            mirrored,
            loop,
            isBS,
            sequence);
    }

    bool AnimatorInstanceState::ApplyReplicatedMotionMatchState(const ReplicatedMotionMatchState& state,
                                                                float estimatedRttHalfSec,
                                                                float blendParamX,
                                                                float blendParamY) {
        if (!m_Program) return false;
        if (m_HasAppliedMotionMatchSeq && !IsMotionMatchSequenceNewer(state.Sequence, m_LastAppliedMotionMatchSeq)) {
            return false; // Reject stale / out-of-order snapshot.
        }
        m_LastAppliedMotionMatchSeq = state.Sequence;
        m_HasAppliedMotionMatchSeq = true;

        if (!state.IsValid()) {
            m_MotionMatchBlendStack.Reset();
            m_MotionMatchActiveDbClip = -1;
            m_MotionMatchActiveTime = 0.0;
            return true;
        }

        const bool hasCurrentState =
            (m_CurrentStateIndex >= 0 && static_cast<size_t>(m_CurrentStateIndex) < m_Program->States.size());
        const auto* curState = hasCurrentState ? &m_Program->States[static_cast<size_t>(m_CurrentStateIndex)] : nullptr;

        // Resolve DatabaseHash16 to switch active PoseSearchDatabase on simulated proxies when server Chooser switches.
        if (state.DatabaseHash16 != 0u) {
            const PoseSearchDatabase* activeDb = m_ActivePoseDatabaseOverride
                ? m_ActivePoseDatabaseOverride.get()
                : (curState ? curState->PoseDatabase.get() : nullptr);
            if (!activeDb || HashPoseSearchDatabaseName16(activeDb->GetName()) != state.DatabaseHash16) {
                std::shared_ptr<const PoseSearchDatabase> matchedDb;
                if (curState && curState->PoseDatabase &&
                    HashPoseSearchDatabaseName16(curState->PoseDatabase->GetName()) == state.DatabaseHash16) {
                    ClearActivePoseSearchDatabase();
                } else {
                    for (const auto& cNode : m_Program->ChooserNodes) {
                        for (const auto& db : cNode.BoundDatabases) {
                            if (db && HashPoseSearchDatabaseName16(db->GetName()) == state.DatabaseHash16) {
                                matchedDb = db;
                                break;
                            }
                        }
                        if (matchedDb) break;
                    }
                    if (matchedDb) {
                        SetActivePoseSearchDatabase(matchedDb);
                    }
                }
            }
        }

        const std::vector<int32_t>* clipMap = m_ActivePoseDatabaseOverride
            ? (m_ActivePoseDbPrebuiltMapPtr ? m_ActivePoseDbPrebuiltMapPtr : &m_ActivePoseDbOverrideClipMap)
            : (curState ? &curState->PoseDbClipToProgramClip : nullptr);

        const float catchUp = std::isfinite(estimatedRttHalfSec) ? std::max(0.0f, estimatedRttHalfSec) : 0.0f;
        double targetTime = static_cast<double>(state.QuantizedTimeMs) * 0.001 + static_cast<double>(catchUp);
        const bool isBS = state.IsBlendSpace();
        const int32_t dbClip = static_cast<int32_t>(state.ClipIndex);
        int32_t progClip = -1;
        double clipDur = 0.0;

        if (!isBS) {
            if (!clipMap || state.ClipIndex >= clipMap->size()) return false;
            progClip = (*clipMap)[state.ClipIndex];
            if (progClip < 0 || static_cast<size_t>(progClip) >= m_Program->Clips.size()) return false;
            if (const auto& c = m_Program->Clips[static_cast<size_t>(progClip)].Clip) {
                clipDur = static_cast<double>(std::max(0.0f, c->GetDuration()));
            }
        }
        if (clipDur > 1e-4) {
            if (state.IsLoop()) {
                targetTime = std::fmod(targetTime, clipDur);
                if (targetTime < 0.0) targetTime += clipDur;
            } else {
                targetTime = std::clamp(targetTime, 0.0, clipDur);
            }
        }

        bool prevMirrored = false;
        bool prevBS = false;
        float prevPX = 0.0f, prevPY = 0.0f;
        if (const auto* top = m_MotionMatchBlendStack.GetTopLayer()) {
            prevMirrored = top->Mirrored;
            prevBS = top->IsBlendSpace;
            prevPX = top->ParamX;
            prevPY = top->ParamY;
        }
        const bool clipChanged = (dbClip != m_MotionMatchActiveDbClip) ||
                                 (state.IsMirrored() != prevMirrored) ||
                                 (isBS != prevBS) ||
                                 m_MotionMatchDatabaseChanged;
        m_MotionMatchDatabaseChanged = false;
        double timeDrift = std::abs(targetTime - m_MotionMatchActiveTime);
        if (!clipChanged && state.IsLoop() && clipDur > 1e-4) {
            timeDrift = std::min(timeDrift, clipDur - timeDrift);
        }

        if (clipChanged || timeDrift > 0.12) {
            const float blendSec = static_cast<float>(state.BlendDurationMs) * 0.001f;
            bool overflowed = false;
            if (isBS) {
                m_MotionMatchBlendStack.PushBlendSpaceLayer(
                    dbClip, blendParamX, blendParamY, targetTime, blendSec, state.IsLoop(), state.IsMirrored(),
                    kPoseEntryFlagBlendSpace | (state.IsLoop() ? kPoseEntryFlagLooping : 0u), overflowed);
            } else {
                m_MotionMatchBlendStack.PushLayer(
                    dbClip, progClip, targetTime, blendSec, state.IsLoop(), state.IsMirrored(),
                    (state.IsLoop() ? kPoseEntryFlagLooping : 0u) | (state.IsMirrored() ? kPoseEntryFlagMirrored : 0u),
                    overflowed);
            }
            m_MotionMatchActiveDbClip = dbClip;
            m_MotionMatchActiveTime = targetTime;
            m_MotionMatchActiveClipLoop = state.IsLoop();
            m_LastMotionMatchCostBreakdown.ActiveLayerCount = m_MotionMatchBlendStack.GetActiveLayerCount();
            for (auto& ch : m_BaseSourceCursors.ChannelCursors) {
                std::fill(ch.begin(), ch.end(), ChannelKeyCursor{});
            }
            for (auto& cu : m_BaseSourceCursors.CurveCursors) {
                std::fill(cu.begin(), cu.end(), CurveKeyCursor{});
            }
        } else if (isBS && (std::abs(blendParamX - prevPX) > 1e-3f || std::abs(blendParamY - prevPY) > 1e-3f)) {
            if (auto* top = m_MotionMatchBlendStack.GetTopLayerMutable()) {
                top->ParamX = blendParamX;
                top->ParamY = blendParamY;
            }
        }
        return true;
    }

    bool AnimatorInstanceState::PushSynchronizedInteractionClip(std::string_view clipRef,
                                                                float sharedTimeSeconds,
                                                                float blendSeconds,
                                                                bool loop) {
        if (!m_Program || clipRef.empty()) return false;

        auto normLower = [](std::string_view s) {
            std::string out(s);
            for (char& c : out) {
                if (c == '\\') c = '/';
                else if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            }
            return out;
        };

        const std::string targetNorm = normLower(clipRef);
        const size_t slashPos = targetNorm.find_last_of('/');
        const std::string_view targetBase = (slashPos == std::string::npos)
            ? std::string_view(targetNorm)
            : std::string_view(targetNorm).substr(slashPos + 1u);

        int32_t matchedIdx = -1;
        for (size_t i = 0; i < m_Program->Clips.size(); ++i) {
            const auto& entry = m_Program->Clips[i];
            if (!entry.Clip) continue;
            if (entry.Reference == clipRef || entry.Clip->GetName() == clipRef) {
                matchedIdx = static_cast<int32_t>(i);
                break;
            }
            const std::string refNorm = normLower(entry.Reference);
            const std::string nameNorm = normLower(entry.Clip->GetName());
            if (refNorm == targetNorm || nameNorm == targetNorm) {
                matchedIdx = static_cast<int32_t>(i);
                break;
            }
            if (!refNorm.empty() && refNorm.size() > targetNorm.size() &&
                refNorm.ends_with(targetNorm) && refNorm[refNorm.size() - targetNorm.size() - 1u] == '/') {
                matchedIdx = static_cast<int32_t>(i);
                break;
            }
            const size_t rSlash = refNorm.find_last_of('/');
            const std::string_view refBase = (rSlash == std::string::npos)
                ? std::string_view(refNorm)
                : std::string_view(refNorm).substr(rSlash + 1u);
            if (!targetBase.empty() && refBase == targetBase) {
                matchedIdx = static_cast<int32_t>(i);
                break;
            }
        }
        if (matchedIdx < 0) return false;

        const auto& clip = m_Program->Clips[static_cast<size_t>(matchedIdx)].Clip;
        const float dur = clip ? std::max(0.0f, clip->GetDuration()) : 0.0f;
        double targetTime = std::max(0.0, static_cast<double>(sharedTimeSeconds));
        if (dur > 1e-4f) {
            if (loop) {
                targetTime = std::fmod(targetTime, static_cast<double>(dur));
                if (targetTime < 0.0) targetTime += static_cast<double>(dur);
            } else {
                targetTime = std::min(targetTime, static_cast<double>(dur));
            }
        }
        const float clampedBlend = std::max(0.0f, std::isfinite(blendSeconds) ? blendSeconds : 0.15f);
        bool overflowed = false;
        m_MotionMatchBlendStack.PushLayer(
            matchedIdx, matchedIdx, targetTime, clampedBlend, loop, false,
            loop ? kPoseEntryFlagLooping : 0u, overflowed);
        m_MotionMatchActiveDbClip = matchedIdx;
        m_MotionMatchActiveTime = targetTime;
        m_MotionMatchActiveClipLoop = loop;
        m_LastMotionMatchCostBreakdown.ActiveLayerCount = m_MotionMatchBlendStack.GetActiveLayerCount();
        for (auto& ch : m_BaseSourceCursors.ChannelCursors) {
            std::fill(ch.begin(), ch.end(), ChannelKeyCursor{});
        }
        for (auto& cu : m_BaseSourceCursors.CurveCursors) {
            std::fill(cu.begin(), cu.end(), CurveKeyCursor{});
        }
        return true;
    }

    float AnimatorInstanceState::ComputePredictedRootMotionYaw(float lookAheadSeconds) const noexcept {
        if (!m_Program || !std::isfinite(lookAheadSeconds) || lookAheadSeconds <= 1e-4f) {
            return 0.0f;
        }

        int32_t clipIdx = -1;
        double startTime = 0.0;
        bool loop = false;
        bool mirrored = false;
        float speed = 1.0f;

        if (const auto* top = m_MotionMatchBlendStack.GetTopLayer()) {
            if (!top->IsBlendSpace && top->ProgramClipIndex >= 0) {
                clipIdx = top->ProgramClipIndex;
                startTime = top->Time;
                loop = top->Loop;
                mirrored = top->Mirrored;
                speed = std::max(0.0f, top->Speed);
            }
        } else if (m_LastRootMotionStep.Valid && m_LastRootMotionStep.ClipIndex >= 0) {
            clipIdx = m_LastRootMotionStep.ClipIndex;
            startTime = m_LastRootMotionStep.StartTime + m_LastRootMotionStep.AdvanceTime;
            loop = m_LastRootMotionStep.Loop;
        } else if (m_CurrentStateIndex >= 0 && static_cast<size_t>(m_CurrentStateIndex) < m_Program->States.size()) {
            const auto& st = m_Program->States[static_cast<size_t>(m_CurrentStateIndex)];
            clipIdx = GetStateDominantClipIndex(m_CurrentStateIndex, true);
            startTime = m_CurrentTime;
            loop = st.Loop;
            speed = std::max(0.0f, st.SpeedMultiplier);
        }

        if (clipIdx < 0 || static_cast<size_t>(clipIdx) >= m_Program->Clips.size() || speed <= 1e-5f) {
            return 0.0f;
        }
        const auto& entry = m_Program->Clips[static_cast<size_t>(clipIdx)];
        if (!entry.Clip || entry.LocomotionBoneIndex < 0 ||
            static_cast<size_t>(entry.LocomotionBoneIndex) >= entry.BoneToChannel.size()) {
            return 0.0f;
        }
        const auto& rm = entry.Clip->GetRootMotion();
        if (rm.Mode == RootMotionMode::None || !rm.ExtractYaw) {
            return 0.0f;
        }
        const int chIdx = entry.BoneToChannel[static_cast<size_t>(entry.LocomotionBoneIndex)];
        if (chIdx < 0 || static_cast<size_t>(chIdx) >= entry.Clip->GetChannels().size()) {
            return 0.0f;
        }
        const float dur = entry.Clip->GetDuration();
        if (!std::isfinite(dur) || dur <= 1e-4f) {
            return 0.0f;
        }

        const double horizon = std::min<double>(
            static_cast<double>(lookAheadSeconds) * static_cast<double>(speed),
            static_cast<double>(dur) * 0.9);
        if (horizon <= 1e-4) {
            return 0.0f;
        }

        const glm::quat parentRot = entry.LocomotionParentBindRot;
        auto sampleYawAt = [&](double t) -> float {
            double wt = t;
            if (loop) {
                wt = std::fmod(wt, static_cast<double>(dur));
                if (wt < 0.0) wt += static_cast<double>(dur);
            } else {
                wt = std::clamp(wt, 0.0, static_cast<double>(dur));
            }
            const BoneTransform xf = entry.Clip->EvaluateChannelTransform(
                static_cast<size_t>(chIdx), static_cast<float>(wt), entry.LocomotionBindTransform);
            return Detail::ExtractRelativeYawY(parentRot * xf.Rotation,
                                               parentRot * entry.LocomotionBindTransform.Rotation);
        };

        const int steps = std::clamp(static_cast<int>(std::ceil(horizon / 0.1)), 1, 8);
        const double stepDt = horizon / static_cast<double>(steps);
        double totalYaw = 0.0;
        double prevT = startTime;
        float prevYaw = sampleYawAt(prevT);
        for (int s = 1; s <= steps; ++s) {
            const double curT = startTime + stepDt * static_cast<double>(s);
            const float curYaw = sampleYawAt(curT);
            float dYaw = Detail::WrapAnglePi(curYaw - prevYaw);
            if (!loop && curT > static_cast<double>(dur)) {
                break;
            }
            if (loop) {
                const double prevMod = std::fmod(std::max(0.0, prevT), static_cast<double>(dur));
                const double curMod = std::fmod(std::max(0.0, curT), static_cast<double>(dur));
                if (curMod < prevMod) {
                    const float endYaw = sampleYawAt(static_cast<double>(dur));
                    const float startYaw = sampleYawAt(0.0);
                    dYaw = Detail::WrapAnglePi(endYaw - prevYaw) + Detail::WrapAnglePi(curYaw - startYaw);
                }
            }
            totalYaw += static_cast<double>(dYaw);
            prevT = curT;
            prevYaw = curYaw;
        }
        if (mirrored) {
            totalYaw = -totalYaw;
        }
        return std::isfinite(totalYaw) ? static_cast<float>(totalYaw) : 0.0f;
    }

} // namespace Kite
