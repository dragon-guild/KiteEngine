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

#include <Kite/Animator.hpp>

namespace Kite {

    Animator::Animator(std::shared_ptr<const Skeleton> skeleton)
        : m_Skeleton(std::move(skeleton)) {
        if (m_Skeleton) {
            m_FallbackPose.InitFromSkeletonBindPose(*m_Skeleton);
            m_FallbackPose.ComputeGlobalMatrices(*m_Skeleton, m_FallbackGlobalMatrices);
            m_FallbackPose.ComputeSkinningMatrices(*m_Skeleton, m_FallbackSkinningMatrices);
        }
    }

    void Animator::SetSkeleton(std::shared_ptr<const Skeleton> skeleton) {
        m_Skeleton = std::move(skeleton);
        if (m_Skeleton) {
            m_FallbackPose.InitFromSkeletonBindPose(*m_Skeleton);
            m_FallbackPose.ComputeGlobalMatrices(*m_Skeleton, m_FallbackGlobalMatrices);
            m_FallbackPose.ComputeSkinningMatrices(*m_Skeleton, m_FallbackSkinningMatrices);
        }
    }

    void Animator::SetStateMachine(std::shared_ptr<AnimationStateMachine> stateMachine) {
        m_StateMachine = std::move(stateMachine);
        if (m_StateMachine && m_Skeleton && !m_StateMachine->HasCompiledProgram()) {
            m_StateMachine->SetResourceRig(m_Skeleton);
            m_StateMachine->Update(0, *m_Skeleton);
        }
    }

    const std::shared_ptr<const CompiledControllerProgram>& Animator::GetCompiledProgram() const {
        static const std::shared_ptr<const CompiledControllerProgram> s_Empty;
        return m_StateMachine ? m_StateMachine->GetCompiledProgram() : s_Empty;
    }

    uint32_t Animator::GetInstanceGeneration() const {
        return m_StateMachine ? m_StateMachine->GetInstanceState().GetGeneration() : 1u;
    }

    ActionCommandResult Animator::TriggerAction(const std::string& nameOrId) {
        return m_StateMachine ? m_StateMachine->TriggerAction(nameOrId)
                              : ActionCommandResult{ ActionCommandStatus::RejectedInvalidState, 0, 0, -1, "No active state machine" };
    }

    ActionCommandResult Animator::CancelAction(uint64_t handle) {
        return m_StateMachine ? m_StateMachine->CancelAction(handle)
                              : ActionCommandResult{ ActionCommandStatus::RejectedInvalidState, 0, 0, -1, "No active state machine" };
    }

    bool Animator::IsActionActive(uint64_t handle) const {
        return m_StateMachine ? m_StateMachine->IsActionActive(handle) : false;
    }

    ActionCommandResult Animator::MontagePlay(std::shared_ptr<const CompiledMontage> montage,
                                              const std::string& startSection,
                                              float playRate,
                                              float blendInOverride) {
        if (m_StateMachine) return m_StateMachine->MontagePlay(std::move(montage), startSection, playRate, blendInOverride);
        return { ActionCommandStatus::RejectedInvalidState, 0, 0, -1, "Animator has no state machine" };
    }

    ActionCommandResult Animator::MontageStop(uint64_t handle, float blendOutOverride) {
        if (m_StateMachine) return m_StateMachine->MontageStop(handle, blendOutOverride);
        return { ActionCommandStatus::RejectedInvalidState, 0, 0, -1, "Animator has no state machine" };
    }

    bool Animator::MontageJumpToSection(uint64_t handle, const std::string& sectionName, bool inertialize) {
        return m_StateMachine ? m_StateMachine->MontageJumpToSection(handle, sectionName, inertialize) : false;
    }

    bool Animator::MontageSetNextSection(uint64_t handle, const std::string& sectionName, const std::string& nextSectionName) {
        return m_StateMachine ? m_StateMachine->MontageSetNextSection(handle, sectionName, nextSectionName) : false;
    }

    bool Animator::IsMontageActive(uint64_t handle) const {
        return m_StateMachine ? m_StateMachine->IsMontageActive(handle) : false;
    }

    std::string Animator::GetMontageCurrentSection(uint64_t handle) const {
        return m_StateMachine ? m_StateMachine->GetMontageCurrentSection(handle) : std::string{};
    }

    float Animator::GetMontagePosition(uint64_t handle) const {
        return m_StateMachine ? m_StateMachine->GetMontagePosition(handle) : 0.0f;
    }

    bool Animator::LinkLayerProgram(const std::string& slotName,
                                    std::shared_ptr<const CompiledControllerProgram> subProgram,
                                    float blendSeconds,
                                    std::string* outDiagnostic) {
        if (m_StateMachine) {
            return m_StateMachine->LinkLayerProgram(slotName, std::move(subProgram), blendSeconds, outDiagnostic);
        }
        if (outDiagnostic) *outDiagnostic = "Animator has no state machine";
        return false;
    }

    bool Animator::UnlinkLayerProgram(const std::string& slotName, float blendSeconds) {
        return m_StateMachine ? m_StateMachine->UnlinkLayerProgram(slotName, blendSeconds) : false;
    }

    bool Animator::IsLayerLinked(const std::string& slotName) const noexcept {
        return m_StateMachine ? m_StateMachine->IsLayerLinked(slotName) : false;
    }

    std::string Animator::GetLinkedLayerCurrentStateName(const std::string& slotName) const {
        return m_StateMachine ? m_StateMachine->GetLinkedLayerCurrentStateName(slotName) : std::string{};
    }

    void Animator::SetMotionMatchQuery(const PoseSearchQuery& query) {
        if (m_StateMachine) {
            m_StateMachine->SetMotionMatchQuery(query);
        }
    }

    PoseSearchResult Animator::GetLastMotionMatchResult() const noexcept {
        return m_StateMachine ? m_StateMachine->GetLastMotionMatchResult() : PoseSearchResult{};
    }

    int32_t Animator::GetMotionMatchActiveClipIndex() const noexcept {
        return m_StateMachine ? m_StateMachine->GetMotionMatchActiveClipIndex() : -1;
    }

    float Animator::GetMotionMatchActiveTime() const noexcept {
        return m_StateMachine ? m_StateMachine->GetMotionMatchActiveTime() : 0.0f;
    }

    bool Animator::SampleStateAtTime(const std::string& stateName, float timeSeconds, AnimationPose& outPose) const {
        return m_StateMachine ? m_StateMachine->SampleStateAtTime(stateName, timeSeconds, outPose) : false;
    }

    const std::vector<AnimationEventOccurrence>& Animator::GetCommittedEvents() const {
        static const std::vector<AnimationEventOccurrence> s_Empty;
        return m_StateMachine ? m_StateMachine->GetCommittedEvents() : s_Empty;
    }

    void Animator::ClearCommittedEvents() {
        if (m_StateMachine) m_StateMachine->ClearCommittedEvents();
    }

    bool Animator::DidEventsOverflow() const {
        return m_StateMachine ? m_StateMachine->DidEventsOverflow() : false;
    }

    const std::vector<AnimationNotifyStateEvent>& Animator::GetCommittedNotifyStateEvents() const {
        static const std::vector<AnimationNotifyStateEvent> s_Empty;
        return m_StateMachine ? m_StateMachine->GetCommittedNotifyStateEvents() : s_Empty;
    }

    void Animator::ClearCommittedNotifyStateEvents() {
        if (m_StateMachine) m_StateMachine->ClearCommittedNotifyStateEvents();
    }

    RootMotionDelta Animator::ConsumeRootMotionDelta() {
        return m_StateMachine ? m_StateMachine->ConsumeRootMotionDelta() : RootMotionDelta{};
    }

    const RootMotionDelta& Animator::GetLastRootMotionDelta() const {
        static const RootMotionDelta s_Empty;
        return m_StateMachine ? m_StateMachine->GetLastRootMotionDelta() : s_Empty;
    }

    const RootMotionStepInfo& Animator::GetLastRootMotionStepInfo() const noexcept {
        static const RootMotionStepInfo s_Empty{};
        return m_StateMachine ? m_StateMachine->GetLastRootMotionStepInfo() : s_Empty;
    }

    const CompiledClipEntry* Animator::GetClipEntry(int32_t clipIndex) const noexcept {
        return m_StateMachine ? m_StateMachine->GetClipEntry(clipIndex) : nullptr;
    }

    bool Animator::GetLastRootMotionClip(const AnimationClip*& outClip,
                                         int32_t& outLocChannel,
                                         BoneTransform& outLocBindTransform) const noexcept {
        if (m_StateMachine) {
            return m_StateMachine->GetLastRootMotionClip(outClip, outLocChannel, outLocBindTransform);
        }
        outClip = nullptr;
        outLocChannel = -1;
        return false;
    }

    float Animator::ComputePredictedRootMotionYaw(float lookAheadSeconds) const noexcept {
        return m_StateMachine ? m_StateMachine->ComputePredictedRootMotionYaw(lookAheadSeconds) : 0.0f;
    }

    bool Animator::ApplyPostEvaluationModifier(
        const std::function<bool(AnimationPose&, const Skeleton&, const std::vector<size_t>&)>& modifier) {
        if (m_StateMachine) return m_StateMachine->ApplyPostEvaluationModifier(modifier);
        if (!modifier || !m_Skeleton) return false;
        std::vector<size_t> order;
        if (!m_Skeleton->BuildEvaluationOrder(order)) return false;
        if (!modifier(m_FallbackPose, *m_Skeleton, order)) return false;
        return m_FallbackPose.ComputeGlobalMatricesWithOrder(*m_Skeleton, order, m_FallbackGlobalMatrices) &&
               m_FallbackPose.ComputeSkinningMatrices(*m_Skeleton, m_FallbackSkinningMatrices);
    }

    void Animator::SetFloat(const std::string& name, float value) {
        if (m_StateMachine) {
            m_StateMachine->SetFloat(name, value);
        }
    }

    float Animator::GetFloat(const std::string& name, float defaultVal) const {
        return m_StateMachine ? m_StateMachine->GetFloat(name, defaultVal) : defaultVal;
    }

    void Animator::SetInt(const std::string& name, int32_t value) {
        if (m_StateMachine) {
            m_StateMachine->SetInt(name, value);
        }
    }

    int32_t Animator::GetInt(const std::string& name, int32_t defaultVal) const {
        return m_StateMachine ? m_StateMachine->GetInt(name, defaultVal) : defaultVal;
    }

    void Animator::SetBool(const std::string& name, bool value) {
        if (m_StateMachine) {
            m_StateMachine->SetBool(name, value);
        }
    }

    bool Animator::GetBool(const std::string& name, bool defaultVal) const {
        return m_StateMachine ? m_StateMachine->GetBool(name, defaultVal) : defaultVal;
    }

    void Animator::SetTrigger(const std::string& name) {
        if (m_StateMachine) {
            m_StateMachine->SetTrigger(name);
        }
    }

    bool Animator::PeekTrigger(const std::string& name) const {
        return m_StateMachine ? m_StateMachine->PeekTrigger(name) : false;
    }

    bool Animator::CheckAndConsumeTrigger(const std::string& name) {
        return m_StateMachine ? m_StateMachine->CheckAndConsumeTrigger(name) : false;
    }

    void Animator::DeclareParameter(const ParameterDefinition& param) {
        if (m_StateMachine) {
            m_StateMachine->DeclareParameter(param);
        }
    }

    const ParameterDefinition* Animator::GetParameterDeclaration(const std::string& nameOrId) const {
        return m_StateMachine ? m_StateMachine->GetParameterDeclaration(nameOrId) : nullptr;
    }

    bool Animator::RenameParameter(const std::string& oldName, const std::string& newName) {
        return m_StateMachine ? m_StateMachine->RenameParameter(oldName, newName) : false;
    }

    const std::string& Animator::GetCurrentStateName() const {
        static const std::string s_Empty;
        return m_StateMachine ? m_StateMachine->GetCurrentStateName() : s_Empty;
    }

    bool Animator::IsTransitioning() const {
        return m_StateMachine ? m_StateMachine->IsTransitioning() : false;
    }

    void Animator::Reset() {
        if (m_StateMachine) {
            m_StateMachine->Reset();
        }
    }

    std::shared_ptr<Animator> Animator::Clone(std::string* diagnostic) const {
        // Share the immutable Skeleton flyweight; only runtime state machine cursors/parameters are copied.
        auto clone = std::make_shared<Animator>(m_Skeleton);
        if (m_StateMachine) {
            auto stateMachine = m_StateMachine->Clone(diagnostic);
            if (!stateMachine) return nullptr;
            clone->SetStateMachine(std::move(stateMachine));
            if (clone->m_Skeleton && !clone->m_StateMachine->HasCompiledProgram()) {
                clone->Update(0);
            }
        }
        if (diagnostic) diagnostic->clear();
        return clone;
    }

    void Animator::Update(float dt) {
        if (m_StateMachine && m_Skeleton) {
            m_StateMachine->Update(dt, *m_Skeleton);
        }
    }

    void Animator::UpdateAndPrune(float dt, PoseEvalScratch& scratch, uint8_t currentLOD) {
        if (m_StateMachine) {
            m_StateMachine->UpdateAndPrune(dt, scratch, currentLOD);
        }
    }

    void Animator::ExecuteActiveOps(PoseEvalScratch& scratch, uint32_t activeBoneCount,
                                    const BoneLODPlan* lodPlan,
                                    const PoseEvalContext* evalContext) {
        if (m_StateMachine) {
            m_StateMachine->ExecuteActiveOps(scratch, activeBoneCount, lodPlan, evalContext);
        }
    }

    void Animator::SampleActiveCurvesOnly(PoseEvalScratch& scratch) {
        if (m_StateMachine) {
            m_StateMachine->SampleActiveCurvesOnly(scratch);
        }
    }

    const AnimationPose& Animator::GetCurrentPose() const {
        if (m_StateMachine) {
            return m_StateMachine->GetCurrentPose();
        }
        return m_FallbackPose;
    }

    const std::vector<glm::mat4>& Animator::GetGlobalMatrices() const {
        if (m_StateMachine) {
            return m_StateMachine->GetGlobalMatrices();
        }
        return m_FallbackGlobalMatrices;
    }

    const std::vector<glm::mat4>& Animator::GetSkinningMatrices() const {
        if (m_StateMachine) {
            return m_StateMachine->GetSkinningMatrices();
        }
        return m_FallbackSkinningMatrices;
    }

    float Animator::GetCurveValue(const std::string& name, float defaultVal) const {
        return m_StateMachine ? m_StateMachine->GetCurveValue(name, defaultVal) : defaultVal;
    }

    const std::vector<float>& Animator::GetCurveValues() const {
        static const std::vector<float> s_Empty;
        return m_StateMachine ? m_StateMachine->GetCurveValues() : s_Empty;
    }

    void Animator::CaptureSnapshot(AnimatorStateSnapshot& outSnapshot) const {
        if (m_StateMachine) {
            m_StateMachine->CaptureSnapshot(outSnapshot);
        } else {
            outSnapshot = AnimatorStateSnapshot{};
        }
    }

    bool Animator::RestoreSnapshot(const AnimatorStateSnapshot& snapshot,
                                   bool inertializeSnap,
                                   float inertializeDuration) {
        return m_StateMachine ? m_StateMachine->RestoreSnapshot(snapshot, inertializeSnap, inertializeDuration) : false;
    }

    AnimatorStateSnapshot Animator::CaptureDebugSnapshot() const {
        return m_StateMachine ? m_StateMachine->CaptureDebugSnapshot() : AnimatorStateSnapshot{};
    }

}
