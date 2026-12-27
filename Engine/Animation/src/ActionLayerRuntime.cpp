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
#include <Kite/MemoryTelemetry.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace Kite {
    using namespace Kite::Detail;

    void AnimatorInstanceState::Initialize(std::shared_ptr<const CompiledControllerProgram> program) {
        m_Program = std::move(program);
        m_Generation = 1;
        m_NextPlaybackId = 1;

        m_FloatValues.clear();
        m_SmoothedFloatValues.clear();
        m_PrevFloatValues.clear();
        m_PrevSmoothedFloatValues.clear();
        m_HasPrevFloatSnapshot = false;
        m_IntValues.clear();
        m_BoolValues.clear();
        m_TriggerFlags.clear();
        m_LayerStates.clear();
        m_LinkedSlotStates.clear();
        m_RuntimeRetargetStates.clear();
        m_RigGraphSpringStates.clear();
        m_CommittedEvents.clear();
        m_EventsOverflowed = false;
        m_CommittedNotifyStateEvents.clear();
        m_PendingNotifyStateEvents.clear();
        m_RootMotionDelta = {};
        m_LastRootMotionStep = {};
        m_LastRootMotionClip.reset();
        m_LastRootMotionLocChannel = -1;
        m_AdditiveScaleClampWarning = false;

        if (!m_Program || !m_Program->Rig) {
            m_CurrentStateIndex = -1;
            m_FinalCurves.clear();
            m_PrevEvaluatedCurves.clear();
            m_InterruptedBaseCurves.clear();
            m_GlobalMatrices.clear();
            m_SkinningMatrices.clear();
            return;
        }

        m_FloatValues.assign(m_Program->FloatCount, 0.0f);
        m_SmoothedFloatValues.assign(m_Program->FloatCount, 0.0f);
        m_PrevFloatValues.assign(m_Program->FloatCount, 0.0f);
        m_PrevSmoothedFloatValues.assign(m_Program->FloatCount, 0.0f);
        m_HasPrevFloatSnapshot = false;
        m_IntValues.assign(m_Program->IntCount, 0);
        m_BoolValues.assign(m_Program->BoolCount, 0);
        m_TriggerFlags.assign(m_Program->TriggerCount, 0);

        const size_t boneCount = m_Program->Rig->GetBoneCount();
        const size_t curveCount = m_Program->CurveNames.size();
        const size_t maxCh = m_Program->MaxClipChannels;
        const size_t maxCu = m_Program->MaxClipCurves;

        m_InterruptedBasePose.Resize(boneCount);
        m_InterruptedBaseCurves.assign(curveCount, 0.0f);
        m_FinalLocalPose.Resize(boneCount);
        m_FinalCurves.assign(curveCount, 0.0f);
        m_PrevEvaluatedPose.Resize(boneCount);
        m_PrevEvaluatedPose.InitFromSkeletonBindPose(*m_Program->Rig);
        m_PrevEvaluatedCurves.assign(curveCount, 0.0f);
        m_LastEvalDt = 0.0f;

        m_GlobalMatrices.assign(boneCount, glm::mat4(1.0f));
        m_SkinningMatrices.assign(boneCount, glm::mat4(1.0f));
        m_CommittedEvents.reserve(MaxQueuedEventsPerTick);
        m_CommittedNotifyStateEvents.clear();
        m_PendingNotifyStateEvents.clear();

        auto initInertializer = [&](InertializerState& in) {
            in.Active = false;
            in.Elapsed = 0.0f;
            in.Duration = 0.2f;
            in.TransX0.assign(boneCount, glm::vec3(0.0f));
            in.TransV0.assign(boneCount, glm::vec3(0.0f));
            in.RotX0.assign(boneCount, glm::vec3(0.0f));
            in.RotV0.assign(boneCount, glm::vec3(0.0f));
            in.ScaleX0.assign(boneCount, glm::vec3(0.0f));
            in.ScaleV0.assign(boneCount, glm::vec3(0.0f));
            in.CurveX0.assign(curveCount, 0.0f);
            in.CurveV0.assign(curveCount, 0.0f);
        };
        initInertializer(m_Inertializer);
        m_DeadBlend.Allocate(boneCount, curveCount);
        m_DeadBlend.DecayRate = m_DeadBlendDecayRate;
        {
            float maxBindTrans = 0.0f;
            for (const auto& bt : m_Program->BindPoseTransforms) {
                maxBindTrans = std::max(maxBindTrans, glm::length(bt.Translation));
            }
            m_DeadBlendMaxTransVel = (maxBindTrans > 10.0f) ? 800.0f : 8.0f;
        }

        auto initCursorBank = [&](StateCursorBank& bank) {
            for (size_t s = 0; s < bank.ChannelCursors.size(); ++s) {
                bank.ChannelCursors[s].assign(maxCh, ChannelKeyCursor{});
                bank.CurveCursors[s].assign(maxCu, CurveKeyCursor{});
            }
        };
        initCursorBank(m_BaseSourceCursors);
        initCursorBank(m_BaseTargetCursors);

        const size_t slotCount = m_Program->Layers.size() + (m_Program->HasImplicitActionSlot ? 1 : 0);
        m_LayerStates.resize(slotCount);
        for (auto& slot : m_LayerStates) {
            slot.ContinuousChannelCursors.assign(maxCh, ChannelKeyCursor{});
            slot.ContinuousCurveCursors.assign(maxCu, CurveKeyCursor{});
            slot.ActionChannelCursors.assign(maxCh, ChannelKeyCursor{});
            slot.ActionCurveCursors.assign(maxCu, CurveKeyCursor{});
            slot.Action.InterruptedPose.Resize(boneCount);
            initInertializer(slot.Action.ActionInertializer);
        }

        m_RuntimeRetargetStates.resize(m_Program->RuntimeRetargetNodes.size());
        for (size_t rtIdx = 0; rtIdx < m_RuntimeRetargetStates.size(); ++rtIdx) {
            const auto& rtNode = m_Program->RuntimeRetargetNodes[rtIdx];
            auto& rtState = m_RuntimeRetargetStates[rtIdx];
            rtState.ClipTime = 0.0;
            rtState.HasExternalSourcePose = false;
            if (rtNode.Table && rtNode.Table->GetSourceRig()) {
                const size_t srcBones = rtNode.Table->GetSourceRig()->GetBoneCount();
                rtState.SourceCursors.assign(srcBones, ChannelKeyCursor{});
                rtState.ExternalSourcePose.Resize(srcBones);
            }
        }
        m_RigGraphSpringStates.resize(m_Program->RigGraphs.size());
        for (size_t rgIdx = 0; rgIdx < m_Program->RigGraphs.size(); ++rgIdx) {
            const uint32_t springCount = m_Program->RigGraphs[rgIdx] ? m_Program->RigGraphs[rgIdx]->SpringSlotCount : 0u;
            m_RigGraphSpringStates[rgIdx].assign(springCount, RigGraphScratch::SpringBoneState{});
        }
        InitMontageSlots();

        const size_t linkedCount = m_Program->LinkedLayerSlots.size();
        m_LinkedSlotStates.resize(linkedCount);
        for (size_t li = 0; li < linkedCount; ++li) {
            auto& lSlot = m_LinkedSlotStates[li];
            lSlot.Active = false;
            lSlot.FadingOut = false;
            lSlot.SlotName = m_Program->LinkedLayerSlots[li].SlotName;
            lSlot.SubProgram.reset();
            lSlot.BlendOutDuration = 0.0f;
            lSlot.FadeOutElapsed = 0.0f;
            initInertializer(lSlot.SwapInertializer);
            lSlot.LastCompositedPose.Resize(boneCount);
            lSlot.LastCompositedPose.InitFromSkeletonBindPose(*m_Program->Rig);
            lSlot.LastCompositedCurves.assign(curveCount, 0.0f);
        }

        for (const auto& param : m_Program->Parameters) {
            switch (param.Type) {
                case AnimatorParameterType::Float: {
                    const float defVal = (param.Default.index() == 0) ? std::get<float>(param.Default) : 0.0f;
                    m_FloatValues[param.TypedSlotIndex] = defVal;
                    m_SmoothedFloatValues[param.TypedSlotIndex] = defVal;
                    break;
                }
                case AnimatorParameterType::Int:
                    m_IntValues[param.TypedSlotIndex] = (param.Default.index() == 1) ? std::get<int32_t>(param.Default) : 0;
                    break;
                case AnimatorParameterType::Bool:
                    m_BoolValues[param.TypedSlotIndex] = (param.Default.index() == 2 && std::get<bool>(param.Default)) ? 1 : 0;
                    break;
                case AnimatorParameterType::Trigger:
                    m_TriggerFlags[param.TypedSlotIndex] = 0;
                    break;
            }
        }

        Reset(false);
        EvaluateCurrentPose();
    }

    void AnimatorInstanceState::Reset(bool bumpGeneration) {
        if (bumpGeneration) {
            ++m_Generation;
        }
        if (!m_Program) return;

        // Reset clears transient playback state (clocks, triggers, transitions, actions, queues)
        // while preserving authored/scene parameter values and snapping smoothed floats to match.
        m_SmoothedFloatValues = m_FloatValues;
        m_PrevFloatValues = m_FloatValues;
        m_PrevSmoothedFloatValues = m_SmoothedFloatValues;
        m_HasPrevFloatSnapshot = false;
        std::fill(m_TriggerFlags.begin(), m_TriggerFlags.end(), uint8_t(0));

        m_CurrentStateIndex = m_Program->EntryStateIndex;
        m_CurrentPhase = 0.0;
        m_CurrentTime = 0.0;
        m_GraphTime = 0.0;
        m_BasePlaybackId = ++m_NextPlaybackId;
        m_BaseEmitZeroPending = true;

        m_IsTransitioning = false;
        m_TargetStateIndex = -1;
        m_TargetPhase = 0.0;
        m_TargetTime = 0.0;
        m_TargetEmitZeroPending = false;
        m_TransitionDuration = 0.0f;
        m_TransitionElapsed = 0.0f;
        m_ActiveTransitionPriority = -2147483647;
        m_InterruptedFadeActive = false;
        m_Inertializer.Active = false;
        m_Inertializer.Elapsed = 0.0f;
        std::fill(m_InterruptedBaseCurves.begin(), m_InterruptedBaseCurves.end(), 0.0f);
        std::fill(m_FinalCurves.begin(), m_FinalCurves.end(), 0.0f);
        std::fill(m_PrevEvaluatedCurves.begin(), m_PrevEvaluatedCurves.end(), 0.0f);
        if (m_Program->Rig) {
            m_PrevEvaluatedPose.InitFromSkeletonBindPose(*m_Program->Rig);
        }
        m_LastEvalDt = 0.0f;
        m_LastActiveOpCount = 0;
        m_LastPrunedOpCount = 0;

        auto resetCursorBank = [](StateCursorBank& bank) {
            for (auto& ch : bank.ChannelCursors) std::fill(ch.begin(), ch.end(), ChannelKeyCursor{});
            for (auto& cu : bank.CurveCursors) std::fill(cu.begin(), cu.end(), CurveKeyCursor{});
        };
        resetCursorBank(m_BaseSourceCursors);
        resetCursorBank(m_BaseTargetCursors);

        for (auto& slot : m_LayerStates) {
            slot.ContinuousTime = 0.0;
            slot.ContinuousPlaybackId = ++m_NextPlaybackId;
            slot.ContinuousEmitZeroPending = true;
            std::fill(slot.ContinuousChannelCursors.begin(), slot.ContinuousChannelCursors.end(), ChannelKeyCursor{});
            std::fill(slot.ContinuousCurveCursors.begin(), slot.ContinuousCurveCursors.end(), CurveKeyCursor{});
            slot.Action.Active = false;
            slot.Action.FadingOut = false;
            slot.Action.ActionIndex = -1;
            slot.Action.Handle = 0;
            slot.Action.HasInterruptedPose = false;
            slot.Action.ActionInertializer.Active = false;
            slot.Action.ActionInertializer.Elapsed = 0.0f;
            std::fill(slot.ActionChannelCursors.begin(), slot.ActionChannelCursors.end(), ChannelKeyCursor{});
            std::fill(slot.ActionCurveCursors.begin(), slot.ActionCurveCursors.end(), CurveKeyCursor{});
        }

        for (auto& rtState : m_RuntimeRetargetStates) {
            rtState.ClipTime = 0.0;
            rtState.HasExternalSourcePose = false;
            std::fill(rtState.SourceCursors.begin(), rtState.SourceCursors.end(), ChannelKeyCursor{});
        }
        for (auto& springVec : m_RigGraphSpringStates) {
            std::fill(springVec.begin(), springVec.end(), RigGraphScratch::SpringBoneState{});
        }

        m_MotionMatchQuery = PoseSearchQuery{};
        m_HasMotionMatchQuery = false;
        m_MotionMatchActiveDbClip = -1;
        m_MotionMatchActiveTime = 0.0;
        m_MotionMatchSearchAccum = 0.0f;
        m_MotionMatchCooldown = 0.0f;
        m_MotionMatchActiveClipLoop = true;
        m_LastMotionMatchResult = PoseSearchResult{};
        m_MotionMatchJumpCount = 0;
        m_MotionMatchSearchCount = 0;
        m_MotionMatchBlendStack.Reset();
        m_DeadBlend.Reset();
        m_LastMotionMatchCostBreakdown = PoseSearchCostBreakdown{};
        m_ActivePoseDatabaseOverride.reset();
        m_ActivePoseDbOverrideClipMap.clear();
        m_MotionMatchDatabaseChanged = false;
        m_MMCurrentPlayRate = 1.0f;
        m_MMActiveClipSpeed = 0.0f;
        m_MMGroundSpeed = 0.0f;
        m_MMHasGroundSpeed = false;
        m_MMBlendProfileBoneScales.clear();
        m_MMHasBlendProfile = false;
        m_MMBlendProfileMaxScale = 1.0f;
        m_MotionMatchBlendStack.SetMaxProfileTimeScale(1.0f);
        m_MMDistanceMatchMode = DistanceMatchMode::None;
        m_MMDistanceMatchValue = 0.0f;
        m_MMDistanceMatchCurveName = { 'D','i','s','t','a','n','c','e','\0' };
        m_MMDistanceMatchMinRate = 0.25f;
        m_MMDistanceMatchMaxRate = 2.5f;
        m_MMLastStepDistanceMatched = false;
        m_MMOverrideEventTagHash = 0u;
        m_MMOverrideEventCostBias = 0.0f;
        m_MMOverrideRequireEventTag = false;
        m_MMOverrideBranchInOnly = false;
        m_MMOverrideBranchInCostBias = 0.0f;
        if (m_MMDebugRecorder) {
            m_MMDebugRecorder->Clear();
        }
        m_MMDebugFrameCounter = 0u;

        m_ActorWorldPos = glm::vec3(0.0f);
        m_ActorWorldFwdXZ = glm::vec2(0.0f, 1.0f);
        m_HasActorWorldTransform = false;
        if (m_Program && m_Program->Rig && !m_Program->PoseHistoryNodes.empty()) {
            const auto& hNode = m_Program->PoseHistoryNodes.front();
            m_PoseHistory.Configure(*m_Program->Rig, hNode.TrackedBones,
                                    hNode.MaxHistorySeconds, hNode.SampleRateHz);
        } else {
            m_PoseHistory.Reset();
        }

        m_CommittedEvents.clear();
        m_EventsOverflowed = false;
        m_CommittedNotifyStateEvents.clear();
        m_PendingNotifyStateEvents.clear();
        m_RootMotionDelta = {};
        m_LastRootMotionStep = {};
        m_LastRootMotionClip.reset();
        m_LastRootMotionLocChannel = -1;
        m_AdditiveScaleClampWarning = false;
        ResetMontageSlots();
        for (auto& lSlot : m_LinkedSlotStates) {
            lSlot.SwapInertializer.Active = false;
            lSlot.SwapInertializer.Elapsed = 0.0f;
            lSlot.FadingOut = false;
            lSlot.FadeOutElapsed = 0.0f;
            if (lSlot.SubState) {
                lSlot.SubState->Reset(bumpGeneration);
            }
        }
    }

    AnimatorInstanceState AnimatorInstanceState::CloneLightweight() const {
        AnimatorInstanceState copy;
        copy.Initialize(m_Program);
        if (!m_Program) return copy;

        // Share compiled program; copy only runtime values & cursors (never pending triggers/events).
        copy.m_FloatValues = m_FloatValues;
        copy.m_SmoothedFloatValues = m_SmoothedFloatValues;
        copy.m_PrevFloatValues = m_PrevFloatValues;
        copy.m_PrevSmoothedFloatValues = m_PrevSmoothedFloatValues;
        copy.m_HasPrevFloatSnapshot = m_HasPrevFloatSnapshot;
        copy.m_IntValues = m_IntValues;
        copy.m_BoolValues = m_BoolValues;
        std::fill(copy.m_TriggerFlags.begin(), copy.m_TriggerFlags.end(), uint8_t(0));

        copy.m_CurrentStateIndex = m_CurrentStateIndex;
        copy.m_CurrentPhase = m_CurrentPhase;
        copy.m_CurrentTime = m_CurrentTime;
        copy.m_BaseEmitZeroPending = m_BaseEmitZeroPending;
        copy.m_IsTransitioning = m_IsTransitioning;
        copy.m_TargetStateIndex = m_TargetStateIndex;
        copy.m_TargetPhase = m_TargetPhase;
        copy.m_TargetTime = m_TargetTime;
        copy.m_TargetEmitZeroPending = m_TargetEmitZeroPending;
        copy.m_TransitionDuration = m_TransitionDuration;
        copy.m_TransitionElapsed = m_TransitionElapsed;
        copy.m_ActiveTransitionPriority = m_ActiveTransitionPriority;
        copy.m_InterruptedFadeActive = m_InterruptedFadeActive;
        if (m_InterruptedFadeActive) {
            copy.m_InterruptedBasePose = m_InterruptedBasePose;
            copy.m_InterruptedBaseCurves = m_InterruptedBaseCurves;
        }
        copy.m_Inertializer = m_Inertializer;
        copy.m_MotionMatchBlendMode = m_MotionMatchBlendMode;
        copy.m_DeadBlendDecayRate = m_DeadBlendDecayRate;
        copy.m_DeadBlendMaxTransVel = m_DeadBlendMaxTransVel;
        copy.m_DeadBlend = m_DeadBlend;
        copy.m_MMDistanceMatchMode = m_MMDistanceMatchMode;
        copy.m_MMDistanceMatchValue = m_MMDistanceMatchValue;
        copy.m_MMDistanceMatchCurveName = m_MMDistanceMatchCurveName;
        copy.m_MMDistanceMatchMinRate = m_MMDistanceMatchMinRate;
        copy.m_MMDistanceMatchMaxRate = m_MMDistanceMatchMaxRate;
        copy.m_MMLastStepDistanceMatched = m_MMLastStepDistanceMatched;

        for (size_t i = 0; i < copy.m_LayerStates.size() && i < m_LayerStates.size(); ++i) {
            copy.m_LayerStates[i].ContinuousTime = m_LayerStates[i].ContinuousTime;
            copy.m_LayerStates[i].ContinuousEmitZeroPending = m_LayerStates[i].ContinuousEmitZeroPending;
        }
        for (size_t i = 0; i < copy.m_LinkedSlotStates.size() && i < m_LinkedSlotStates.size(); ++i) {
            if (m_LinkedSlotStates[i].Active && m_LinkedSlotStates[i].SubProgram) {
                copy.m_LinkedSlotStates[i] = m_LinkedSlotStates[i];
            }
        }
        copy.EvaluateCurrentPose();
        return copy;
    }

    void AnimatorInstanceState::SetFloat(const std::string& nameOrId, float value) {
        if (!m_Program || !std::isfinite(value)) return;
        const int32_t idx = m_Program->FindParameterIndex(nameOrId);
        if (idx < 0) return;
        const auto& param = m_Program->Parameters[static_cast<size_t>(idx)];
        if (param.Type != AnimatorParameterType::Float) return;
        m_FloatValues[param.TypedSlotIndex] = value;
        if (param.DampingSeconds <= 0.0f) {
            m_SmoothedFloatValues[param.TypedSlotIndex] = value;
        }
    }

    float AnimatorInstanceState::GetFloat(const std::string& nameOrId, float defaultVal) const {
        if (!m_Program) return defaultVal;
        const int32_t idx = m_Program->FindParameterIndex(nameOrId);
        if (idx < 0) return defaultVal;
        const auto& param = m_Program->Parameters[static_cast<size_t>(idx)];
        if (param.Type != AnimatorParameterType::Float) return defaultVal;
        return m_FloatValues[param.TypedSlotIndex];
    }

    float AnimatorInstanceState::GetSmoothedFloat(int32_t paramIndex, float defaultVal) const {
        if (!m_Program || paramIndex < 0 || static_cast<size_t>(paramIndex) >= m_Program->Parameters.size()) {
            return defaultVal;
        }
        const auto& param = m_Program->Parameters[static_cast<size_t>(paramIndex)];
        if (param.Type != AnimatorParameterType::Float) return defaultVal;
        return m_SmoothedFloatValues[param.TypedSlotIndex];
    }

    float AnimatorInstanceState::GetRawFloat(int32_t paramIndex, float defaultVal) const {
        if (!m_Program || paramIndex < 0 || static_cast<size_t>(paramIndex) >= m_Program->Parameters.size()) {
            return defaultVal;
        }
        const auto& param = m_Program->Parameters[static_cast<size_t>(paramIndex)];
        if (param.Type != AnimatorParameterType::Float) return defaultVal;
        return m_FloatValues[param.TypedSlotIndex];
    }

    void AnimatorInstanceState::SetInt(const std::string& nameOrId, int32_t value) {
        if (!m_Program) return;
        const int32_t idx = m_Program->FindParameterIndex(nameOrId);
        if (idx < 0) return;
        const auto& param = m_Program->Parameters[static_cast<size_t>(idx)];
        if (param.Type != AnimatorParameterType::Int) return;
        m_IntValues[param.TypedSlotIndex] = value;
    }

    int32_t AnimatorInstanceState::GetInt(const std::string& nameOrId, int32_t defaultVal) const {
        if (!m_Program) return defaultVal;
        const int32_t idx = m_Program->FindParameterIndex(nameOrId);
        if (idx < 0) return defaultVal;
        const auto& param = m_Program->Parameters[static_cast<size_t>(idx)];
        if (param.Type != AnimatorParameterType::Int) return defaultVal;
        return m_IntValues[param.TypedSlotIndex];
    }

    void AnimatorInstanceState::SetBool(const std::string& nameOrId, bool value) {
        if (!m_Program) return;
        const int32_t idx = m_Program->FindParameterIndex(nameOrId);
        if (idx < 0) return;
        const auto& param = m_Program->Parameters[static_cast<size_t>(idx)];
        if (param.Type != AnimatorParameterType::Bool) return;
        m_BoolValues[param.TypedSlotIndex] = value ? 1 : 0;
    }

    bool AnimatorInstanceState::GetBool(const std::string& nameOrId, bool defaultVal) const {
        if (!m_Program) return defaultVal;
        const int32_t idx = m_Program->FindParameterIndex(nameOrId);
        if (idx < 0) return defaultVal;
        const auto& param = m_Program->Parameters[static_cast<size_t>(idx)];
        if (param.Type != AnimatorParameterType::Bool) return defaultVal;
        return m_BoolValues[param.TypedSlotIndex] != 0;
    }

    void AnimatorInstanceState::SetTrigger(const std::string& nameOrId) {
        if (!m_Program) return;
        const int32_t idx = m_Program->FindParameterIndex(nameOrId);
        if (idx < 0) return;
        const auto& param = m_Program->Parameters[static_cast<size_t>(idx)];
        if (param.Type != AnimatorParameterType::Trigger) return;
        m_TriggerFlags[param.TypedSlotIndex] = 1;
    }

    bool AnimatorInstanceState::PeekTrigger(const std::string& nameOrId) const {
        if (!m_Program) return false;
        const int32_t idx = m_Program->FindParameterIndex(nameOrId);
        if (idx < 0) return false;
        const auto& param = m_Program->Parameters[static_cast<size_t>(idx)];
        if (param.Type != AnimatorParameterType::Trigger) return false;
        return m_TriggerFlags[param.TypedSlotIndex] != 0;
    }

    bool AnimatorInstanceState::CheckAndConsumeTrigger(const std::string& nameOrId) {
        if (!m_Program) return false;
        const int32_t idx = m_Program->FindParameterIndex(nameOrId);
        if (idx < 0) return false;
        const auto& param = m_Program->Parameters[static_cast<size_t>(idx)];
        if (param.Type != AnimatorParameterType::Trigger) return false;
        if (m_TriggerFlags[param.TypedSlotIndex] == 0) return false;
        m_TriggerFlags[param.TypedSlotIndex] = 0;
        return true;
    }

    const std::string& AnimatorInstanceState::GetCurrentStateName() const {
        static const std::string s_Empty;
        if (!m_Program || m_CurrentStateIndex < 0 || static_cast<size_t>(m_CurrentStateIndex) >= m_Program->States.size()) {
            return s_Empty;
        }
        return m_Program->States[static_cast<size_t>(m_CurrentStateIndex)].Name;
    }

    float AnimatorInstanceState::GetTransitionProgress() const {
        if (!m_IsTransitioning || m_TransitionDuration <= 0.0f) return 1.0f;
        return std::clamp(m_TransitionElapsed / m_TransitionDuration, 0.0f, 1.0f);
    }

    bool AnimatorInstanceState::SetCurrentState(const std::string& stateName, float transitionDuration) {
        if (!m_Program || !std::isfinite(transitionDuration) || transitionDuration < 0.0f) return false;
        const int32_t targetIdx = m_Program->FindStateIndex(stateName);
        if (targetIdx < 0) return false;

        if (transitionDuration <= 0.0f || m_CurrentStateIndex < 0) {
            double entryTime = 0.0;
            double entryPhase = 0.0;
            ComputeStateEntryTimeAndPhase(targetIdx, m_CurrentStateIndex, m_CurrentTime, entryTime, entryPhase);
            m_CurrentStateIndex = targetIdx;
            m_CurrentPhase = entryPhase;
            m_CurrentTime = entryTime;
            m_BasePlaybackId = ++m_NextPlaybackId;
            m_BaseEmitZeroPending = true;
            m_IsTransitioning = false;
            m_TargetStateIndex = -1;
            m_TargetPhase = 0.0;
            m_TargetTime = 0.0;
            m_TransitionDuration = 0.0f;
            m_TransitionElapsed = 0.0f;
            m_InterruptedFadeActive = false;
            m_Inertializer.Active = false;
            m_Inertializer.Elapsed = 0.0f;
            m_ActiveTransitionPriority = -2147483647;
        } else {
            double entryTime = 0.0;
            double entryPhase = 0.0;
            ComputeStateEntryTimeAndPhase(targetIdx, m_CurrentStateIndex, m_CurrentTime, entryTime, entryPhase);
            m_IsTransitioning = true;
            m_TargetStateIndex = targetIdx;
            m_TargetPhase = entryPhase;
            m_TargetTime = entryTime;
            m_TargetPlaybackId = ++m_NextPlaybackId;
            m_TargetEmitZeroPending = true;
            m_TransitionDuration = transitionDuration;
            m_TransitionElapsed = 0.0f;
            m_InterruptedFadeActive = false;
            m_Inertializer.Active = false;
            m_Inertializer.Elapsed = 0.0f;
        }
        return true;
    }

    ActionCommandResult AnimatorInstanceState::TriggerAction(const std::string& nameOrId) {
        ActionCommandResult result;
        if (!m_Program) {
            result.Status = ActionCommandStatus::RejectedInvalidState;
            result.Diagnostic = "Animator instance is not initialized";
            return result;
        }
        const int32_t actionIdx = m_Program->FindActionIndex(nameOrId);
        if (actionIdx < 0) {
            result.Status = ActionCommandStatus::RejectedNotFound;
            result.Diagnostic = "Unknown one-shot action: " + nameOrId;
            return result;
        }
        const auto& action = m_Program->Actions[static_cast<size_t>(actionIdx)];
        if (action.LayerSlot < 0 || static_cast<size_t>(action.LayerSlot) >= m_LayerStates.size()) {
            result.Status = ActionCommandStatus::RejectedInvalidState;
            result.Diagnostic = "Invalid layer slot for action: " + action.Name;
            return result;
        }

        auto& layerState = m_LayerStates[static_cast<size_t>(action.LayerSlot)];
        auto& slot = layerState.Action;
        if (slot.Active && !slot.FadingOut && action.Priority <= slot.Priority) {
            result.Status = ActionCommandStatus::RejectedLowerOrEqualPriority;
            result.InstanceGeneration = m_Generation;
            result.LayerSlot = action.LayerSlot;
            result.Diagnostic = "Active higher-or-equal priority action rejects '" + action.Name + "'";
            return result;
        }

        bool interruptedOld = false;
        if (slot.Active) {
            interruptedOld = true;
            const auto& oldAction = m_Program->Actions[static_cast<size_t>(slot.ActionIndex)];
            const auto& oldClipEntry = m_Program->Clips[static_cast<size_t>(oldAction.ClipIndex)];
            const uint32_t boneCount = static_cast<uint32_t>(m_Program->Rig ? m_Program->Rig->GetBoneCount() : 0);
            const uint32_t curveCount = static_cast<uint32_t>(m_Program->CurveNames.size());

            if (action.FadeMode == TransitionBlendMode::Inertialize && action.FadeInSeconds > 1e-5f && boneCount > 0) {
                static thread_local PoseEvalScratch t_ActionScratch;
                t_ActionScratch.EnsureCapacity(4u, boneCount, curveCount, std::max<size_t>(1u, m_Program->Ops.size()));
                constexpr float kEps = 1e-3f;
                const float oldTime = static_cast<float>(slot.ClipTime);
                const float oldPrevTime = std::max(0.0f, oldTime - kEps);
                const float actualOldDt = oldTime - oldPrevTime;

                auto& regOld0 = t_ActionScratch.Registers[0];
                auto& regOldPrev = t_ActionScratch.Registers[1];
                auto& regNew0 = t_ActionScratch.Registers[2];
                auto& regNewEps = t_ActionScratch.Registers[3];

                SampleClipAndCurves(oldAction.ClipIndex, oldTime, false, nullptr, nullptr,
                                    &regOld0.Pose, regOld0.Curves.empty() ? nullptr : regOld0.Curves.data());
                SampleClipAndCurves(oldAction.ClipIndex, oldPrevTime, false, nullptr, nullptr,
                                    &regOldPrev.Pose, regOldPrev.Curves.empty() ? nullptr : regOldPrev.Curves.data());
                if (slot.ActionInertializer.Active) {
                    const float prevInertTime = std::max(0.0f, slot.ActionInertializer.Elapsed - kEps);
                    float h0 = 0.0f, h1 = 0.0f;
                    EvaluateQuinticKernel(slot.ActionInertializer.Elapsed, slot.ActionInertializer.Duration, h0, h1);
                    float ph0 = 0.0f, ph1 = 0.0f;
                    EvaluateQuinticKernel(prevInertTime, slot.ActionInertializer.Duration, ph0, ph1);
                    for (uint32_t b = 0; b < boneCount; ++b) {
                        regOld0.Pose.Transforms[b].Translation += slot.ActionInertializer.TransX0[b] * h0 + slot.ActionInertializer.TransV0[b] * h1;
                        regOld0.Pose.Transforms[b].Rotation = glm::normalize(QuatExpOffset(slot.ActionInertializer.RotX0[b] * h0 + slot.ActionInertializer.RotV0[b] * h1) * glm::normalize(regOld0.Pose.Transforms[b].Rotation));
                        regOld0.Pose.Transforms[b].Scale = glm::max(regOld0.Pose.Transforms[b].Scale + slot.ActionInertializer.ScaleX0[b] * h0 + slot.ActionInertializer.ScaleV0[b] * h1, glm::vec3(1e-4f));
                        regOldPrev.Pose.Transforms[b].Translation += slot.ActionInertializer.TransX0[b] * ph0 + slot.ActionInertializer.TransV0[b] * ph1;
                        regOldPrev.Pose.Transforms[b].Rotation = glm::normalize(QuatExpOffset(slot.ActionInertializer.RotX0[b] * ph0 + slot.ActionInertializer.RotV0[b] * ph1) * glm::normalize(regOldPrev.Pose.Transforms[b].Rotation));
                        regOldPrev.Pose.Transforms[b].Scale = glm::max(regOldPrev.Pose.Transforms[b].Scale + slot.ActionInertializer.ScaleX0[b] * ph0 + slot.ActionInertializer.ScaleV0[b] * ph1, glm::vec3(1e-4f));
                    }
                    for (uint32_t c = 0; c < curveCount; ++c) {
                        regOld0.Curves[c] += slot.ActionInertializer.CurveX0[c] * h0 + slot.ActionInertializer.CurveV0[c] * h1;
                        regOldPrev.Curves[c] += slot.ActionInertializer.CurveX0[c] * ph0 + slot.ActionInertializer.CurveV0[c] * ph1;
                    }
                }

                SampleClipAndCurves(action.ClipIndex, 0.0f, false, nullptr, nullptr,
                                    &regNew0.Pose, regNew0.Curves.empty() ? nullptr : regNew0.Curves.data());
                SampleClipAndCurves(action.ClipIndex, kEps, false, nullptr, nullptr,
                                    &regNewEps.Pose, regNewEps.Curves.empty() ? nullptr : regNewEps.Curves.data());

                slot.ActionInertializer.Active = true;
                slot.ActionInertializer.Elapsed = 0.0f;
                slot.ActionInertializer.Duration = action.FadeInSeconds;
                const float invOldDt = (actualOldDt > 1e-6f) ? (1.0f / actualOldDt) : 0.0f;
                const float invNewDt = 1.0f / kEps;
                for (uint32_t b = 0; b < boneCount; ++b) {
                    const auto& s0 = regOld0.Pose.Transforms[b];
                    const auto& sp = regOldPrev.Pose.Transforms[b];
                    const auto& d0 = regNew0.Pose.Transforms[b];
                    const auto& de = regNewEps.Pose.Transforms[b];
                    slot.ActionInertializer.TransX0[b] = s0.Translation - d0.Translation;
                    slot.ActionInertializer.TransV0[b] = SanitizeInertialVelocityVec3(
                        slot.ActionInertializer.TransX0[b],
                        (s0.Translation - sp.Translation) * invOldDt - (de.Translation - d0.Translation) * invNewDt,
                        action.FadeInSeconds, 4.0f);
                    slot.ActionInertializer.RotX0[b] = QuatLogDiff(s0.Rotation, d0.Rotation);
                    slot.ActionInertializer.RotV0[b] = SanitizeInertialVelocityVec3(
                        slot.ActionInertializer.RotX0[b],
                        QuatLogDiff(s0.Rotation, sp.Rotation) * invOldDt - QuatLogDiff(de.Rotation, d0.Rotation) * invNewDt,
                        action.FadeInSeconds, 6.0f);
                    slot.ActionInertializer.ScaleX0[b] = s0.Scale - d0.Scale;
                    const glm::vec3 rawScaleV = (s0.Scale - sp.Scale) * invOldDt - (de.Scale - d0.Scale) * invNewDt;
                    for (int a = 0; a < 3; ++a) {
                        slot.ActionInertializer.ScaleV0[b][a] = SanitizeInertialVelocityScalar(
                            slot.ActionInertializer.ScaleX0[b][a], rawScaleV[a], action.FadeInSeconds, 4.0f);
                    }
                }
                for (uint32_t c = 0; c < curveCount; ++c) {
                    slot.ActionInertializer.CurveX0[c] = regOld0.Curves[c] - regNew0.Curves[c];
                    const float rawCurveV = (regOld0.Curves[c] - regOldPrev.Curves[c]) * invOldDt -
                                            (regNewEps.Curves[c] - regNew0.Curves[c]) * invNewDt;
                    slot.ActionInertializer.CurveV0[c] = SanitizeInertialVelocityScalar(
                        slot.ActionInertializer.CurveX0[c], rawCurveV, action.FadeInSeconds, 10.0f);
                }
                slot.HasInterruptedPose = false;
                slot.InterruptedFadeElapsed = 0.0f;
                slot.InterruptedFadeDuration = 0.0f;
            } else {
                oldClipEntry.Clip->SamplePosePrebound(static_cast<float>(slot.ClipTime), *m_Program->Rig,
                                                      oldClipEntry.BoneToChannel, m_Program->BindPoseTransforms,
                                                      slot.InterruptedPose, false);
                slot.ActionInertializer.Active = false;
                slot.ActionInertializer.Elapsed = 0.0f;
                slot.HasInterruptedPose = (action.FadeInSeconds > 1e-5f);
                slot.InterruptedFadeElapsed = 0.0f;
                slot.InterruptedFadeDuration = action.FadeInSeconds;
            }
        } else {
            slot.HasInterruptedPose = false;
            slot.InterruptedFadeElapsed = 0.0f;
            slot.InterruptedFadeDuration = 0.0f;
            slot.ActionInertializer.Active = false;
            slot.ActionInertializer.Elapsed = 0.0f;
        }

        std::fill(layerState.ActionChannelCursors.begin(), layerState.ActionChannelCursors.end(), ChannelKeyCursor{});
        std::fill(layerState.ActionCurveCursors.begin(), layerState.ActionCurveCursors.end(), CurveKeyCursor{});

        slot.Active = true;
        slot.FadingOut = false;
        slot.ActionIndex = actionIdx;
        slot.Handle = ++m_NextPlaybackId;
        slot.Generation = m_Generation;
        slot.Priority = action.Priority;
        slot.Elapsed = 0.0f;
        slot.FadeOutElapsed = 0.0f;
        slot.BlendStartWeight = interruptedOld ? 1.0f : 0.0f;
        slot.ClipTime = 0.0;
        slot.PlaybackId = slot.Handle;
        slot.EmitZeroPending = action.EmitGameplayEvents;

        result.Status = ActionCommandStatus::Accepted;
        result.PlaybackHandle = slot.Handle;
        result.InstanceGeneration = m_Generation;
        result.LayerSlot = action.LayerSlot;
        return result;
    }

    ActionCommandResult AnimatorInstanceState::CancelAction(uint64_t handle) {
        ActionCommandResult result;
        result.InstanceGeneration = m_Generation;
        if (!m_Program || handle == 0) {
            result.Status = ActionCommandStatus::RejectedInvalidState;
            result.Diagnostic = "Invalid action handle";
            return result;
        }

        for (size_t i = 0; i < m_LayerStates.size(); ++i) {
            auto& slot = m_LayerStates[i].Action;
            if (slot.Active && slot.Handle == handle && slot.Generation == m_Generation) {
                const auto& action = m_Program->Actions[static_cast<size_t>(slot.ActionIndex)];
                // Stop emitting any future gameplay events immediately upon cancellation.
                slot.EmitZeroPending = false;
                if (action.FadeOutSeconds <= 1e-5f) {
                    slot.Active = false;
                    slot.FadingOut = false;
                    slot.ActionInertializer.Active = false;
                } else {
                    float curWeight = 1.0f;
                    if (action.FadeInSeconds > 1e-5f && slot.Elapsed < action.FadeInSeconds) {
                        const float raw = std::clamp(slot.Elapsed / action.FadeInSeconds, 0.0f, 1.0f);
                        curWeight = slot.ActionInertializer.Active
                            ? std::lerp(slot.BlendStartWeight, 1.0f, raw)
                            : raw;
                    }
                    slot.FadingOut = true;
                    slot.FadeOutElapsed = 0.0f;
                    slot.BlendStartWeight = curWeight;
                }
                result.Status = ActionCommandStatus::Cancelled;
                result.PlaybackHandle = handle;
                result.LayerSlot = static_cast<int32_t>(i);
                return result;
            }
        }

        result.Status = ActionCommandStatus::RejectedNotFound;
        result.Diagnostic = "Action handle not active or belongs to stale generation";
        return result;
    }

    bool AnimatorInstanceState::IsActionActive(uint64_t handle) const {
        for (const auto& l : m_LayerStates) {
            if (!l.Action.Active) continue;
            if (handle == 0 || (l.Action.Handle == handle && l.Action.Generation == m_Generation)) {
                return true;
            }
        }
        return false;
    }

    float AnimatorInstanceState::GetStateEffectiveDuration(int32_t stateIndex, bool useSmoothed) const {
        if (!m_Program || stateIndex < 0 || static_cast<size_t>(stateIndex) >= m_Program->States.size()) return 1.0f;
        const auto& s = m_Program->States[static_cast<size_t>(stateIndex)];
        auto getFloat = [&](int32_t idx) -> float {
            if (idx < 0) return 0.0f;
            const auto slot = m_Program->Parameters[static_cast<size_t>(idx)].TypedSlotIndex;
            return useSmoothed ? m_SmoothedFloatValues[slot] : m_FloatValues[slot];
        };

        if (s.NodeType == AnimationNodeType::Clip && s.ClipIndex >= 0) {
            return std::max(0.0f, m_Program->Clips[static_cast<size_t>(s.ClipIndex)].Clip->GetDuration());
        }
        if (s.NodeType == AnimationNodeType::BlendSpace1D && s.Blend1D) {
            if (s.DistanceMatchingMode != DistanceMatchMode::None && !s.Loop) {
                const int32_t domClipIdx = GetStateDominantClipIndex(stateIndex, useSmoothed);
                if (domClipIdx >= 0 && static_cast<size_t>(domClipIdx) < m_Program->Clips.size() &&
                    m_Program->Clips[static_cast<size_t>(domClipIdx)].Clip) {
                    return std::max(0.0f, m_Program->Clips[static_cast<size_t>(domClipIdx)].Clip->GetDuration());
                }
            }
            return std::max(0.0f, s.Blend1D->GetBlendedDuration(getFloat(s.BlendParamXIndex)));
        }
        if (s.NodeType == AnimationNodeType::BlendSpace2D && s.Blend2D) {
            if (s.DistanceMatchingMode != DistanceMatchMode::None && !s.Loop) {
                const int32_t domClipIdx = GetStateDominantClipIndex(stateIndex, useSmoothed);
                if (domClipIdx >= 0 && static_cast<size_t>(domClipIdx) < m_Program->Clips.size() &&
                    m_Program->Clips[static_cast<size_t>(domClipIdx)].Clip) {
                    return std::max(0.0f, m_Program->Clips[static_cast<size_t>(domClipIdx)].Clip->GetDuration());
                }
            }
            return std::max(0.0f, s.Blend2D->GetBlendedDuration(glm::vec2(getFloat(s.BlendParamXIndex), getFloat(s.BlendParamYIndex))));
        }
        if (s.NodeType == AnimationNodeType::MotionMatching) {
            int32_t activeClip = s.FallbackClipIndex;
            if (const auto* top = m_MotionMatchBlendStack.GetTopLayer(); top && !top->IsBlendSpace && top->ProgramClipIndex >= 0) {
                activeClip = top->ProgramClipIndex;
            } else {
                const auto& clipMap = m_ActivePoseDatabaseOverride
                    ? m_ActivePoseDbOverrideClipMap
                    : s.PoseDbClipToProgramClip;
                if (m_MotionMatchActiveDbClip >= 0 &&
                    static_cast<size_t>(m_MotionMatchActiveDbClip) < clipMap.size()) {
                    const int32_t mapped = clipMap[static_cast<size_t>(m_MotionMatchActiveDbClip)];
                    if (mapped >= 0) activeClip = mapped;
                }
            }
            if (activeClip >= 0 && static_cast<size_t>(activeClip) < m_Program->Clips.size()) {
                return std::max(0.0f, m_Program->Clips[static_cast<size_t>(activeClip)].Clip->GetDuration());
            }
        }
        return 1.0f;
    }

    int32_t AnimatorInstanceState::GetStateDominantClipIndex(int32_t stateIndex, bool useSmoothed) const {
        if (!m_Program || stateIndex < 0 || static_cast<size_t>(stateIndex) >= m_Program->States.size()) return -1;
        const auto& s = m_Program->States[static_cast<size_t>(stateIndex)];
        if (s.NodeType == AnimationNodeType::Clip) return s.ClipIndex;
        if (s.NodeType == AnimationNodeType::MotionMatching) {
            if (const auto* top = m_MotionMatchBlendStack.GetTopLayer(); top && !top->IsBlendSpace && top->ProgramClipIndex >= 0) {
                return top->ProgramClipIndex;
            }
            const auto& clipMap = m_ActivePoseDatabaseOverride
                ? m_ActivePoseDbOverrideClipMap
                : s.PoseDbClipToProgramClip;
            if (m_MotionMatchActiveDbClip >= 0 &&
                static_cast<size_t>(m_MotionMatchActiveDbClip) < clipMap.size()) {
                const int32_t mapped = clipMap[static_cast<size_t>(m_MotionMatchActiveDbClip)];
                if (mapped >= 0) return mapped;
            }
            return s.FallbackClipIndex;
        }

        const bool useRawBlend = (s.DistanceMatchingMode != DistanceMatchMode::None && !s.Loop);
        auto getFloat = [&](int32_t idx) -> float {
            if (idx < 0) return 0.0f;
            const auto slot = m_Program->Parameters[static_cast<size_t>(idx)].TypedSlotIndex;
            return (!useRawBlend && useSmoothed) ? m_SmoothedFloatValues[slot] : m_FloatValues[slot];
        };

        std::array<BlendSampleWeight, BlendSpace2D::MaxActiveSamples> weights{};
        size_t n = 0;
        if (s.NodeType == AnimationNodeType::BlendSpace1D && s.Blend1D) {
            n = s.Blend1D->EvaluateWeights(getFloat(s.BlendParamXIndex), weights.data(), weights.size());
        } else if (s.NodeType == AnimationNodeType::BlendSpace2D && s.Blend2D) {
            n = s.Blend2D->EvaluateWeights(glm::vec2(getFloat(s.BlendParamXIndex), getFloat(s.BlendParamYIndex)),
                                           weights.data(), weights.size());
        }
        if (n == 0) return -1;

        size_t domIdx = weights[0].PointIndex;
        float domWeight = weights[0].Weight;
        for (size_t i = 1; i < n; ++i) {
            if (weights[i].Weight > domWeight + 1e-6f ||
                (std::abs(weights[i].Weight - domWeight) <= 1e-6f && weights[i].PointIndex < domIdx)) {
                domWeight = weights[i].Weight;
                domIdx = weights[i].PointIndex;
            }
        }
        if (domIdx < s.PointClipIndices.size()) {
            return s.PointClipIndices[domIdx];
        }
        return -1;
    }

    const AnimationFloatCurve* AnimatorInstanceState::GetStateDominantDistanceCurve(int32_t stateIndex, bool useSmoothed, float* outZeroTime) const {
        if (outZeroTime) *outZeroTime = 0.0f;
        if (!m_Program || stateIndex < 0 || static_cast<size_t>(stateIndex) >= m_Program->States.size()) return nullptr;
        const auto& s = m_Program->States[static_cast<size_t>(stateIndex)];
        if (s.DistanceMatchingMode == DistanceMatchMode::None) return nullptr;
        if (s.NodeType == AnimationNodeType::Clip) {
            if (outZeroTime) *outZeroTime = s.ClipDistanceZeroTime;
            return s.ClipDistanceCurve;
        }

        const bool useRawBlend = (s.DistanceMatchingMode != DistanceMatchMode::None && !s.Loop);
        auto getFloat = [&](int32_t idx) -> float {
            if (idx < 0) return 0.0f;
            const auto slot = m_Program->Parameters[static_cast<size_t>(idx)].TypedSlotIndex;
            return (!useRawBlend && useSmoothed) ? m_SmoothedFloatValues[slot] : m_FloatValues[slot];
        };

        std::array<BlendSampleWeight, BlendSpace2D::MaxActiveSamples> weights{};
        size_t n = 0;
        if (s.NodeType == AnimationNodeType::BlendSpace1D && s.Blend1D) {
            n = s.Blend1D->EvaluateWeights(getFloat(s.BlendParamXIndex), weights.data(), weights.size());
        } else if (s.NodeType == AnimationNodeType::BlendSpace2D && s.Blend2D) {
            n = s.Blend2D->EvaluateWeights(glm::vec2(getFloat(s.BlendParamXIndex), getFloat(s.BlendParamYIndex)),
                                           weights.data(), weights.size());
        }
        if (n == 0) return nullptr;

        size_t domIdx = weights[0].PointIndex;
        float domWeight = weights[0].Weight;
        for (size_t i = 1; i < n; ++i) {
            if (weights[i].Weight > domWeight + 1e-6f ||
                (std::abs(weights[i].Weight - domWeight) <= 1e-6f && weights[i].PointIndex < domIdx)) {
                domWeight = weights[i].Weight;
                domIdx = weights[i].PointIndex;
            }
        }
        if (domIdx < s.PointDistanceCurves.size()) {
            if (outZeroTime && domIdx < s.PointDistanceZeroTimes.size()) {
                *outZeroTime = s.PointDistanceZeroTimes[domIdx];
            }
            return s.PointDistanceCurves[domIdx];
        }
        return nullptr;
    }

    bool AnimatorInstanceState::EvaluateCondition(const CompiledCondition& cond) const {
        if (cond.Operator == ConditionOperator::AlwaysTrue) return true;
        if (cond.ParameterIndex < 0 || static_cast<size_t>(cond.ParameterIndex) >= m_Program->Parameters.size()) {
            return false;
        }
        const auto& param = m_Program->Parameters[static_cast<size_t>(cond.ParameterIndex)];
        const uint32_t slot = param.TypedSlotIndex;

        switch (param.Type) {
            case AnimatorParameterType::Float: {
                const float val = m_FloatValues[slot];
                const float op = (cond.Operand.index() == 0) ? std::get<float>(cond.Operand) : 0.0f;
                switch (cond.Operator) {
                    case ConditionOperator::Greater: return val > op;
                    case ConditionOperator::Less: return val < op;
                    case ConditionOperator::GreaterOrEqual: return val >= op;
                    case ConditionOperator::LessOrEqual: return val <= op;
                    case ConditionOperator::Equal: return std::abs(val - op) < 1e-4f;
                    case ConditionOperator::NotEqual: return std::abs(val - op) >= 1e-4f;
                    default: return false;
                }
            }
            case AnimatorParameterType::Int: {
                const int32_t val = m_IntValues[slot];
                const int32_t op = (cond.Operand.index() == 1) ? std::get<int32_t>(cond.Operand) : 0;
                switch (cond.Operator) {
                    case ConditionOperator::Greater: return val > op;
                    case ConditionOperator::Less: return val < op;
                    case ConditionOperator::GreaterOrEqual: return val >= op;
                    case ConditionOperator::LessOrEqual: return val <= op;
                    case ConditionOperator::Equal: return val == op;
                    case ConditionOperator::NotEqual: return val != op;
                    default: return false;
                }
            }
            case AnimatorParameterType::Bool: {
                const bool val = m_BoolValues[slot] != 0;
                const bool op = (cond.Operand.index() == 2) ? std::get<bool>(cond.Operand) : true;
                switch (cond.Operator) {
                    case ConditionOperator::IsTrue: return val;
                    case ConditionOperator::IsFalse: return !val;
                    case ConditionOperator::Equal: return val == op;
                    case ConditionOperator::NotEqual: return val != op;
                    default: return false;
                }
            }
            case AnimatorParameterType::Trigger:
                return cond.Operator == ConditionOperator::Triggered && m_TriggerFlags[slot] != 0;
        }
        return false;
    }

    bool AnimatorInstanceState::EvaluateTransition(int32_t transitionIndex, int32_t& outWinningGroup) const {
        outWinningGroup = -1;
        const auto& t = m_Program->Transitions[static_cast<size_t>(transitionIndex)];
        if (t.ConditionGroups.empty()) return true;

        for (size_t g = 0; g < t.ConditionGroups.size(); ++g) {
            bool groupOk = true;
            for (const auto& cond : t.ConditionGroups[g]) {
                if (!EvaluateCondition(cond)) {
                    groupOk = false;
                    break;
                }
            }
            if (groupOk) {
                outWinningGroup = static_cast<int32_t>(g);
                return true;
            }
        }
        return false;
    }

    void AnimatorInstanceState::ComputeLayerSlotWeights(size_t slotIdx, uint8_t currentLOD,
                                                        float& outContWeight, float& outActionWeight,
                                                        int32_t& outMaskIndex) const {
        outContWeight = 0.0f;
        outActionWeight = 0.0f;
        outMaskIndex = -1;
        if (!m_Program || slotIdx >= m_LayerStates.size()) return;

        const size_t compiledLayerCount = m_Program->Layers.size();
        const bool isCompiledLayer = (slotIdx < compiledLayerCount);
        const auto& runtimeSlot = m_LayerStates[slotIdx];

        if (isCompiledLayer) {
            const auto& layerDef = m_Program->Layers[slotIdx];
            outMaskIndex = layerDef.MaskIndex;
            const bool hasContSource = (layerDef.ClipIndex >= 0 || layerDef.Blend2D != nullptr);
            if (currentLOD <= layerDef.MaxLOD && hasContSource) {
                outContWeight = (layerDef.WeightParamIndex >= 0)
                    ? std::clamp(GetSmoothedFloat(layerDef.WeightParamIndex, layerDef.DefaultWeight), 0.0f, 1.0f)
                    : layerDef.DefaultWeight;
            }
        }

        if (runtimeSlot.Action.Active && runtimeSlot.Action.ActionIndex >= 0) {
            const auto& actionDef = m_Program->Actions[static_cast<size_t>(runtimeSlot.Action.ActionIndex)];
            if (actionDef.MaskIndex >= 0) {
                outMaskIndex = actionDef.MaskIndex;
            } else if (!isCompiledLayer) {
                outMaskIndex = -1;
            }

            if (isCompiledLayer && currentLOD > m_Program->Layers[slotIdx].MaxLOD) {
                outActionWeight = 0.0f;
                return;
            }

            if (runtimeSlot.Action.FadingOut) {
                const float fadeFrac = (actionDef.FadeOutSeconds > 1e-5f)
                    ? std::clamp(runtimeSlot.Action.FadeOutElapsed / actionDef.FadeOutSeconds, 0.0f, 1.0f)
                    : 1.0f;
                outActionWeight = runtimeSlot.Action.BlendStartWeight * (1.0f - fadeFrac);
            } else {
                float fadeInW = 1.0f;
                if (actionDef.FadeInSeconds > 1e-5f && runtimeSlot.Action.Elapsed < actionDef.FadeInSeconds) {
                    const float rawIn = std::clamp(runtimeSlot.Action.Elapsed / actionDef.FadeInSeconds, 0.0f, 1.0f);
                    fadeInW = runtimeSlot.Action.ActionInertializer.Active
                        ? std::lerp(runtimeSlot.Action.BlendStartWeight, 1.0f, rawIn)
                        : rawIn;
                }
                const auto& actionClipEntry = m_Program->Clips[static_cast<size_t>(actionDef.ClipIndex)];
                const float dur = std::max(0.0f, actionClipEntry.Clip->GetDuration());
                float fadeOutW = 1.0f;
                if (actionDef.FadeOutSeconds > 1e-5f && dur > 1e-5f) {
                    const float outStart = std::max(0.0f, dur - actionDef.FadeOutSeconds);
                    if (runtimeSlot.Action.ClipTime >= static_cast<double>(outStart)) {
                        const float tOut = static_cast<float>((runtimeSlot.Action.ClipTime - outStart) /
                            std::max(1e-5f, dur - outStart));
                        fadeOutW = std::clamp(1.0f - tOut, 0.0f, 1.0f);
                    }
                }
                outActionWeight = std::min(fadeInW, fadeOutW);
            }
            if (isCompiledLayer &&
                m_Program->Layers[slotIdx].ClipIndex < 0 &&
                m_Program->Layers[slotIdx].Blend2D == nullptr) {
                const auto& layerDef = m_Program->Layers[slotIdx];
                const float layerGain = (layerDef.WeightParamIndex >= 0)
                    ? std::clamp(GetSmoothedFloat(layerDef.WeightParamIndex, layerDef.DefaultWeight), 0.0f, 1.0f)
                    : layerDef.DefaultWeight;
                outActionWeight *= layerGain;
            }
        }
    }

    // =========================================================================
    // Branching AnimationMontage Runtime (M55-C0.2)
    // =========================================================================

    void AnimatorInstanceState::InitMontageSlots() {
        const size_t boneCount = (m_Program && m_Program->Rig) ? m_Program->Rig->GetBoneCount() : 0u;
        const size_t curveCount = m_Program ? m_Program->CurveNames.size() : 0u;
        const size_t maxCh = m_Program ? m_Program->MaxClipChannels : 0u;
        const size_t maxCu = m_Program ? m_Program->MaxClipCurves : 0u;

        for (auto& slot : m_MontageSlots) {
            slot.Active = false;
            slot.FadingOut = false;
            slot.Montage.reset();
            slot.Handle = 0;
            slot.Generation = m_Generation;
            slot.CurrentSectionIndex = -1;
            slot.ClipTime = 0.0;
            slot.PlayRate = 1.0f;
            slot.Elapsed = 0.0f;
            slot.FadeOutElapsed = 0.0f;
            slot.BlendStartWeight = 0.0f;
            slot.NextSectionOverrides.clear();
            slot.ChannelCursors.assign(maxCh, ChannelKeyCursor{});
            slot.CurveCursors.assign(maxCu, CurveKeyCursor{});
            slot.PrevPose.Resize(boneCount);
            if (m_Program && m_Program->Rig) {
                slot.PrevPose.InitFromSkeletonBindPose(*m_Program->Rig);
            }
            slot.PrevCurves.assign(curveCount, 0.0f);
            slot.SectionInertializer.Active = false;
            slot.SectionInertializer.Elapsed = 0.0f;
            slot.SectionInertializer.Duration = 0.12f;
            slot.SectionInertializer.TransX0.assign(boneCount, glm::vec3(0.0f));
            slot.SectionInertializer.TransV0.assign(boneCount, glm::vec3(0.0f));
            slot.SectionInertializer.RotX0.assign(boneCount, glm::vec3(0.0f));
            slot.SectionInertializer.RotV0.assign(boneCount, glm::vec3(0.0f));
            slot.SectionInertializer.ScaleX0.assign(boneCount, glm::vec3(0.0f));
            slot.SectionInertializer.ScaleV0.assign(boneCount, glm::vec3(0.0f));
            slot.SectionInertializer.CurveX0.assign(curveCount, 0.0f);
            slot.SectionInertializer.CurveV0.assign(curveCount, 0.0f);
            slot.ActiveNotifyMask = 0;
        }
    }

    void AnimatorInstanceState::ResetMontageSlots() {
        for (auto& slot : m_MontageSlots) {
            slot.Active = false;
            slot.FadingOut = false;
            slot.Montage.reset();
            slot.Handle = 0;
            slot.CurrentSectionIndex = -1;
            slot.ClipTime = 0.0;
            slot.Elapsed = 0.0f;
            slot.FadeOutElapsed = 0.0f;
            slot.BlendStartWeight = 0.0f;
            slot.NextSectionOverrides.clear();
            slot.SectionInertializer.Active = false;
            slot.SectionInertializer.Elapsed = 0.0f;
            slot.ActiveNotifyMask = 0;
            std::fill(slot.ChannelCursors.begin(), slot.ChannelCursors.end(), ChannelKeyCursor{});
            std::fill(slot.CurveCursors.begin(), slot.CurveCursors.end(), CurveKeyCursor{});
        }
    }

    ActionCommandResult AnimatorInstanceState::MontagePlay(std::shared_ptr<const CompiledMontage> montage,
                                                           const std::string& startSection,
                                                           float playRate,
                                                           float blendInOverride) {
        ActionCommandResult result;
        result.InstanceGeneration = m_Generation;
        if (!m_Program || !m_Program->Rig || !montage || !montage->Clip) {
            result.Status = ActionCommandStatus::RejectedInvalidState;
            result.Diagnostic = "MontagePlay requires initialized Animator and CompiledMontage with valid Clip";
            return result;
        }
        if (!m_Program->RigSignature.empty() && !montage->CompatibilitySignature.empty() &&
            m_Program->RigSignature != montage->CompatibilitySignature) {
            result.Status = ActionCommandStatus::RejectedInvalidState;
            result.Diagnostic = "MontagePlay RigSignature mismatch";
            return result;
        }
        if (!std::isfinite(playRate) || playRate <= 0.0f) {
            result.Status = ActionCommandStatus::RejectedInvalidState;
            result.Diagnostic = "MontagePlay playRate must be finite > 0";
            return result;
        }

        int32_t startSecIdx = 0;
        if (!startSection.empty()) {
            startSecIdx = montage->FindSectionIndex(startSection);
            if (startSecIdx < 0) {
                result.Status = ActionCommandStatus::RejectedNotFound;
                result.Diagnostic = "Montage start section not found: " + startSection;
                return result;
            }
        } else if (montage->Sections.empty()) {
            result.Status = ActionCommandStatus::RejectedInvalidState;
            result.Diagnostic = "CompiledMontage contains no sections";
            return result;
        }

        MontagePlaybackInstance* targetSlot = nullptr;
        for (auto& s : m_MontageSlots) {
            if (s.Active && s.Montage && s.Montage->SlotName == montage->SlotName) {
                if (montage->Priority < s.Montage->Priority && !s.FadingOut) {
                    result.Status = ActionCommandStatus::RejectedLowerOrEqualPriority;
                    result.Diagnostic = "Active montage in slot '" + montage->SlotName + "' has higher priority";
                    return result;
                }
                targetSlot = &s;
                break;
            }
        }
        if (!targetSlot) {
            for (auto& s : m_MontageSlots) {
                if (!s.Active) {
                    targetSlot = &s;
                    break;
                }
            }
        }
        if (!targetSlot) {
            result.Status = ActionCommandStatus::RejectedInvalidState;
            result.Diagnostic = "All MaxMontageSlots are currently active";
            return result;
        }

        const bool preempting = targetSlot->Active;
        float prevWeight = 0.0f;
        if (preempting && targetSlot->Montage && m_Program->Rig) {
            FlushMontageNotifyStates(*targetSlot, true, true);
            prevWeight = ComputeMontageWeight(*targetSlot);
            SampleMontagePoseAndCurves(*targetSlot, static_cast<float>(targetSlot->ClipTime),
                                       &targetSlot->PrevPose,
                                       targetSlot->PrevCurves.empty() ? nullptr : targetSlot->PrevCurves.data());
        }

        const size_t chNeed = std::max(m_Program->MaxClipChannels, montage->Clip->GetChannelCount());
        const size_t cuNeed = std::max(m_Program->MaxClipCurves, montage->Clip->GetCurves().size());
        if (targetSlot->ChannelCursors.size() < chNeed) {
            targetSlot->ChannelCursors.assign(chNeed, ChannelKeyCursor{});
        } else {
            std::fill(targetSlot->ChannelCursors.begin(), targetSlot->ChannelCursors.end(), ChannelKeyCursor{});
        }
        if (targetSlot->CurveCursors.size() < cuNeed) {
            targetSlot->CurveCursors.assign(cuNeed, CurveKeyCursor{});
        } else {
            std::fill(targetSlot->CurveCursors.begin(), targetSlot->CurveCursors.end(), CurveKeyCursor{});
        }

        targetSlot->Active = true;
        targetSlot->FadingOut = false;
        targetSlot->Montage = std::move(montage);
        targetSlot->Handle = ++m_NextPlaybackId;
        targetSlot->Generation = m_Generation;
        targetSlot->CurrentSectionIndex = startSecIdx;
        targetSlot->ClipTime = static_cast<double>(targetSlot->Montage->Sections[static_cast<size_t>(startSecIdx)].StartTime);
        targetSlot->PlayRate = playRate * targetSlot->Montage->PlayRate;
        targetSlot->BlendInDuration = (blendInOverride >= 0.0f && std::isfinite(blendInOverride))
            ? blendInOverride
            : targetSlot->Montage->BlendInSeconds;
        targetSlot->BlendOutDuration = targetSlot->Montage->BlendOutSeconds;
        targetSlot->Elapsed = 0.0f;
        targetSlot->FadeOutElapsed = 0.0f;
        targetSlot->BlendStartWeight = preempting ? prevWeight : 0.0f;
        targetSlot->NextSectionOverrides.clear();
        targetSlot->NextSectionOverrides.resize(targetSlot->Montage->Sections.size());
        for (size_t i = 0; i < targetSlot->Montage->Sections.size(); ++i) {
            targetSlot->NextSectionOverrides[i] = targetSlot->Montage->Sections[i].NextSectionName;
        }
        targetSlot->ActiveNotifyMask = 0;
        targetSlot->SectionInertializer.Active = false;
        targetSlot->SectionInertializer.Elapsed = 0.0f;

        result.Status = ActionCommandStatus::Accepted;
        result.PlaybackHandle = targetSlot->Handle;
        result.InstanceGeneration = m_Generation;
        result.LayerSlot = 0;
        return result;
    }

    ActionCommandResult AnimatorInstanceState::MontageStop(uint64_t handle, float blendOutOverride) {
        ActionCommandResult result;
        result.InstanceGeneration = m_Generation;
        if (!m_Program || handle == 0) {
            result.Status = ActionCommandStatus::RejectedInvalidState;
            result.Diagnostic = "Invalid montage handle";
            return result;
        }
        for (size_t i = 0; i < m_MontageSlots.size(); ++i) {
            auto& slot = m_MontageSlots[i];
            if (slot.Active && slot.Handle == handle && slot.Generation == m_Generation) {
                FlushMontageNotifyStates(slot, true, true);
                const float blendOut = (blendOutOverride >= 0.0f && std::isfinite(blendOutOverride))
                    ? blendOutOverride
                    : (slot.Montage ? slot.Montage->BlendOutSeconds : 0.0f);
                if (blendOut <= 1e-5f) {
                    slot.Active = false;
                    slot.FadingOut = false;
                    slot.SectionInertializer.Active = false;
                } else {
                    slot.BlendStartWeight = ComputeMontageWeight(slot);
                    slot.BlendOutDuration = blendOut;
                    slot.FadingOut = true;
                    slot.FadeOutElapsed = 0.0f;
                }
                result.Status = ActionCommandStatus::Cancelled;
                result.PlaybackHandle = handle;
                result.LayerSlot = static_cast<int32_t>(i);
                return result;
            }
        }
        result.Status = ActionCommandStatus::RejectedNotFound;
        result.Diagnostic = "Montage handle not active or stale generation";
        return result;
    }

    bool AnimatorInstanceState::MontageJumpToSection(uint64_t handle, const std::string& sectionName, bool inertialize) {
        if (!m_Program || !m_Program->Rig || handle == 0 || sectionName.empty()) return false;
        for (auto& slot : m_MontageSlots) {
            if (!slot.Active || slot.Handle != handle || slot.Generation != m_Generation || !slot.Montage) continue;
            const int32_t targetIdx = slot.Montage->FindSectionIndex(sectionName);
            if (targetIdx < 0) return false;

            FlushMontageNotifyStates(slot, true, true);

            const auto& sec = slot.Montage->Sections[static_cast<size_t>(targetIdx)];
            const size_t boneCount = m_Program->Rig->GetBoneCount();
            const size_t curveCount = m_Program->CurveNames.size();
            const float blendDur = (sec.BlendInSeconds > 1e-4f) ? sec.BlendInSeconds : slot.Montage->BlendInSeconds;

            if (inertialize && blendDur > 1e-4f && sec.BlendMode == TransitionBlendMode::Inertialize && boneCount > 0) {
                AnimationPose oldPose(boneCount), newPose(boneCount), newEpsPose(boneCount);
                std::vector<float> oldCurves(curveCount, 0.0f), newCurves(curveCount, 0.0f), newEpsCurves(curveCount, 0.0f);
                SampleMontagePoseAndCurves(slot, static_cast<float>(slot.ClipTime),
                                           &oldPose, curveCount ? oldCurves.data() : nullptr);
                slot.ClipTime = static_cast<double>(sec.StartTime);
                slot.CurrentSectionIndex = targetIdx;
                SampleMontagePoseAndCurves(slot, sec.StartTime,
                                           &newPose, curveCount ? newCurves.data() : nullptr);
                constexpr float kEps = 0.01f;
                const float tEps = std::min(sec.EndTime, sec.StartTime + kEps);
                SampleMontagePoseAndCurves(slot, tEps,
                                           &newEpsPose, curveCount ? newEpsCurves.data() : nullptr);

                const float invOldDt = (m_LastEvalDt > 1e-6f) ? (1.0f / m_LastEvalDt) : 0.0f;
                const float invNewDt = (tEps > sec.StartTime + 1e-6f) ? (1.0f / (tEps - sec.StartTime)) : 0.0f;
                auto& in = slot.SectionInertializer;
                in.Active = true;
                in.Elapsed = 0.0f;
                in.Duration = blendDur;
                for (size_t b = 0; b < boneCount; ++b) {
                    const auto& s0 = oldPose.Transforms[b];
                    const auto& sp = slot.PrevPose.Transforms[b];
                    const auto& d0 = newPose.Transforms[b];
                    const auto& de = newEpsPose.Transforms[b];
                    in.TransX0[b] = s0.Translation - d0.Translation;
                    in.TransV0[b] = SanitizeInertialVelocityVec3(
                        in.TransX0[b],
                        (s0.Translation - sp.Translation) * invOldDt - (de.Translation - d0.Translation) * invNewDt,
                        blendDur, 4.0f);
                    in.RotX0[b] = QuatLogDiff(s0.Rotation, d0.Rotation);
                    in.RotV0[b] = SanitizeInertialVelocityVec3(
                        in.RotX0[b],
                        QuatLogDiff(s0.Rotation, sp.Rotation) * invOldDt - QuatLogDiff(de.Rotation, d0.Rotation) * invNewDt,
                        blendDur, 6.0f);
                    in.ScaleX0[b] = s0.Scale - d0.Scale;
                    const glm::vec3 rawScaleV = (s0.Scale - sp.Scale) * invOldDt - (de.Scale - d0.Scale) * invNewDt;
                    for (int a = 0; a < 3; ++a) {
                        in.ScaleV0[b][a] = SanitizeInertialVelocityScalar(
                            in.ScaleX0[b][a], rawScaleV[a], blendDur, 4.0f);
                    }
                }
                for (size_t c = 0; c < curveCount; ++c) {
                    in.CurveX0[c] = oldCurves[c] - newCurves[c];
                    const float rawCurveV = (oldCurves[c] - slot.PrevCurves[c]) * invOldDt -
                                            (newEpsCurves[c] - newCurves[c]) * invNewDt;
                    in.CurveV0[c] = SanitizeInertialVelocityScalar(in.CurveX0[c], rawCurveV, blendDur, 10.0f);
                }
            } else {
                slot.ClipTime = static_cast<double>(sec.StartTime);
                slot.CurrentSectionIndex = targetIdx;
                slot.SectionInertializer.Active = false;
                slot.SectionInertializer.Elapsed = 0.0f;
            }
            slot.FadingOut = false;
            slot.FadeOutElapsed = 0.0f;
            return true;
        }
        return false;
    }

    bool AnimatorInstanceState::MontageSetNextSection(uint64_t handle,
                                                      const std::string& sectionName,
                                                      const std::string& nextSectionName) {
        if (!m_Program || handle == 0 || sectionName.empty()) return false;
        for (auto& slot : m_MontageSlots) {
            if (!slot.Active || slot.Handle != handle || slot.Generation != m_Generation || !slot.Montage) continue;
            const int32_t secIdx = slot.Montage->FindSectionIndex(sectionName);
            if (secIdx < 0) return false;
            if (!nextSectionName.empty() && slot.Montage->FindSectionIndex(nextSectionName) < 0) return false;
            if (static_cast<size_t>(secIdx) < slot.NextSectionOverrides.size()) {
                slot.NextSectionOverrides[static_cast<size_t>(secIdx)] = nextSectionName;
                return true;
            }
        }
        return false;
    }

    bool AnimatorInstanceState::IsMontageActive(uint64_t handle) const {
        for (const auto& s : m_MontageSlots) {
            if (!s.Active) continue;
            if (handle == 0 || (s.Handle == handle && s.Generation == m_Generation)) {
                return true;
            }
        }
        return false;
    }

    std::string AnimatorInstanceState::GetMontageCurrentSection(uint64_t handle) const {
        for (const auto& s : m_MontageSlots) {
            if (s.Active && s.Montage && (handle == 0 || (s.Handle == handle && s.Generation == m_Generation))) {
                if (s.CurrentSectionIndex >= 0 &&
                    static_cast<size_t>(s.CurrentSectionIndex) < s.Montage->Sections.size()) {
                    return s.Montage->Sections[static_cast<size_t>(s.CurrentSectionIndex)].Name;
                }
            }
        }
        return {};
    }

    float AnimatorInstanceState::GetMontagePosition(uint64_t handle) const {
        for (const auto& s : m_MontageSlots) {
            if (s.Active && (handle == 0 || (s.Handle == handle && s.Generation == m_Generation))) {
                return static_cast<float>(s.ClipTime);
            }
        }
        return 0.0f;
    }

    bool AnimatorInstanceState::GetLastRootMotionClip(const AnimationClip*& outClip,
                                                      int32_t& outLocChannel,
                                                      BoneTransform& outLocBindTransform) const noexcept {
        if (!m_LastRootMotionClip) {
            outClip = nullptr;
            outLocChannel = -1;
            return false;
        }
        outClip = m_LastRootMotionClip.get();
        outLocChannel = m_LastRootMotionLocChannel;
        outLocBindTransform = m_LastRootMotionLocBind;
        return true;
    }

    float AnimatorInstanceState::ComputeMontageWeight(const MontagePlaybackInstance& inst) const noexcept {
        if (!inst.Active || !inst.Montage) return 0.0f;
        if (inst.FadingOut) {
            const float fadeFrac = (inst.BlendOutDuration > 1e-5f)
                ? std::clamp(inst.FadeOutElapsed / inst.BlendOutDuration, 0.0f, 1.0f)
                : 1.0f;
            return inst.BlendStartWeight * (1.0f - fadeFrac);
        }
        float fadeInW = 1.0f;
        if (inst.BlendInDuration > 1e-5f && inst.Elapsed < inst.BlendInDuration) {
            const float raw = std::clamp(inst.Elapsed / inst.BlendInDuration, 0.0f, 1.0f);
            fadeInW = std::lerp(inst.BlendStartWeight, 1.0f, raw);
        }
        float fadeOutW = 1.0f;
        if (inst.CurrentSectionIndex >= 0 &&
            static_cast<size_t>(inst.CurrentSectionIndex) < inst.Montage->Sections.size()) {
            const auto& sec = inst.Montage->Sections[static_cast<size_t>(inst.CurrentSectionIndex)];
            const std::string& nextName = (static_cast<size_t>(inst.CurrentSectionIndex) < inst.NextSectionOverrides.size())
                ? inst.NextSectionOverrides[static_cast<size_t>(inst.CurrentSectionIndex)]
                : sec.NextSectionName;
            const bool isTerminal = !sec.Loop && nextName.empty();
            if (isTerminal && inst.BlendOutDuration > 1e-5f) {
                const double secEnd = static_cast<double>(sec.EndTime);
                const double outStart = std::max(static_cast<double>(sec.StartTime), secEnd - inst.BlendOutDuration);
                if (inst.ClipTime >= outStart) {
                    const float tOut = static_cast<float>((inst.ClipTime - outStart) /
                        std::max(1e-5, secEnd - outStart));
                    fadeOutW = std::clamp(1.0f - tOut, 0.0f, 1.0f);
                }
            }
        }
        return std::min(fadeInW, fadeOutW);
    }

    const AnimatorInstanceState::MontagePlaybackInstance*
    AnimatorInstanceState::FindActiveMontageForSlot(const std::string& slotName) const noexcept {
        for (const auto& s : m_MontageSlots) {
            if (s.Active && s.Montage && s.Montage->SlotName == slotName) {
                return &s;
            }
        }
        return nullptr;
    }

    void AnimatorInstanceState::SampleMontagePoseAndCurves(const MontagePlaybackInstance& inst,
                                                           float timeSeconds,
                                                           AnimationPose* outPose,
                                                           float* outCurves,
                                                           const BoneLODPlan* lodPlan) const {
        if (!m_Program || !m_Program->Rig || !inst.Montage || !inst.Montage->Clip) return;
        const auto& m = *inst.Montage;
        const auto& rig = *m_Program->Rig;

        if (outPose) {
            if (lodPlan && lodPlan->IsValidFor(rig.GetBoneCount()) && !lodPlan->IsFullSkeleton()) {
                m.Clip->SamplePosePreboundMasked(timeSeconds, rig, m.BoneToChannel, m_Program->BindPoseTransforms,
                                                 *lodPlan, *outPose, false, nullptr);
            } else {
                m.Clip->SamplePosePrebound(timeSeconds, rig, m.BoneToChannel, m_Program->BindPoseTransforms,
                                           *outPose, false, nullptr);
            }
            const auto& rm = m.Clip->GetRootMotion();
            if (rm.Mode != RootMotionMode::None && m.LocomotionBoneIndex >= 0 &&
                static_cast<size_t>(m.LocomotionBoneIndex) < rig.GetBoneCount() &&
                static_cast<size_t>(m.LocomotionBoneIndex) < outPose->Transforms.size()) {
                auto& xf = outPose->Transforms[static_cast<size_t>(m.LocomotionBoneIndex)];
                if (rm.ExtractTranslationX || rm.ExtractTranslationY || rm.ExtractTranslationZ) {
                    glm::vec3 charPos = glm::vec3(m.LocomotionParentBindGlobal * glm::vec4(xf.Translation, 1.0f));
                    const glm::vec3 bindCharPos = glm::vec3(m.LocomotionParentBindGlobal * glm::vec4(m.LocomotionBindTransform.Translation, 1.0f));
                    if (rm.ExtractTranslationX) charPos.x = bindCharPos.x;
                    if (rm.ExtractTranslationY) charPos.y = bindCharPos.y;
                    if (rm.ExtractTranslationZ) charPos.z = bindCharPos.z;
                    xf.Translation = glm::vec3(m.LocomotionParentBindGlobalInv * glm::vec4(charPos, 1.0f));
                }
                if (rm.ExtractYaw) {
                    const glm::quat charRot = m.LocomotionParentBindRot * xf.Rotation;
                    const glm::quat bindCharRot = m.LocomotionParentBindRot * m.LocomotionBindTransform.Rotation;
                    xf.Rotation = glm::normalize(glm::conjugate(m.LocomotionParentBindRot) * RemoveYawFromQuat(charRot, bindCharRot));
                }
            }
        }
        if (outCurves && !m_Program->CurveNames.empty()) {
            const size_t curveCount = m_Program->CurveNames.size();
            std::fill(outCurves, outCurves + curveCount, 0.0f);
            for (const auto& curve : m.Clip->GetCurves()) {
                const int32_t progCurveIdx = m_Program->FindCurveIndex(curve.Name);
                if (progCurveIdx >= 0 && static_cast<size_t>(progCurveIdx) < curveCount) {
                    outCurves[static_cast<size_t>(progCurveIdx)] = curve.Evaluate(timeSeconds);
                }
            }
        }
    }

    void AnimatorInstanceState::AccumulateMontageRootMotion(const CompiledMontage& montage,
                                                            double startTime,
                                                            double advanceTime,
                                                            bool loop,
                                                            float weight) {
        if (!montage.Clip || advanceTime <= 1e-6 || weight <= 1e-5f) return;
        const int chIdx = (montage.LocomotionBoneIndex >= 0 &&
                           static_cast<size_t>(montage.LocomotionBoneIndex) < montage.BoneToChannel.size())
            ? montage.BoneToChannel[static_cast<size_t>(montage.LocomotionBoneIndex)]
            : -1;
        const auto& rm = montage.Clip->GetRootMotion();
        const bool hasWarp = !montage.Clip->GetMotionWarpWindows().empty() || !montage.MotionWarpWindows.empty();
        if (rm.Mode != RootMotionMode::None || hasWarp) {
            m_LastRootMotionStep.ClipIndex = -1;
            m_LastRootMotionStep.StartTime = startTime;
            m_LastRootMotionStep.AdvanceTime = advanceTime;
            m_LastRootMotionStep.Weight = weight;
            m_LastRootMotionStep.Loop = loop;
            m_LastRootMotionStep.Valid = true;
            m_LastRootMotionClip = montage.Clip;
            m_LastRootMotionLocChannel = chIdx;
            m_LastRootMotionLocBind = montage.LocomotionBindTransform;
        }
        if (rm.Mode == RootMotionMode::None || chIdx < 0 ||
            static_cast<size_t>(chIdx) >= montage.Clip->GetChannelCount()) {
            return;
        }
        const double t0 = std::clamp(startTime, 0.0, static_cast<double>(montage.Duration));
        const double t1 = std::clamp(startTime + advanceTime, 0.0, static_cast<double>(montage.Duration));
        if (t1 <= t0 + 1e-6) return;
        const BoneTransform b0 = montage.Clip->EvaluateChannelTransform(static_cast<size_t>(chIdx), static_cast<float>(t0), montage.LocomotionBindTransform);
        const BoneTransform b1 = montage.Clip->EvaluateChannelTransform(static_cast<size_t>(chIdx), static_cast<float>(t1), montage.LocomotionBindTransform);
        if (rm.ExtractTranslationX || rm.ExtractTranslationY || rm.ExtractTranslationZ) {
            const glm::vec3 c0 = glm::vec3(montage.LocomotionParentBindGlobal * glm::vec4(b0.Translation, 1.0f));
            const glm::vec3 c1 = glm::vec3(montage.LocomotionParentBindGlobal * glm::vec4(b1.Translation, 1.0f));
            if (rm.ExtractTranslationX) m_RootMotionDelta.LocalTranslation.x += (c1.x - c0.x) * weight;
            if (rm.ExtractTranslationY) m_RootMotionDelta.LocalTranslation.y += (c1.y - c0.y) * weight;
            if (rm.ExtractTranslationZ) m_RootMotionDelta.LocalTranslation.z += (c1.z - c0.z) * weight;
        }
        if (rm.ExtractYaw) {
            const glm::quat c0 = montage.LocomotionParentBindRot * b0.Rotation;
            const glm::quat c1 = montage.LocomotionParentBindRot * b1.Rotation;
            m_RootMotionDelta.YawRadians += ExtractRelativeYawY(c1, c0) * weight;
        }
        m_RootMotionDelta.HasMotion = true;
    }

    void AnimatorInstanceState::FlushMontageNotifyStates(MontagePlaybackInstance& slot,
                                                         bool interrupted,
                                                         bool toPendingQueue) {
        if (!slot.Montage || slot.ActiveNotifyMask == 0ull) {
            slot.ActiveNotifyMask = 0ull;
            return;
        }
        auto& outQueue = toPendingQueue ? m_PendingNotifyStateEvents : m_CommittedNotifyStateEvents;
        const size_t count = std::min<size_t>(slot.Montage->NotifyStates.size(), 64u);
        for (size_t idx = 0; idx < count; ++idx) {
            const uint64_t bit = 1ull << idx;
            if ((slot.ActiveNotifyMask & bit) == 0ull) {
                continue;
            }
            const auto& ns = slot.Montage->NotifyStates[idx];
            const float dur = std::max(1e-5f, ns.EndTime - ns.StartTime);
            const float normProg = interrupted
                ? std::clamp(static_cast<float>(slot.ClipTime - ns.StartTime) / dur, 0.0f, 1.0f)
                : 1.0f;

            AnimationNotifyStateEvent evt;
            evt.NotifyId = ns.Id;
            evt.NotifyName = ns.NotifyName;
            evt.MontageName = slot.Montage->Name;
            evt.StringParam = ns.StringParam;
            evt.FloatParam = ns.FloatParam;
            evt.IntParam = ns.IntParam;
            evt.Duration = dur;
            evt.NormalizedProgress = normProg;
            evt.MontageHandle = slot.Handle;
            evt.InstanceGeneration = slot.Generation;
            evt.Phase = AnimationNotifyStatePhase::End;
            evt.Interrupted = interrupted;
            outQueue.push_back(std::move(evt));

            slot.ActiveNotifyMask &= ~bit;
        }
    }

    void AnimatorInstanceState::UpdateMontageNotifyStates(MontagePlaybackInstance& slot,
                                                          double prevTime,
                                                          double currTime) {
        if (!slot.Montage || currTime < prevTime - 1e-6) {
            return;
        }
        const size_t count = std::min<size_t>(slot.Montage->NotifyStates.size(), 64u);
        for (size_t idx = 0; idx < count; ++idx) {
            const uint64_t bit = 1ull << idx;
            const auto& ns = slot.Montage->NotifyStates[idx];
            const double s = static_cast<double>(ns.StartTime);
            const double e = static_cast<double>(ns.EndTime);
            const float dur = std::max(1e-5f, ns.EndTime - ns.StartTime);
            const bool wasActive = (slot.ActiveNotifyMask & bit) != 0ull;

            auto emitPhase = [&](AnimationNotifyStatePhase phase, float progress) {
                AnimationNotifyStateEvent evt;
                evt.NotifyId = ns.Id;
                evt.NotifyName = ns.NotifyName;
                evt.MontageName = slot.Montage->Name;
                evt.StringParam = ns.StringParam;
                evt.FloatParam = ns.FloatParam;
                evt.IntParam = ns.IntParam;
                evt.Duration = dur;
                evt.NormalizedProgress = std::clamp(progress, 0.0f, 1.0f);
                evt.MontageHandle = slot.Handle;
                evt.InstanceGeneration = slot.Generation;
                evt.Phase = phase;
                evt.Interrupted = false;
                m_CommittedNotifyStateEvents.push_back(std::move(evt));
            };

            if (!wasActive) {
                if (currTime >= s && prevTime <= e) {
                    const float prog = static_cast<float>((currTime - s) / static_cast<double>(dur));
                    emitPhase(AnimationNotifyStatePhase::Begin, prog);
                    emitPhase(AnimationNotifyStatePhase::Tick, prog);
                    if (currTime >= e - 1e-6) {
                        emitPhase(AnimationNotifyStatePhase::End, 1.0f);
                    } else {
                        slot.ActiveNotifyMask |= bit;
                    }
                }
            } else {
                const float prog = static_cast<float>((currTime - s) / static_cast<double>(dur));
                emitPhase(AnimationNotifyStatePhase::Tick, prog);
                if (currTime >= e - 1e-6 || currTime < s - 1e-6) {
                    emitPhase(AnimationNotifyStatePhase::End, 1.0f);
                    slot.ActiveNotifyMask &= ~bit;
                }
            }
        }
    }

    void AnimatorInstanceState::StepMontages(float fixedDt) {
        if (!m_Program || !m_Program->Rig) return;

        bool anyDominant = false;
        for (const auto& s : m_MontageSlots) {
            if (s.Active && s.Montage && s.Montage->RootMotionDominance && !s.FadingOut) {
                anyDominant = true;
                break;
            }
        }
        if (anyDominant) {
            m_RootMotionDelta = {};
            m_LastRootMotionStep = {};
            m_LastRootMotionClip.reset();
            m_LastRootMotionLocChannel = -1;
        }

        const size_t curveCount = m_Program->CurveNames.size();
        for (auto& slot : m_MontageSlots) {
            if (!slot.Active || !slot.Montage || !slot.Montage->Clip) continue;

            SampleMontagePoseAndCurves(slot, static_cast<float>(slot.ClipTime),
                                       &slot.PrevPose,
                                       curveCount ? slot.PrevCurves.data() : nullptr);

            slot.Elapsed += fixedDt;
            if (slot.SectionInertializer.Active) {
                slot.SectionInertializer.Elapsed += fixedDt;
                if (slot.SectionInertializer.Elapsed >= slot.SectionInertializer.Duration) {
                    slot.SectionInertializer.Active = false;
                }
            }

            const float w = ComputeMontageWeight(slot);
            if (slot.FadingOut) {
                slot.ClipTime += static_cast<double>(fixedDt) * static_cast<double>(slot.PlayRate);
                slot.FadeOutElapsed += fixedDt;
                if (slot.FadeOutElapsed >= slot.BlendOutDuration) {
                    FlushMontageNotifyStates(slot, true, false);
                    slot.Active = false;
                    slot.FadingOut = false;
                    slot.SectionInertializer.Active = false;
                }
                continue;
            }

            double remainingAdvance = static_cast<double>(fixedDt) * static_cast<double>(slot.PlayRate);
            int guardHops = 0;
            while (remainingAdvance > 1e-7 && slot.Active && guardHops < 8) {
                ++guardHops;
                if (slot.CurrentSectionIndex < 0 ||
                    static_cast<size_t>(slot.CurrentSectionIndex) >= slot.Montage->Sections.size()) {
                    FlushMontageNotifyStates(slot, true, false);
                    slot.Active = false;
                    break;
                }
                const auto& sec = slot.Montage->Sections[static_cast<size_t>(slot.CurrentSectionIndex)];
                const double secStart = static_cast<double>(sec.StartTime);
                const double secEnd = static_cast<double>(sec.EndTime);
                const double timeToSecEnd = std::max(0.0, secEnd - slot.ClipTime);
                const double stepAdv = std::min(remainingAdvance, timeToSecEnd);

                if (stepAdv > 1e-7 && slot.Montage->RootMotionDominance) {
                    AccumulateMontageRootMotion(*slot.Montage, slot.ClipTime, stepAdv, sec.Loop, w);
                }

                const double prevStepTime = slot.ClipTime;
                slot.ClipTime += stepAdv;
                remainingAdvance -= stepAdv;
                UpdateMontageNotifyStates(slot, prevStepTime, slot.ClipTime);

                if (slot.ClipTime >= secEnd - 1e-6) {
                    const std::string& nextName = (static_cast<size_t>(slot.CurrentSectionIndex) < slot.NextSectionOverrides.size())
                        ? slot.NextSectionOverrides[static_cast<size_t>(slot.CurrentSectionIndex)]
                        : sec.NextSectionName;
                    if (!nextName.empty()) {
                        const int32_t nextIdx = slot.Montage->FindSectionIndex(nextName);
                        if (nextIdx >= 0) {
                            const double nextStart = static_cast<double>(slot.Montage->Sections[static_cast<size_t>(nextIdx)].StartTime);
                            // Flush any open window when chaining backward or non-contiguously
                            if (std::abs(nextStart - slot.ClipTime) > 1e-4) {
                                FlushMontageNotifyStates(slot, false, false);
                            }
                            slot.CurrentSectionIndex = nextIdx;
                            slot.ClipTime = nextStart;
                            continue;
                        }
                    }
                    if (sec.Loop) {
                        FlushMontageNotifyStates(slot, false, false);
                        slot.ClipTime = secStart;
                        continue;
                    }
                    FlushMontageNotifyStates(slot, false, false);
                    slot.Active = false;
                    slot.SectionInertializer.Active = false;
                    break;
                }
            }
        }
    }

    AnimatorInstanceState::LinkedLayerSlotState::LinkedLayerSlotState() = default;
    AnimatorInstanceState::LinkedLayerSlotState::~LinkedLayerSlotState() = default;
    AnimatorInstanceState::LinkedLayerSlotState::LinkedLayerSlotState(LinkedLayerSlotState&& other) noexcept = default;
    AnimatorInstanceState::LinkedLayerSlotState&
    AnimatorInstanceState::LinkedLayerSlotState::operator=(LinkedLayerSlotState&& other) noexcept = default;

    AnimatorInstanceState::LinkedLayerSlotState::LinkedLayerSlotState(const LinkedLayerSlotState& other)
        : Active(other.Active),
          FadingOut(other.FadingOut),
          SlotName(other.SlotName),
          SubProgram(other.SubProgram),
          SubScratch(other.SubScratch),
          BlendOutDuration(other.BlendOutDuration),
          FadeOutElapsed(other.FadeOutElapsed),
          SwapInertializer(other.SwapInertializer),
          LastCompositedPose(other.LastCompositedPose),
          LastCompositedCurves(other.LastCompositedCurves) {
        if (other.SubState) {
            SubState = std::make_unique<AnimatorInstanceState>(*other.SubState);
        }
    }

    AnimatorInstanceState::LinkedLayerSlotState&
    AnimatorInstanceState::LinkedLayerSlotState::operator=(const LinkedLayerSlotState& other) {
        if (this == &other) return *this;
        Active = other.Active;
        FadingOut = other.FadingOut;
        SlotName = other.SlotName;
        SubProgram = other.SubProgram;
        SubScratch = other.SubScratch;
        BlendOutDuration = other.BlendOutDuration;
        FadeOutElapsed = other.FadeOutElapsed;
        SwapInertializer = other.SwapInertializer;
        LastCompositedPose = other.LastCompositedPose;
        LastCompositedCurves = other.LastCompositedCurves;
        if (other.SubState) {
            SubState = std::make_unique<AnimatorInstanceState>(*other.SubState);
        } else {
            SubState.reset();
        }
        return *this;
    }

    void AnimatorInstanceState::ForwardParametersToLinkedLayer(LinkedLayerSlotState& slot, bool forwardTriggers) const {
        if (!m_Program || !slot.Active || !slot.SubState || !slot.SubProgram) return;
        for (const auto& param : m_Program->Parameters) {
            switch (param.Type) {
                case AnimatorParameterType::Float:
                    if (param.TypedSlotIndex < m_FloatValues.size()) {
                        slot.SubState->SetFloat(param.Name, m_FloatValues[param.TypedSlotIndex]);
                    }
                    break;
                case AnimatorParameterType::Int:
                    if (param.TypedSlotIndex < m_IntValues.size()) {
                        slot.SubState->SetInt(param.Name, m_IntValues[param.TypedSlotIndex]);
                    }
                    break;
                case AnimatorParameterType::Bool:
                    if (param.TypedSlotIndex < m_BoolValues.size()) {
                        slot.SubState->SetBool(param.Name, m_BoolValues[param.TypedSlotIndex] != 0u);
                    }
                    break;
                case AnimatorParameterType::Trigger:
                    if (forwardTriggers && param.TypedSlotIndex < m_TriggerFlags.size() &&
                        m_TriggerFlags[param.TypedSlotIndex] != 0u) {
                        slot.SubState->SetTrigger(param.Name);
                    }
                    break;
            }
        }
    }

    bool AnimatorInstanceState::LinkLayerProgram(const std::string& slotName,
                                                 std::shared_ptr<const CompiledControllerProgram> subProgram,
                                                 float blendSeconds,
                                                 std::string* outDiagnostic) {
        auto fail = [&](const std::string& msg) {
            if (outDiagnostic) *outDiagnostic = msg;
            return false;
        };
        if (outDiagnostic) outDiagnostic->clear();

        if (!m_Program || !m_Program->Rig) {
            return fail("AnimatorInstanceState is not initialized");
        }
        if (slotName.empty()) {
            return fail("Linked layer slot name cannot be empty");
        }
        if (!subProgram || !subProgram->Rig) {
            return fail("Linked sub-program must be non-null with a valid Rig");
        }
        const int32_t slotIdx = m_Program->FindLinkedLayerSlotIndex(slotName);
        if (slotIdx < 0 || static_cast<size_t>(slotIdx) >= m_LinkedSlotStates.size()) {
            return fail("Linked layer slot not found: " + slotName);
        }
        const auto& slotDef = m_Program->LinkedLayerSlots[static_cast<size_t>(slotIdx)];
        if (!m_Program->RigSignature.empty() && !subProgram->RigSignature.empty() &&
            m_Program->RigSignature != subProgram->RigSignature) {
            return fail("Incompatible RigSignature for linked layer slot '" + slotName + "'");
        }
        if (!slotDef.InterfaceName.empty() && subProgram->ImplementsInterfaceName != slotDef.InterfaceName) {
            return fail("Linked sub-program interface '" + subProgram->ImplementsInterfaceName +
                        "' does not implement required '" + slotDef.InterfaceName + "'");
        }
        for (const auto& reqParam : slotDef.ExpectedParameters) {
            if (subProgram->FindParameterIndex(reqParam) < 0) {
                return fail("Linked sub-program missing expected interface parameter '" + reqParam + "'");
            }
        }

        auto& slot = m_LinkedSlotStates[static_cast<size_t>(slotIdx)];
        const bool wasActive = slot.Active && slot.SubState && slot.SubProgram;
        if (!slot.SubState) {
            slot.SubState = std::make_unique<AnimatorInstanceState>();
        }
        slot.Active = true;
        slot.FadingOut = false;
        slot.BlendOutDuration = 0.0f;
        slot.FadeOutElapsed = 0.0f;
        slot.SubProgram = std::move(subProgram);
        slot.SubState->Initialize(slot.SubProgram);
        ForwardParametersToLinkedLayer(slot, false);
        const size_t boneCount = m_Program->Rig->GetBoneCount();
        const size_t curveCount = m_Program->CurveNames.size();
        slot.SubScratch.EnsureCapacity(std::max<uint32_t>(4u, slot.SubProgram->RequiredPoseRegisters),
                                       static_cast<uint32_t>(boneCount),
                                       static_cast<uint32_t>(std::max(curveCount, slot.SubProgram->CurveNames.size())),
                                       slot.SubProgram->Ops.size());
        slot.SubState->EvaluateCurrentPose();

        const bool canInertializeFirstLink = (!wasActive && m_FinalLocalPose.GetBoneCount() == boneCount);
        if ((wasActive || canInertializeFirstLink) && blendSeconds > 1e-5f && std::isfinite(blendSeconds)) {
            const AnimationPose& targetPose = slot.SubState->GetCurrentPose();
            const auto& targetCurves = slot.SubState->GetCurveValues();
            auto& in = slot.SwapInertializer;
            in.Active = true;
            in.Elapsed = 0.0f;
            in.Duration = blendSeconds;
            const AnimationPose& sourcePose = wasActive ? slot.LastCompositedPose : m_FinalLocalPose;
            const auto& sourceCurves = wasActive ? slot.LastCompositedCurves : m_FinalCurves;
            for (size_t b = 0; b < boneCount && b < in.TransX0.size(); ++b) {
                const BoneTransform& oldXf = (b < sourcePose.Transforms.size())
                    ? sourcePose.Transforms[b]
                    : m_Program->BindPoseTransforms[b];
                const BoneTransform& newXf = (b < targetPose.Transforms.size())
                    ? targetPose.Transforms[b]
                    : m_Program->BindPoseTransforms[b];
                in.TransX0[b] = oldXf.Translation - newXf.Translation;
                in.TransV0[b] = glm::vec3(0.0f);
                in.RotX0[b] = Detail::QuatLogDiff(oldXf.Rotation, newXf.Rotation);
                in.RotV0[b] = glm::vec3(0.0f);
                in.ScaleX0[b] = oldXf.Scale - newXf.Scale;
                in.ScaleV0[b] = glm::vec3(0.0f);
            }
            for (size_t c = 0; c < curveCount && c < in.CurveX0.size(); ++c) {
                const float oldC = (c < sourceCurves.size()) ? sourceCurves[c] : 0.0f;
                const float newC = (c < targetCurves.size()) ? targetCurves[c] : 0.0f;
                in.CurveX0[c] = oldC - newC;
                in.CurveV0[c] = 0.0f;
            }
        } else {
            slot.SwapInertializer.Active = false;
            slot.SwapInertializer.Elapsed = 0.0f;
        }
        return true;
    }

    bool AnimatorInstanceState::UnlinkLayerProgram(const std::string& slotName, float blendSeconds) {
        if (!m_Program || slotName.empty()) return false;
        const int32_t slotIdx = m_Program->FindLinkedLayerSlotIndex(slotName);
        if (slotIdx < 0 || static_cast<size_t>(slotIdx) >= m_LinkedSlotStates.size()) return false;
        auto& slot = m_LinkedSlotStates[static_cast<size_t>(slotIdx)];
        if (!slot.Active || !slot.SubProgram) return false;
        if (blendSeconds <= 1e-5f || !std::isfinite(blendSeconds)) {
            slot.Active = false;
            slot.FadingOut = false;
            slot.FadeOutElapsed = 0.0f;
            slot.BlendOutDuration = 0.0f;
            slot.SwapInertializer.Active = false;
            slot.SubProgram.reset();
        } else {
            slot.FadingOut = true;
            slot.BlendOutDuration = blendSeconds;
            slot.FadeOutElapsed = 0.0f;
        }
        return true;
    }

    bool AnimatorInstanceState::IsLayerLinked(const std::string& slotName) const noexcept {
        if (!m_Program || slotName.empty()) return false;
        const int32_t slotIdx = m_Program->FindLinkedLayerSlotIndex(slotName);
        if (slotIdx < 0 || static_cast<size_t>(slotIdx) >= m_LinkedSlotStates.size()) return false;
        const auto& slot = m_LinkedSlotStates[static_cast<size_t>(slotIdx)];
        return slot.Active && !slot.FadingOut && slot.SubProgram != nullptr;
    }

    std::string AnimatorInstanceState::GetLinkedLayerCurrentStateName(const std::string& slotName) const {
        if (!m_Program || slotName.empty()) return {};
        const int32_t slotIdx = m_Program->FindLinkedLayerSlotIndex(slotName);
        if (slotIdx < 0 || static_cast<size_t>(slotIdx) >= m_LinkedSlotStates.size()) return {};
        const auto& slot = m_LinkedSlotStates[static_cast<size_t>(slotIdx)];
        if (!slot.Active || slot.FadingOut || !slot.SubState) return {};
        return slot.SubState->GetCurrentStateName();
    }

} // namespace Kite
