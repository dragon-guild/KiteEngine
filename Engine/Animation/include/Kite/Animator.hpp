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

#pragma once
#include <Kite/Export.hpp>
#include <Kite/Skeleton.hpp>
#include <Kite/AnimationClip.hpp>
#include <Kite/AnimationPose.hpp>
#include <Kite/AnimationStateMachine.hpp>
#include <memory>
#include <vector>
#include <functional>
#include <cstdint>

namespace Kite {

    class Animator {
    public:
        Animator() = default;
        KITE_API explicit Animator(std::shared_ptr<const Skeleton> skeleton);

        KITE_API void SetSkeleton(std::shared_ptr<const Skeleton> skeleton);
        const std::shared_ptr<const Skeleton>& GetSkeleton() const { return m_Skeleton; }

        KITE_API void SetStateMachine(std::shared_ptr<AnimationStateMachine> stateMachine);
        const std::shared_ptr<AnimationStateMachine>& GetStateMachine() const { return m_StateMachine; }
        std::shared_ptr<AnimationStateMachine>& GetStateMachine() { return m_StateMachine; }
        KITE_API const std::shared_ptr<const CompiledControllerProgram>& GetCompiledProgram() const;
        KITE_API uint32_t GetInstanceGeneration() const;

        // Convenience parameter setters passing through to state machine
        KITE_API void SetFloat(const std::string& name, float value);
        KITE_API float GetFloat(const std::string& name, float defaultVal = 0.0f) const;

        KITE_API void SetInt(const std::string& name, int32_t value);
        KITE_API int32_t GetInt(const std::string& name, int32_t defaultVal = 0) const;

        KITE_API void SetBool(const std::string& name, bool value);
        KITE_API bool GetBool(const std::string& name, bool defaultVal = false) const;

        KITE_API void SetTrigger(const std::string& name);
        KITE_API bool PeekTrigger(const std::string& name) const;
        KITE_API bool CheckAndConsumeTrigger(const std::string& name);

        KITE_API void DeclareParameter(const ParameterDefinition& param);
        KITE_API const ParameterDefinition* GetParameterDeclaration(const std::string& nameOrId) const;
        KITE_API bool RenameParameter(const std::string& oldName, const std::string& newName);

        KITE_API const std::string& GetCurrentStateName() const;
        KITE_API bool IsTransitioning() const;

        // Reset state machine to initial state
        KITE_API void Reset();

        // Create independent runtime clone
        KITE_API std::shared_ptr<Animator> Clone(std::string* diagnostic = nullptr) const;

        // One-shot action commands & committed fixed-tick events / root motion
        KITE_API ActionCommandResult TriggerAction(const std::string& nameOrId);
        KITE_API ActionCommandResult CancelAction(uint64_t handle);
        KITE_API bool IsActionActive(uint64_t handle = 0) const;
        KITE_API ActionCommandResult MontagePlay(std::shared_ptr<const CompiledMontage> montage,
                                                 const std::string& startSection = "",
                                                 float playRate = 1.0f,
                                                 float blendInOverride = -1.0f);
        KITE_API ActionCommandResult MontageStop(uint64_t handle, float blendOutOverride = -1.0f);
        KITE_API bool MontageJumpToSection(uint64_t handle, const std::string& sectionName, bool inertialize = true);
        KITE_API bool MontageSetNextSection(uint64_t handle, const std::string& sectionName, const std::string& nextSectionName);
        KITE_API bool IsMontageActive(uint64_t handle = 0) const;
        KITE_API std::string GetMontageCurrentSection(uint64_t handle) const;
        KITE_API float GetMontagePosition(uint64_t handle) const;
        KITE_API bool LinkLayerProgram(const std::string& slotName,
                                       std::shared_ptr<const CompiledControllerProgram> subProgram,
                                       float blendSeconds = 0.15f,
                                       std::string* outDiagnostic = nullptr);
        KITE_API bool UnlinkLayerProgram(const std::string& slotName, float blendSeconds = 0.15f);
        KITE_API bool IsLayerLinked(const std::string& slotName) const noexcept;
        KITE_API std::string GetLinkedLayerCurrentStateName(const std::string& slotName) const;
        KITE_API void SetMotionMatchQuery(const PoseSearchQuery& query);
        KITE_API PoseSearchResult GetLastMotionMatchResult() const noexcept;
        KITE_API int32_t GetMotionMatchActiveClipIndex() const noexcept;
        KITE_API float GetMotionMatchActiveTime() const noexcept;
        KITE_API bool SampleStateAtTime(const std::string& stateName, float timeSeconds, AnimationPose& outPose) const;
        KITE_API const std::vector<AnimationEventOccurrence>& GetCommittedEvents() const;
        KITE_API void ClearCommittedEvents();
        KITE_API bool DidEventsOverflow() const;
        KITE_API const std::vector<AnimationNotifyStateEvent>& GetCommittedNotifyStateEvents() const;
        KITE_API void ClearCommittedNotifyStateEvents();
        KITE_API RootMotionDelta ConsumeRootMotionDelta();
        KITE_API const RootMotionDelta& GetLastRootMotionDelta() const;
        KITE_API const RootMotionStepInfo& GetLastRootMotionStepInfo() const noexcept;
        KITE_API bool GetLastRootMotionClip(const AnimationClip*& outClip,
                                            int32_t& outLocChannel,
                                            BoneTransform& outLocBindTransform) const noexcept;
        KITE_API float ComputePredictedRootMotionYaw(float lookAheadSeconds) const noexcept;
        KITE_API const CompiledClipEntry* GetClipEntry(int32_t clipIndex) const noexcept;
        KITE_API bool ApplyPostEvaluationModifier(const std::function<bool(AnimationPose&, const Skeleton&, const std::vector<size_t>&)>& modifier);

        // Update animation logic, evaluate state transitions and bone palettes
        KITE_API void Update(float dt);
        KITE_API void UpdateAndPrune(float dt, PoseEvalScratch& scratch, uint8_t currentLOD = 0);
        KITE_API void ExecuteActiveOps(PoseEvalScratch& scratch, uint32_t activeBoneCount = 0,
                              const BoneLODPlan* lodPlan = nullptr,
                              const PoseEvalContext* evalContext = nullptr);
        KITE_API void SampleActiveCurvesOnly(PoseEvalScratch& scratch);

        KITE_API const AnimationPose& GetCurrentPose() const;
        KITE_API const std::vector<glm::mat4>& GetGlobalMatrices() const;
        KITE_API const std::vector<glm::mat4>& GetSkinningMatrices() const;
        KITE_API float GetCurveValue(const std::string& name, float defaultVal = 0.0f) const;
        KITE_API const std::vector<float>& GetCurveValues() const;
        KITE_API void CaptureSnapshot(AnimatorStateSnapshot& outSnapshot) const;
        KITE_API bool RestoreSnapshot(const AnimatorStateSnapshot& snapshot, bool inertializeSnap = false, float inertializeDuration = 0.2f);
        KITE_API AnimatorStateSnapshot CaptureDebugSnapshot() const;

    private:
        std::shared_ptr<const Skeleton> m_Skeleton;
        std::shared_ptr<AnimationStateMachine> m_StateMachine;

        AnimationPose m_FallbackPose;
        std::vector<glm::mat4> m_FallbackGlobalMatrices;
        std::vector<glm::mat4> m_FallbackSkinningMatrices;
    };

}
