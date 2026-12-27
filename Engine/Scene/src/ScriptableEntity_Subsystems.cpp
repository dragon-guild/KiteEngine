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

#include <Kite/ScriptableEntity.hpp>
#include <Kite/ScenePluginContractBridge.hpp>
#include <Kite/Scene.hpp>
#include <Kite/Navigation/NavigationWorld.hpp>
#include <Kite/NavigationComponents.hpp>
#include <Kite/ScenePhysicsBridge.hpp>
#include <Kite/ScenePhysicsQueries.hpp>
#include <Kite/DestructibleComponent.hpp>
#include <Kite/SceneDestructionSystem.hpp>
#include <Kite/Components.hpp>
#include <Kite/PhysicsComponents.hpp>
#include <Kite/AnimationClip.hpp>
#include <Kite/AnimationComponents.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/ScriptComponents.hpp>
#include <Kite/VFXComponents.hpp>
#include <Kite/SceneCommandBuffer.hpp>
#include <Kite/SceneVFXSystem.hpp>
#include <Kite/SceneScheduler.hpp>
#include <Kite/AudioEngine.hpp>
#include <Kite/DynamicMaterialInstance.hpp>
#include <Kite/MaterialParameterCollection.hpp>
#include <Kite/BitStream.hpp>
#include <Kite/NetworkSession.hpp>
#include <Kite/SceneReplicationManager.hpp>
#include <cassert>

namespace Kite {


    Navigation::NavPathResult ScriptableEntity::FindNavPath(
        const glm::vec3& start,
        const glm::vec3& end,
        uint32_t agentTypeId,
        const Navigation::NavQueryFilter& filter,
        const glm::vec3& halfExtents) const {
        auto* scene = m_Entity.GetScene();
        const auto* navWorld = scene ? scene->GetNavigationWorld() : nullptr;
        if (!navWorld) {
            return {};
        }
        return navWorld->FindPath(agentTypeId, start, end, filter, halfExtents);
    }

    Navigation::NavRaycastHit ScriptableEntity::RaycastNavMesh(
        const glm::vec3& start,
        const glm::vec3& end,
        uint32_t agentTypeId,
        const Navigation::NavQueryFilter& filter,
        const glm::vec3& halfExtents) const {
        auto* scene = m_Entity.GetScene();
        const auto* navWorld = scene ? scene->GetNavigationWorld() : nullptr;
        if (!navWorld) {
            return {};
        }
        return navWorld->RaycastNavMesh(agentTypeId, start, end, filter, halfExtents);
    }

    Navigation::NavPointSample ScriptableEntity::SampleNavMeshPoint(
        const glm::vec3& point,
        uint32_t agentTypeId,
        const Navigation::NavQueryFilter& filter,
        const glm::vec3& halfExtents) const {
        auto* scene = m_Entity.GetScene();
        const auto* navWorld = scene ? scene->GetNavigationWorld() : nullptr;
        if (!navWorld) {
            return {};
        }
        return navWorld->FindNearestPoint(agentTypeId, point, filter, halfExtents);
    }

    bool ScriptableEntity::SetNavDestination(const glm::vec3& target) {
        if (!m_Entity || !m_Entity.HasComponent<NavAgentComponent>()) {
            return false;
        }
        if (!std::isfinite(target.x) || !std::isfinite(target.y) || !std::isfinite(target.z)) {
            return false;
        }
        auto& agent = m_Entity.GetComponent<NavAgentComponent>();
        agent.Destination = target;
        agent.HasDestination = true;
        agent.HasSubmittedDestination = false;
        agent.PathCompleteEmitted = false;
        agent.PathFailedEmitted = false;
        return true;
    }

    bool ScriptableEntity::StopNavAgent() {
        if (!m_Entity || !m_Entity.HasComponent<NavAgentComponent>()) {
            return false;
        }
        auto& agent = m_Entity.GetComponent<NavAgentComponent>();
        agent.HasDestination = false;
        agent.HasSubmittedDestination = false;
        agent.PathCompleteEmitted = false;
        agent.PathFailedEmitted = false;
        if (auto* scene = m_Entity.GetScene()) {
            if (auto* navWorld = scene->GetNavigationWorld();
                navWorld && agent.CrowdHandle != Navigation::kInvalidCrowdAgentHandle) {
                navWorld->ResetMoveTarget(agent.CrowdHandle);
            }
        }
        return true;
    }

    Navigation::NavCrowdAgentState ScriptableEntity::GetNavAgentState() const {
        if (!m_Entity || !m_Entity.HasComponent<NavAgentComponent>()) {
            return {};
        }
        const auto& agent = m_Entity.GetComponent<NavAgentComponent>();
        if (auto* scene = m_Entity.GetScene()) {
            if (const auto* navWorld = scene->GetNavigationWorld();
                navWorld && agent.CrowdHandle != Navigation::kInvalidCrowdAgentHandle) {
                Navigation::NavCrowdAgentState liveState{};
                if (navWorld->GetAgentState(agent.CrowdHandle, liveState)) {
                    return liveState;
                }
            }
        }
        return agent.LastState;
    }

    WindSample ScriptableEntity::SampleWind(const glm::vec3& worldPos, uint32_t layerMask) const {
        if (!m_Entity) return {};
        if (const auto* scene = m_Entity.GetScene()) {
            return scene->GetWindField().Sample(worldPos, scene->GetDeterministicSimTimeSeconds(), layerMask);
        }
        return {};
    }

    TerrainSurfaceSample ScriptableEntity::SampleTerrainSurface(float worldX, float worldZ) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return {};
        return WorldQueryRegistry::SampleTerrainSurface(m_Entity.GetSceneData()->GetInstanceId(), worldX, worldZ);
    }

    SplineQuerySample ScriptableEntity::SampleSplineAtDistance(Entity splineEntity, float distance) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return {};
        const Entity target = splineEntity ? splineEntity : m_Entity;
        if (!target) return {};
        return WorldQueryRegistry::SampleSplineAtDistance(
            m_Entity.GetSceneData()->GetInstanceId(),
            static_cast<uint64_t>(target.GetUUID()),
            distance);
    }

    SplineQuerySample ScriptableEntity::ClosestPointOnSpline(Entity splineEntity, const glm::vec3& worldPos) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return {};
        const Entity target = splineEntity ? splineEntity : m_Entity;
        if (!target) return {};
        return WorldQueryRegistry::ClosestPointOnSpline(
            m_Entity.GetSceneData()->GetInstanceId(),
            static_cast<uint64_t>(target.GetUUID()),
            worldPos);
    }

    float ScriptableEntity::GetSplineLength(Entity splineEntity) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return 0.0f;
        const Entity target = splineEntity ? splineEntity : m_Entity;
        if (!target) return 0.0f;
        return WorldQueryRegistry::GetSplineLength(
            m_Entity.GetSceneData()->GetInstanceId(),
            static_cast<uint64_t>(target.GetUUID()));
    }

    SplineQuerySample ScriptableEntity::SampleSplineAtParam(Entity splineEntity, float t01) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return {};
        const Entity target = splineEntity ? splineEntity : m_Entity;
        if (!target) return {};
        return WorldQueryRegistry::SampleSplineAtParam(
            m_Entity.GetSceneData()->GetInstanceId(),
            static_cast<uint64_t>(target.GetUUID()),
            t01);
    }

    uint32_t ScriptableEntity::GetSplinePointCount(Entity splineEntity) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return 0u;
        const Entity target = splineEntity ? splineEntity : m_Entity;
        if (!target) return 0u;
        return WorldQueryRegistry::GetSplinePointCount(
            m_Entity.GetSceneData()->GetInstanceId(),
            static_cast<uint64_t>(target.GetUUID()));
    }

    SplineControlPointQuery ScriptableEntity::GetSplineControlPoint(Entity splineEntity, uint32_t index) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return {};
        const Entity target = splineEntity ? splineEntity : m_Entity;
        if (!target) return {};
        return WorldQueryRegistry::GetSplineControlPoint(
            m_Entity.GetSceneData()->GetInstanceId(),
            static_cast<uint64_t>(target.GetUUID()),
            index);
    }

    float ScriptableEntity::SampleSplineAttribute(Entity splineEntity, uint32_t attrIndex, float distance, float defaultValue) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return defaultValue;
        const Entity target = splineEntity ? splineEntity : m_Entity;
        if (!target) return defaultValue;
        return WorldQueryRegistry::SampleSplineAttribute(
            m_Entity.GetSceneData()->GetInstanceId(),
            static_cast<uint64_t>(target.GetUUID()),
            attrIndex, distance, defaultValue);
    }

    bool ScriptableEntity::ClearSplinePoints(Entity splineEntity) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return false;
        const Entity target = splineEntity ? splineEntity : m_Entity;
        if (!target) return false;
        return WorldQueryRegistry::ClearSplinePoints(
            m_Entity.GetSceneData()->GetInstanceId(),
            static_cast<uint64_t>(target.GetUUID()));
    }

    bool ScriptableEntity::AddSplinePoint(Entity splineEntity, const glm::vec3& localPos, float width, float rollDeg) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return false;
        const Entity target = splineEntity ? splineEntity : m_Entity;
        if (!target) return false;
        return WorldQueryRegistry::AddSplinePoint(
            m_Entity.GetSceneData()->GetInstanceId(),
            static_cast<uint64_t>(target.GetUUID()),
            localPos, width, rollDeg);
    }

    bool ScriptableEntity::SetSplinePoint(Entity splineEntity, uint32_t index, const glm::vec3& localPos, float width, float rollDeg) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return false;
        const Entity target = splineEntity ? splineEntity : m_Entity;
        if (!target) return false;
        return WorldQueryRegistry::SetSplinePoint(
            m_Entity.GetSceneData()->GetInstanceId(),
            static_cast<uint64_t>(target.GetUUID()),
            index, localPos, width, rollDeg);
    }

    bool ScriptableEntity::RebuildSpline(Entity splineEntity) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return false;
        const Entity target = splineEntity ? splineEntity : m_Entity;
        if (!target) return false;
        return WorldQueryRegistry::RebuildSpline(
            m_Entity.GetSceneData()->GetInstanceId(),
            static_cast<uint64_t>(target.GetUUID()));
    }

    FoliageFellResult ScriptableEntity::FellFoliageInstance(const glm::vec3& worldPos, float searchRadius) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return {};
        return WorldQueryRegistry::FellFoliageInstance(
            m_Entity.GetSceneData()->GetInstanceId(),
            worldPos,
            searchRadius);
    }

    WaterSurfaceSample ScriptableEntity::SampleWaterSurface(double worldX, double worldZ) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return {};
        return WorldQueryRegistry::SampleWaterSurfaceD(
            m_Entity.GetSceneData()->GetInstanceId(),
            worldX,
            worldZ);
    }

    WaterSurfaceSample ScriptableEntity::SampleWaterSurface(const glm::vec3& worldPos) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return {};
        const auto& origin = m_Entity.GetSceneData()->GetWorldOriginFrame().OriginD;
        return WorldQueryRegistry::SampleWaterSurfaceD(
            m_Entity.GetSceneData()->GetInstanceId(),
            origin.x + static_cast<double>(worldPos.x),
            origin.z + static_cast<double>(worldPos.z));
    }

    bool ScriptableEntity::ReportAINoiseStimulus(const glm::vec3& position, float radius,
                                                 float loudness, uint64_t sourceEntityId) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return false;
        const uint64_t srcId = sourceEntityId != 0u ? sourceEntityId : static_cast<uint64_t>(m_Entity.GetUUID());
        return WorldQueryRegistry::ReportAINoiseStimulus(
            m_Entity.GetSceneData()->GetInstanceId(), srcId, position, radius, loudness);
    }

    bool ScriptableEntity::ReportAIDamageStimulus(uint64_t victimEntityId, uint64_t attackerEntityId,
                                                  float amount, const glm::vec3& hitPosition) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return false;
        const uint64_t vicId = victimEntityId != 0u ? victimEntityId : static_cast<uint64_t>(m_Entity.GetUUID());
        return WorldQueryRegistry::ReportAIDamageStimulus(
            m_Entity.GetSceneData()->GetInstanceId(), vicId, attackerEntityId, amount, hitPosition);
    }

    bool ScriptableEntity::SetAIBlackboardFloat(const std::string& key, float value) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return false;
        return WorldQueryRegistry::SetAIBlackboardFloat(
            m_Entity.GetSceneData()->GetInstanceId(),
            static_cast<uint64_t>(m_Entity.GetUUID()), key.c_str(), value);
    }

    bool ScriptableEntity::SetAIBlackboardBool(const std::string& key, bool value) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return false;
        return WorldQueryRegistry::SetAIBlackboardBool(
            m_Entity.GetSceneData()->GetInstanceId(),
            static_cast<uint64_t>(m_Entity.GetUUID()), key.c_str(), value);
    }

    float ScriptableEntity::GetAIBlackboardFloat(const std::string& key, float defaultValue) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return defaultValue;
        float out = defaultValue;
        return WorldQueryRegistry::GetAIBlackboardFloat(
            m_Entity.GetSceneData()->GetInstanceId(),
            static_cast<uint64_t>(m_Entity.GetUUID()), key.c_str(), out) ? out : defaultValue;
    }

    bool ScriptableEntity::GetAIBlackboardBool(const std::string& key, bool defaultValue) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return defaultValue;
        bool out = defaultValue;
        return WorldQueryRegistry::GetAIBlackboardBool(
            m_Entity.GetSceneData()->GetInstanceId(),
            static_cast<uint64_t>(m_Entity.GetUUID()), key.c_str(), out) ? out : defaultValue;
    }

    bool ScriptableEntity::CreateDynamicMaterialInstance(uint32_t slot) {
        return DynamicMaterialInstance::Create(m_Entity, slot).IsValid();
    }

    bool ScriptableEntity::SetMaterialScalar(std::string_view name, float value, uint32_t slot) {
        DynamicMaterialInstance mid = DynamicMaterialInstance::Create(m_Entity, slot);
        return mid.SetScalar(name, value);
    }

    bool ScriptableEntity::SetMaterialVector(std::string_view name, const glm::vec4& value, uint32_t slot) {
        DynamicMaterialInstance mid = DynamicMaterialInstance::Create(m_Entity, slot);
        return mid.SetVector(name, value);
    }

    bool ScriptableEntity::SetMaterialTexture(std::string_view name, std::string_view vfsPath, uint32_t slot) {
        DynamicMaterialInstance mid = DynamicMaterialInstance::Create(m_Entity, slot);
        return mid.SetTexture(name, vfsPath);
    }

    bool ScriptableEntity::SetMaterialCollectionScalar(std::string_view collectionPath, std::string_view name, float value) const {
        if (collectionPath.empty() || name.empty()) return false;
        auto& reg = MaterialParameterCollectionRegistry::Get();
        if (reg.SetScalar(collectionPath, name, value)) {
            return true;
        }
        return reg.RegisterOrLoad(collectionPath) && reg.SetScalar(collectionPath, name, value);
    }

    bool ScriptableEntity::SetMaterialCollectionVector(std::string_view collectionPath, std::string_view name, const glm::vec4& value) const {
        if (collectionPath.empty() || name.empty()) return false;
        auto& reg = MaterialParameterCollectionRegistry::Get();
        if (reg.SetVector(collectionPath, name, value)) {
            return true;
        }
        return reg.RegisterOrLoad(collectionPath) && reg.SetVector(collectionPath, name, value);
    }

    bool ScriptableEntity::RegisterAnimationNotifyStateHandler(std::function<void(const AnimationNotifyStateEvent&)> callback) {
        if (!m_Entity || !callback) return false;
        auto& buffer = m_Entity.HasComponent<AnimationEventBufferComponent>()
            ? m_Entity.GetComponent<AnimationEventBufferComponent>()
            : m_Entity.AddComponent<AnimationEventBufferComponent>();
        buffer.NotifyStateListeners.push_back({ m_SlotID, std::move(callback) });
        return true;
    }

    void ScriptableEntity::UnregisterAnimationNotifyStateHandlers() {
        if (!m_Entity || !m_Entity.HasComponent<AnimationEventBufferComponent>()) return;
        auto& listeners = m_Entity.GetComponent<AnimationEventBufferComponent>().NotifyStateListeners;
        std::erase_if(listeners, [&](const AnimationEventBufferComponent::NotifyStateListener& l) {
            return l.OwnerSlotID == m_SlotID;
        });
    }

    uint64_t ScriptableEntity::MontagePlay(const std::shared_ptr<const CompiledMontage>& montage,
                                           const std::string& startSection,
                                           float playRate,
                                           float blendInOverride) {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) return 0;
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        if (!ac.AnimatorInstance) return 0;
        const ActionCommandResult res = ac.AnimatorInstance->MontagePlay(montage, startSection, playRate, blendInOverride);
        return (res.Status == ActionCommandStatus::Accepted) ? res.PlaybackHandle : 0;
    }

    bool ScriptableEntity::MontageStop(uint64_t handle, float blendOutOverride) {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) return false;
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        if (!ac.AnimatorInstance) return false;
        const ActionCommandResult res = ac.AnimatorInstance->MontageStop(handle, blendOutOverride);
        return res.Status == ActionCommandStatus::Cancelled;
    }

    bool ScriptableEntity::MontageJumpToSection(uint64_t handle, const std::string& sectionName, bool inertialize) {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) return false;
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        return ac.AnimatorInstance ? ac.AnimatorInstance->MontageJumpToSection(handle, sectionName, inertialize) : false;
    }

    bool ScriptableEntity::MontageSetNextSection(uint64_t handle, const std::string& sectionName, const std::string& nextSectionName) {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) return false;
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        return ac.AnimatorInstance ? ac.AnimatorInstance->MontageSetNextSection(handle, sectionName, nextSectionName) : false;
    }

    bool ScriptableEntity::IsMontageActive(uint64_t handle) const {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) return false;
        const auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        return ac.AnimatorInstance ? ac.AnimatorInstance->IsMontageActive(handle) : false;
    }

    bool ScriptableEntity::LinkAnimLayer(const std::string& slotName,
                                         const std::shared_ptr<const CompiledControllerProgram>& subProgram,
                                         float blendSeconds,
                                         std::string* outDiagnostic) {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) {
            if (outDiagnostic) *outDiagnostic = "Entity missing AnimatorComponent";
            return false;
        }
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        if (!ac.AnimatorInstance) {
            if (outDiagnostic) *outDiagnostic = "AnimatorInstance is null";
            return false;
        }
        return ac.AnimatorInstance->LinkLayerProgram(slotName, subProgram, blendSeconds, outDiagnostic);
    }

    bool ScriptableEntity::UnlinkAnimLayer(const std::string& slotName, float blendSeconds) {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) return false;
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        return ac.AnimatorInstance ? ac.AnimatorInstance->UnlinkLayerProgram(slotName, blendSeconds) : false;
    }

    bool ScriptableEntity::IsAnimLayerLinked(const std::string& slotName) const {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) return false;
        const auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        return ac.AnimatorInstance ? ac.AnimatorInstance->IsLayerLinked(slotName) : false;
    }

    bool ScriptableEntity::SetMotionMatchQuery(const PoseSearchQuery& query) {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) return false;
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        if (!ac.AnimatorInstance) return false;
        ac.AnimatorInstance->SetMotionMatchQuery(query);
        return true;
    }

    bool ScriptableEntity::SetMotionMatchEventTag(std::string_view tag, float costBias, bool requireExact) {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) return false;
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        if (!ac.AnimatorInstance || !ac.AnimatorInstance->GetStateMachine()) return false;
        ac.AnimatorInstance->GetStateMachine()->GetMutableInstanceState()
            .SetMotionMatchEventTagOverride(HashPoseSearchTag(tag), costBias, requireExact);
        return true;
    }

    bool ScriptableEntity::ClearMotionMatchEventTag() {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) return false;
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        if (!ac.AnimatorInstance || !ac.AnimatorInstance->GetStateMachine()) return false;
        ac.AnimatorInstance->GetStateMachine()->GetMutableInstanceState()
            .ClearMotionMatchEventTagOverride();
        return true;
    }

    bool ScriptableEntity::SetMotionMatchBranchInOnly(bool branchInOnly, float branchInBias) {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) return false;
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        if (!ac.AnimatorInstance || !ac.AnimatorInstance->GetStateMachine()) return false;
        ac.AnimatorInstance->GetStateMachine()->GetMutableInstanceState()
            .SetMotionMatchBranchInOverride(branchInOnly, branchInBias);
        return true;
    }

    PoseSearchResult ScriptableEntity::GetLastMotionMatchResult() const {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) return {};
        const auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        return ac.AnimatorInstance ? ac.AnimatorInstance->GetLastMotionMatchResult() : PoseSearchResult{};
    }

    int32_t ScriptableEntity::GetMotionMatchActiveClipIndex() const {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) return -1;
        const auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        return ac.AnimatorInstance ? ac.AnimatorInstance->GetMotionMatchActiveClipIndex() : -1;
    }

    float ScriptableEntity::GetMotionMatchActiveTime() const {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) return 0.0f;
        const auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        return ac.AnimatorInstance ? ac.AnimatorInstance->GetMotionMatchActiveTime() : 0.0f;
    }

    bool ScriptableEntity::SetRigControlTransform(const std::string& controlName,
                                                  const glm::vec3& position,
                                                  const glm::quat& rotation,
                                                  const glm::vec3& scale) {
        if (!m_Entity || controlName.empty() || !m_Entity.HasComponent<AnimatorComponent>()) return false;
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        BoneTransform xf;
        xf.Translation = position;
        xf.Rotation = rotation;
        xf.Scale = scale;
        ac.PendingRigControlTransforms[controlName] = xf;
        ac.RigControlStateDirty = true;
        return true;
    }

    bool ScriptableEntity::SetRigControlFloat(const std::string& controlName, float value) {
        if (!m_Entity || controlName.empty() || !std::isfinite(value) || !m_Entity.HasComponent<AnimatorComponent>()) return false;
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        ac.PendingRigControlScalars[controlName] = value;
        ac.RigControlStateDirty = true;
        return true;
    }

    bool ScriptableEntity::SetRigControlBool(const std::string& controlName, bool value) {
        if (!m_Entity || controlName.empty() || !m_Entity.HasComponent<AnimatorComponent>()) return false;
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        ac.PendingRigControlBools[controlName] = value;
        ac.RigControlStateDirty = true;
        return true;
    }

    bool ScriptableEntity::ResetRigControl(const std::string& controlName) {
        if (!m_Entity || controlName.empty() || !m_Entity.HasComponent<AnimatorComponent>()) return false;
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        ac.PendingRigControlTransforms.erase(controlName);
        ac.PendingRigControlScalars.erase(controlName);
        ac.PendingRigControlBools.erase(controlName);
        ac.PendingRigControlResets.push_back(controlName);
        ac.RigControlStateDirty = true;
        return true;
    }

    void ScriptableEntity::ResetAllRigControls() {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) return;
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        ac.PendingRigControlTransforms.clear();
        ac.PendingRigControlScalars.clear();
        ac.PendingRigControlBools.clear();
        ac.PendingRigControlResets.clear();
        ac.PendingRigControlResetAll = true;
        ac.RigControlStateDirty = true;
    }

    uint64_t ScriptableEntity::PlaySoundCue(const std::string& cuePath,
                                            const glm::vec3& position,
                                            float volumeScale,
                                            float pitchScale) const {
        if (cuePath.empty()) return 0ull;
        SoundCueEvalResult eval{};
        const VoiceHandle handle = AudioEngine::PlaySoundCuePath(
            cuePath, true, position, volumeScale, pitchScale, nullptr, &eval);
        if (handle != kInvalidVoiceHandle && eval.NoiseRadius > 0.0f) {
            const uint64_t srcId = m_Entity ? static_cast<uint64_t>(m_Entity.GetUUID()) : 0ull;
            ReportAINoiseStimulus(position, eval.NoiseRadius,
                                  eval.NoiseLoudness > 0.0f ? eval.NoiseLoudness : 1.0f, srcId);
        }
        return handle;
    }

    uint64_t ScriptableEntity::PlaySoundCue2D(const std::string& cuePath,
                                              float volumeScale,
                                              float pitchScale) const {
        if (cuePath.empty()) return 0ull;
        return AudioEngine::PlaySoundCuePath(cuePath, false, glm::vec3(0.0f), volumeScale, pitchScale);
    }

    bool ScriptableEntity::SetBusVolume(const std::string& busName, float volume) const {
        return AudioEngine::SetBusVolume(busName, volume);
    }

    float ScriptableEntity::GetBusVolume(const std::string& busName) const {
        return AudioEngine::GetBusVolume(busName);
    }

    bool ScriptableEntity::PushMixerSnapshot(const std::string& snapshotName, float fadeSeconds) const {
        return AudioEngine::PushMixerSnapshot(snapshotName, fadeSeconds);
    }

    bool ScriptableEntity::PopMixerSnapshot(float fadeSeconds) const {
        return AudioEngine::PopMixerSnapshot(fadeSeconds);
    }

    void ScriptableEntity::SetAudioSwitch(const std::string& paramName, const std::string& value) const {
        AudioEngine::SetGlobalAudioSwitch(paramName, value);
    }

    bool ScriptableEntity::EvaluateChooser(const std::string& chooserAssetPath,
                                           const ChooserEvalContext& ctx,
                                           ChooserEvalResult& outResult,
                                           std::string* outResolvedAssetRef) const {
        outResult = ChooserEvalResult{};
        if (outResolvedAssetRef) outResolvedAssetRef->clear();
        if (chooserAssetPath.empty()) return false;
        auto table = LoadChooserTableResource(chooserAssetPath);
        if (!table) return false;
        // Support nested ChooserTable resolution via AnimationResourceCache / FileSystem.
        struct NestedState {
            std::string OwnerPath;
            std::vector<std::shared_ptr<const ChooserTable>> KeepAlive;
        } nestedState{ ResolveAnimationReference(chooserAssetPath), {} };
        auto resolver = [](const void* userData, std::string_view assetRef) -> const ChooserTable* {
            auto* st = const_cast<NestedState*>(static_cast<const NestedState*>(userData));
            auto sub = LoadChooserTableResource(std::string(assetRef), st->OwnerPath);
            if (!sub) return nullptr;
            st->KeepAlive.push_back(sub);
            return sub.get();
        };
        const bool ok = table->Evaluate(ctx, outResult, resolver, &nestedState);
        if (ok) {
            if (outResolvedAssetRef) {
                *outResolvedAssetRef = std::string(outResult.ResultAssetRef);
                outResult.ResultAssetRef = *outResolvedAssetRef;
            } else if (!nestedState.KeepAlive.empty()) {
                outResult.ResultAssetRef = {};
            }
        }
        return ok;
    }

    float ScriptableEntity::GetTimeOfDay() const {
        if (!m_Entity || !m_Entity.GetSceneData()) return 12.0f;
        float h = 12.0f;
        WorldQueryRegistry::QueryWeatherTimeOfDay(m_Entity.GetSceneData()->GetInstanceId(), h);
        return h;
    }

    bool ScriptableEntity::SetTimeOfDay(float hours) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return false;
        return WorldQueryRegistry::SetWeatherTimeOfDay(m_Entity.GetSceneData()->GetInstanceId(), hours);
    }

    bool ScriptableEntity::SetWeatherPreset(std::string_view presetOrProfilePath, float transitionSeconds) const {
        if (!m_Entity || !m_Entity.GetSceneData() || presetOrProfilePath.empty()) return false;
        const std::string p(presetOrProfilePath);
        return WorldQueryRegistry::SetWeatherPreset(m_Entity.GetSceneData()->GetInstanceId(), p.c_str(), transitionSeconds);
    }

    float ScriptableEntity::GetWeatherWetness() const {
        if (!m_Entity || !m_Entity.GetSceneData()) return 0.0f;
        float v = 0.0f;
        WorldQueryRegistry::QueryWeatherWetness(m_Entity.GetSceneData()->GetInstanceId(), v);
        return v;
    }

    float ScriptableEntity::GetWeatherSnow() const {
        if (!m_Entity || !m_Entity.GetSceneData()) return 0.0f;
        float v = 0.0f;
        WorldQueryRegistry::QueryWeatherSnow(m_Entity.GetSceneData()->GetInstanceId(), v);
        return v;
    }

    bool ScriptableEntity::IsPositionSheltered(const glm::vec3& worldPos) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return false;
        return WorldQueryRegistry::IsWeatherPositionSheltered(m_Entity.GetSceneData()->GetInstanceId(), worldPos);
    }

    bool ScriptableEntity::IsServer() const {
        if (!m_Entity || !m_Entity.GetSceneData()) return false;
        Scene* scene = m_Entity.GetSceneData()->GetRuntimeScene();
        if (!scene) return false;
        const auto* sess = scene->GetReplicationManager().GetSession();
        return sess && sess->IsServer();
    }

    bool ScriptableEntity::IsClient() const {
        if (!m_Entity || !m_Entity.GetSceneData()) return false;
        Scene* scene = m_Entity.GetSceneData()->GetRuntimeScene();
        if (!scene) return false;
        const auto* sess = scene->GetReplicationManager().GetSession();
        return sess && sess->IsClient();
    }

    bool ScriptableEntity::HasAuthority() const {
        if (!m_Entity || !m_Entity.GetSceneData()) return true;
        Scene* scene = m_Entity.GetSceneData()->GetRuntimeScene();
        if (!scene) return true;
        const auto* sess = scene->GetReplicationManager().GetSession();
        if (!sess || sess->GetRole() == NetworkRole::None) return true;
        if (sess->IsServer()) return true;
        if (m_Entity.HasComponent<NetworkIdentityComponent>()) {
            return m_Entity.GetComponent<NetworkIdentityComponent>().OwnerPeerId == sess->GetLocalPeerId();
        }
        return false;
    }

    uint32_t ScriptableEntity::GetLocalPeerId() const {
        if (!m_Entity || !m_Entity.GetSceneData()) return 0u;
        Scene* scene = m_Entity.GetSceneData()->GetRuntimeScene();
        if (!scene) return 0u;
        const auto* sess = scene->GetReplicationManager().GetSession();
        return sess ? sess->GetLocalPeerId() : 0u;
    }

    bool ScriptableEntity::SendServerRPC(std::string_view name, const std::vector<uint8_t>& payload, bool reliable) {
        if (!m_Entity || !m_Entity.GetSceneData() || name.empty()) return false;
        Scene* scene = m_Entity.GetSceneData()->GetRuntimeScene();
        if (!scene) return false;
        auto* sess = scene->GetReplicationManager().GetSession();
        if (!sess || !sess->IsClient()) return false;
        const uint64_t netId = m_Entity.HasComponent<NetworkIdentityComponent>()
            ? m_Entity.GetComponent<NetworkIdentityComponent>().NetId : 0u;
        BitWriter w(32u + name.size() + payload.size());
        w.WriteUInt8(0u);
        w.WriteUInt64(netId);
        w.WriteString(name, 128u);
        w.WriteVarUInt(payload.size());
        if (!payload.empty()) w.WriteBytes(payload.data(), payload.size());
        if (w.HasError()) return false;
        return sess->SendToServer(static_cast<uint8_t>(reliable ? NetChannel::ReliableRPC : NetChannel::UnreliableRPC),
                                  reliable ? SendFlags::ReliableOrdered : SendFlags::Unreliable,
                                  w.GetBuffer().data(), w.GetByteCount());
    }

    bool ScriptableEntity::SendClientRPC(uint32_t targetPeerId, std::string_view name,
                                         const std::vector<uint8_t>& payload, bool reliable) {
        if (!m_Entity || !m_Entity.GetSceneData() || name.empty()) return false;
        Scene* scene = m_Entity.GetSceneData()->GetRuntimeScene();
        if (!scene) return false;
        auto* sess = scene->GetReplicationManager().GetSession();
        if (!sess || !sess->IsServer()) return false;
        const uint64_t netId = m_Entity.HasComponent<NetworkIdentityComponent>()
            ? m_Entity.GetComponent<NetworkIdentityComponent>().NetId : 0u;
        BitWriter w(32u + name.size() + payload.size());
        w.WriteUInt8(1u);
        w.WriteUInt64(netId);
        w.WriteString(name, 128u);
        w.WriteVarUInt(payload.size());
        if (!payload.empty()) w.WriteBytes(payload.data(), payload.size());
        if (w.HasError()) return false;
        return sess->SendToPeer(targetPeerId,
                                static_cast<uint8_t>(reliable ? NetChannel::ReliableRPC : NetChannel::UnreliableRPC),
                                reliable ? SendFlags::ReliableOrdered : SendFlags::Unreliable,
                                w.GetBuffer().data(), w.GetByteCount());
    }

    bool ScriptableEntity::SendMulticastRPC(std::string_view name, const std::vector<uint8_t>& payload, bool reliable) {
        if (!m_Entity || !m_Entity.GetSceneData() || name.empty()) return false;
        Scene* scene = m_Entity.GetSceneData()->GetRuntimeScene();
        if (!scene) return false;
        auto* sess = scene->GetReplicationManager().GetSession();
        if (!sess || !sess->IsServer()) return false;
        const uint64_t netId = m_Entity.HasComponent<NetworkIdentityComponent>()
            ? m_Entity.GetComponent<NetworkIdentityComponent>().NetId : 0u;
        BitWriter w(32u + name.size() + payload.size());
        w.WriteUInt8(2u);
        w.WriteUInt64(netId);
        w.WriteString(name, 128u);
        w.WriteVarUInt(payload.size());
        if (!payload.empty()) w.WriteBytes(payload.data(), payload.size());
        if (w.HasError()) return false;
        sess->Broadcast(static_cast<uint8_t>(reliable ? NetChannel::ReliableRPC : NetChannel::UnreliableRPC),
                        reliable ? SendFlags::ReliableOrdered : SendFlags::Unreliable,
                        w.GetBuffer().data(), w.GetByteCount());
        return true;
    }

    uint32_t ScriptableEntity::ApplyDestructibleRadialDamage(const glm::vec3& worldCenter,
                                                             float radius,
                                                             float damage,
                                                             float impulse,
                                                             float falloff) const {
        if (!m_Entity) return 0u;
        auto* scene = m_Entity.GetScene();
        if (!scene) return 0u;
        return scene->GetDestructionSystem().ApplyRadialDamage(
            *scene, scene->GetPhysicsScene(), worldCenter, radius, damage, impulse, falloff);
    }

    bool ScriptableEntity::ApplyDestructiblePointDamage(Entity target,
                                                        const glm::vec3& worldPoint,
                                                        const glm::vec3& worldDir,
                                                        float damage,
                                                        float impulse) const {
        if (!m_Entity) return false;
        auto* scene = m_Entity.GetScene();
        if (!scene) return false;
        const Entity resolved = target ? target : m_Entity;
        if (!resolved) return false;
        return scene->GetDestructionSystem().ApplyPointDamage(
            *scene, scene->GetPhysicsScene(), static_cast<entt::entity>(resolved), worldPoint, worldDir, damage, impulse);
    }

    float ScriptableEntity::GetDestructibleIntactRatio(Entity target) const {
        const Entity resolved = target ? target : m_Entity;
        if (!resolved || !resolved.HasComponent<DestructibleComponent>()) return 1.0f;
        return resolved.GetComponent<DestructibleComponent>().RuntimeIntactRatio;
    }

    bool ScriptableEntity::ResetDestructible(Entity target) const {
        if (!m_Entity) return false;
        auto* scene = m_Entity.GetScene();
        if (!scene) return false;
        const Entity resolved = target ? target : m_Entity;
        if (!resolved) return false;
        return scene->GetDestructionSystem().ResetDestructible(
            *scene, scene->GetPhysicsScene(), static_cast<entt::entity>(resolved));
    }

    uint32_t ScriptableEntity::ApplyDestructionField(const DestructionFieldDesc& field) const {
        if (!m_Entity) return 0u;
        auto* scene = m_Entity.GetScene();
        if (!scene) return 0u;
        return scene->GetDestructionSystem().ApplyField(*scene, scene->GetPhysicsScene(), field).DetachedChunks;
    }

    const void* ScriptableEntity::QueryPluginContractRaw(const char* contractId, uint32_t minStructSize) const {
        return ScenePluginContractBridge::QueryContract(contractId, minStructSize);
    }

    bool ScriptableEntity::PublishPluginEventRaw(const char* topic, const void* payload, uint32_t payloadBytes) {
        const uint64_t sceneId = (m_Entity && m_Entity.GetSceneData()) ? m_Entity.GetSceneData()->GetInstanceId() : 0u;
        return ScenePluginContractBridge::PublishEvent(sceneId, topic, payload, payloadBytes);
    }

    bool ScriptableEntity::SubscribePluginEventRaw(const char* topic,
                                                   void (*callback)(void* userData, const char* topic,
                                                                    const void* payload, uint32_t payloadBytes),
                                                   void* userData) {
        const uint64_t sceneId = (m_Entity && m_Entity.GetSceneData()) ? m_Entity.GetSceneData()->GetInstanceId() : 0u;
        const uint64_t entityUUID = (m_Entity && m_Entity.HasComponent<IDComponent>())
            ? static_cast<uint64_t>(m_Entity.GetUUID()) : 0u;
        return ScenePluginContractBridge::SubscribeEvent(
            sceneId, entityUUID, static_cast<uint64_t>(m_SlotID), topic, callback, userData);
    }

    void ScriptableEntity::UnsubscribePluginEvents() {
        const uint64_t sceneId = (m_Entity && m_Entity.GetSceneData()) ? m_Entity.GetSceneData()->GetInstanceId() : 0u;
        const uint64_t entityUUID = (m_Entity && m_Entity.HasComponent<IDComponent>())
            ? static_cast<uint64_t>(m_Entity.GetUUID()) : 0u;
        ScenePluginContractBridge::UnsubscribeBySlot(sceneId, entityUUID, static_cast<uint64_t>(m_SlotID));
    }

}
