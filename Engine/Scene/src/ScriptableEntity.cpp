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
#include <Kite/Scene.hpp>
#include <Kite/Navigation/NavigationWorld.hpp>
#include <Kite/NavigationComponents.hpp>
#include <Kite/ScenePhysicsBridge.hpp>
#include <Kite/ScenePhysicsQueries.hpp>
#include <Kite/Components.hpp>
#include <Kite/PhysicsComponents.hpp>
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

    const FixedTickContext* ScriptableEntity::GetActiveFixedTickContext() const {
        auto* scene = m_Entity.GetScene();
        return scene ? scene->GetActiveFixedTickContext() : nullptr;
    }

    const CollisionDetail* ScriptableEntity::GetActiveCollisionDetail() const {
        auto* scene = m_Entity.GetScene();
        return scene ? scene->GetActiveCollisionDetail() : nullptr;
    }

    uint64_t ScriptableEntity::GetLastCommittedTickId() const {
        auto* scene = m_Entity.GetScene();
        return scene ? scene->GetLastCommittedTickId() : 0;
    }

    bool ScriptableEntity::RegisterScheduledTask(const std::string& name, uint32_t intervalTicks,
        uint32_t maxDeferralTicks, std::function<void(uint64_t)> callback) {
        auto* scene = m_Entity.GetScene();
        if (!scene) return false;
        int32_t executionOrder = 0;
        if (m_Entity && static_cast<u64>(m_SlotID) != 0 && m_Entity.HasComponent<ScriptStackComponent>()) {
            if (const auto* slot = m_Entity.GetComponent<ScriptStackComponent>().FindSlot(m_SlotID)) {
                executionOrder = slot->ExecutionOrder;
            }
        }
        return scene->GetScheduler().Register(
            {m_Entity.GetUUID(), m_SlotID, name}, intervalTicks, maxDeferralTicks,
            executionOrder, std::move(callback));
    }

    bool ScriptableEntity::CancelScheduledTask(const std::string& name) {
        auto* scene = m_Entity.GetScene();
        return scene && scene->GetScheduler().Cancel({m_Entity.GetUUID(), m_SlotID, name});
    }

    void ScriptableEntity::NotifyTransformDiscontinuity() {
        auto* scene = m_Entity.GetScene();
        if (scene && m_Entity) {
            scene->NotifyTransformDiscontinuity(static_cast<entt::entity>(m_Entity));
        }
    }

    void ScriptableEntity::TeleportLocal(const glm::vec3& translation,
                                         const glm::quat& rotation,
                                         const glm::vec3& scale) {
        auto* sceneData = m_Entity.GetSceneData();
        if (sceneData && m_Entity) {
            ScenePhysicsBridge::TeleportEntityLocal(
                *sceneData, static_cast<entt::entity>(m_Entity), GetPhysicsScene(),
                translation, rotation, scale, true);
        }
    }

    namespace {
        PhysicsBodyHandle ResolveAliveBodyForScript(Entity entity, PhysicsScene* physics) {
            if (!entity || !physics || !entity.HasComponent<RigidBody3D>()) {
                return {};
            }
            const auto handle = entity.GetComponent<RigidBody3D>().RuntimeBodyID;
            if (handle.IsInvalid() || !physics->IsBodyAlive(handle)) {
                return {};
            }
            return handle;
        }
    }

    void ScriptableEntity::AddForce(const glm::vec3& force) {
        auto* ps = GetPhysicsScene();
        if (const auto body = ResolveAliveBodyForScript(m_Entity, ps); !body.IsInvalid()) {
            ps->AddForce(body, force);
        }
    }

    void ScriptableEntity::AddForceAtPosition(const glm::vec3& force, const glm::vec3& worldPosition) {
        auto* ps = GetPhysicsScene();
        if (const auto body = ResolveAliveBodyForScript(m_Entity, ps); !body.IsInvalid()) {
            ps->AddForceAtPosition(body, force, worldPosition);
        }
    }

    void ScriptableEntity::AddTorque(const glm::vec3& torque) {
        auto* ps = GetPhysicsScene();
        if (const auto body = ResolveAliveBodyForScript(m_Entity, ps); !body.IsInvalid()) {
            ps->AddTorque(body, torque);
        }
    }

    void ScriptableEntity::AddImpulse(const glm::vec3& impulse) {
        auto* ps = GetPhysicsScene();
        if (const auto body = ResolveAliveBodyForScript(m_Entity, ps); !body.IsInvalid()) {
            ps->AddLinearImpulse(body, impulse);
        }
    }

    void ScriptableEntity::AddImpulseAtPosition(const glm::vec3& impulse, const glm::vec3& worldPosition) {
        auto* ps = GetPhysicsScene();
        if (const auto body = ResolveAliveBodyForScript(m_Entity, ps); !body.IsInvalid()) {
            ps->AddImpulseAtPosition(body, impulse, worldPosition);
        }
    }

    void ScriptableEntity::AddAngularImpulse(const glm::vec3& angularImpulse) {
        auto* ps = GetPhysicsScene();
        if (const auto body = ResolveAliveBodyForScript(m_Entity, ps); !body.IsInvalid()) {
            ps->AddAngularImpulse(body, angularImpulse);
        }
    }

    glm::vec3 ScriptableEntity::GetLinearVelocity() const {
        auto* ps = GetPhysicsScene();
        if (const auto body = ResolveAliveBodyForScript(m_Entity, ps); !body.IsInvalid()) {
            return ps->GetLinearVelocity(body);
        }
        return glm::vec3(0.0f);
    }

    void ScriptableEntity::SetLinearVelocity(const glm::vec3& velocity) {
        auto* ps = GetPhysicsScene();
        if (const auto body = ResolveAliveBodyForScript(m_Entity, ps); !body.IsInvalid()) {
            ps->SetLinearVelocity(body, velocity);
        }
    }

    glm::vec3 ScriptableEntity::GetAngularVelocity() const {
        auto* ps = GetPhysicsScene();
        if (const auto body = ResolveAliveBodyForScript(m_Entity, ps); !body.IsInvalid()) {
            return ps->GetAngularVelocity(body);
        }
        return glm::vec3(0.0f);
    }

    void ScriptableEntity::SetAngularVelocity(const glm::vec3& velocity) {
        auto* ps = GetPhysicsScene();
        if (const auto body = ResolveAliveBodyForScript(m_Entity, ps); !body.IsInvalid()) {
            ps->SetAngularVelocity(body, velocity);
        }
    }

    glm::vec3 ScriptableEntity::GetPointVelocity(const glm::vec3& worldPosition) const {
        auto* ps = GetPhysicsScene();
        if (const auto body = ResolveAliveBodyForScript(m_Entity, ps); !body.IsInvalid()) {
            return ps->GetPointVelocity(body, worldPosition);
        }
        return glm::vec3(0.0f);
    }

    namespace {
        SceneQueryFilter ResolveFilterForScript(Entity self, const SceneQueryFilter& filter) {
            SceneQueryFilter resolved = filter;
            if (resolved.IgnoreSelfHierarchy && resolved.SourceEntity == entt::null && self) {
                resolved.SourceEntity = static_cast<entt::entity>(self);
            }
            return resolved;
        }
    }

    bool ScriptableEntity::Raycast(const glm::vec3& origin,
                                   const glm::vec3& direction,
                                   float maxDistance,
                                   SceneHitResult& outHit,
                                   const SceneQueryFilter& filter) const {
        auto* sd = m_Entity.GetSceneData();
        auto* ps = GetPhysicsScene();
        if (!sd || !ps) { outHit = {}; return false; }
        return ScenePhysicsQueries::Raycast(*sd, ps, origin, direction, maxDistance, outHit, ResolveFilterForScript(m_Entity, filter));
    }

    bool ScriptableEntity::RaycastAll(const glm::vec3& origin,
                                      const glm::vec3& direction,
                                      float maxDistance,
                                      std::vector<SceneHitResult>& outHits,
                                      const SceneQueryFilter& filter) const {
        auto* sd = m_Entity.GetSceneData();
        auto* ps = GetPhysicsScene();
        if (!sd || !ps) { outHits.clear(); return false; }
        return ScenePhysicsQueries::RaycastAll(*sd, ps, origin, direction, maxDistance, outHits, ResolveFilterForScript(m_Entity, filter));
    }

    bool ScriptableEntity::RaycastAny(const glm::vec3& origin,
                                      const glm::vec3& direction,
                                      float maxDistance,
                                      const SceneQueryFilter& filter) const {
        const auto* sd = m_Entity.GetSceneData();
        auto* ps = GetPhysicsScene();
        if (!sd || !ps) return false;
        return ScenePhysicsQueries::RaycastAny(*sd, ps, origin, direction, maxDistance, ResolveFilterForScript(m_Entity, filter));
    }

    bool ScriptableEntity::SphereCast(const glm::vec3& origin,
                                      float radius,
                                      const glm::vec3& direction,
                                      float maxDistance,
                                      SceneHitResult& outHit,
                                      const SceneQueryFilter& filter) const {
        auto* sd = m_Entity.GetSceneData();
        auto* ps = GetPhysicsScene();
        if (!sd || !ps) { outHit = {}; return false; }
        return ScenePhysicsQueries::SphereCast(*sd, ps, origin, radius, direction, maxDistance, outHit, ResolveFilterForScript(m_Entity, filter));
    }

    bool ScriptableEntity::BoxCast(const glm::vec3& center,
                                   const glm::vec3& halfExtents,
                                   const glm::quat& orientation,
                                   const glm::vec3& direction,
                                   float maxDistance,
                                   SceneHitResult& outHit,
                                   const SceneQueryFilter& filter) const {
        auto* sd = m_Entity.GetSceneData();
        auto* ps = GetPhysicsScene();
        if (!sd || !ps) { outHit = {}; return false; }
        return ScenePhysicsQueries::BoxCast(*sd, ps, center, halfExtents, orientation, direction, maxDistance, outHit, ResolveFilterForScript(m_Entity, filter));
    }

    bool ScriptableEntity::CapsuleCast(const glm::vec3& center,
                                       float radius,
                                       float halfHeight,
                                       const glm::quat& orientation,
                                       const glm::vec3& direction,
                                       float maxDistance,
                                       SceneHitResult& outHit,
                                       const SceneQueryFilter& filter) const {
        auto* sd = m_Entity.GetSceneData();
        auto* ps = GetPhysicsScene();
        if (!sd || !ps) { outHit = {}; return false; }
        return ScenePhysicsQueries::CapsuleCast(*sd, ps, center, radius, halfHeight, orientation, direction, maxDistance, outHit, ResolveFilterForScript(m_Entity, filter));
    }

    bool ScriptableEntity::OverlapSphere(const glm::vec3& center,
                                         float radius,
                                         std::vector<SceneOverlapResult>& outResults,
                                         const SceneQueryFilter& filter) const {
        auto* sd = m_Entity.GetSceneData();
        auto* ps = GetPhysicsScene();
        if (!sd || !ps) { outResults.clear(); return false; }
        return ScenePhysicsQueries::OverlapSphere(*sd, ps, center, radius, outResults, ResolveFilterForScript(m_Entity, filter));
    }

    bool ScriptableEntity::OverlapBox(const glm::vec3& center,
                                      const glm::vec3& halfExtents,
                                      const glm::quat& orientation,
                                      std::vector<SceneOverlapResult>& outResults,
                                      const SceneQueryFilter& filter) const {
        auto* sd = m_Entity.GetSceneData();
        auto* ps = GetPhysicsScene();
        if (!sd || !ps) { outResults.clear(); return false; }
        return ScenePhysicsQueries::OverlapBox(*sd, ps, center, halfExtents, orientation, outResults, ResolveFilterForScript(m_Entity, filter));
    }

    bool ScriptableEntity::OverlapCapsule(const glm::vec3& center,
                                          float radius,
                                          float halfHeight,
                                          const glm::quat& orientation,
                                          std::vector<SceneOverlapResult>& outResults,
                                          const SceneQueryFilter& filter) const {
        auto* sd = m_Entity.GetSceneData();
        auto* ps = GetPhysicsScene();
        if (!sd || !ps) { outResults.clear(); return false; }
        return ScenePhysicsQueries::OverlapCapsule(*sd, ps, center, radius, halfHeight, orientation, outResults, ResolveFilterForScript(m_Entity, filter));
    }

    bool ScriptableEntity::CollidePoint(const glm::vec3& point,
                                        std::vector<SceneOverlapResult>& outResults,
                                        const SceneQueryFilter& filter) const {
        auto* sd = m_Entity.GetSceneData();
        auto* ps = GetPhysicsScene();
        if (!sd || !ps) { outResults.clear(); return false; }
        return ScenePhysicsQueries::CollidePoint(*sd, ps, point, outResults, ResolveFilterForScript(m_Entity, filter));
    }

    bool ScriptableEntity::ClosestPoint(const glm::vec3& point,
                                        float maxDistance,
                                        SceneHitResult& outHit,
                                        const SceneQueryFilter& filter) const {
        auto* sd = m_Entity.GetSceneData();
        auto* ps = GetPhysicsScene();
        if (!sd || !ps) { outHit = {}; return false; }
        return ScenePhysicsQueries::ClosestPoint(*sd, ps, point, maxDistance, outHit, ResolveFilterForScript(m_Entity, filter));
    }

    SceneCommandBuffer& ScriptableEntity::GetCommandBuffer() {
        auto* sceneData = m_Entity.GetSceneData();
        assert(sceneData != nullptr && "ScriptableEntity::GetCommandBuffer requires a bound Entity");
        return sceneData->GetCommandBuffer();
    }

    PhysicsScene* ScriptableEntity::GetPhysicsScene() const {
        if (!m_Entity || !m_Entity.GetScene()) return nullptr;
        return m_Entity.GetScene()->GetPhysicsScene();
    }

    void ScriptableEntity::DestroySelf() {
        if (!m_Entity || !m_Entity.GetSceneData()) return;
        m_Entity.GetSceneData()->GetCommandBuffer().DestroyEntity(m_Entity);
    }

    Entity ScriptableEntity::InstantiatePrefab(const std::filesystem::path& filepath, const glm::vec3& spawnPosition) {
        if (!m_Entity || !m_Entity.GetSceneData()) return {};
        return m_Entity.GetSceneData()->InstantiatePrefab(filepath, spawnPosition);
    }

    std::vector<ScriptableEntity*> ScriptableEntity::GetAllScripts() const {
        std::vector<ScriptableEntity*> scripts;
        if (!m_Entity || !m_Entity.HasComponent<ScriptStackComponent>()) return scripts;
        const auto& stack = m_Entity.GetComponent<ScriptStackComponent>();
        scripts.reserve(stack.Slots.size());
        for (const auto& slot : stack.Slots) {
            if (auto* instance = slot.GetInstance()) {
                scripts.push_back(instance);
            }
        }
        return scripts;
    }

    UIDataContext* ScriptableEntity::GetUIDataContext() const {
        if (!m_Entity || !m_Entity.GetScene()) return nullptr;
        if (auto* runtimeScene = m_Entity.GetScene()->GetRuntimeScene()) {
            return &runtimeScene->GetUIDataContext();
        }
        return nullptr;
    }

    void ScriptableEntity::RegisterUIAction(std::string_view actionName, std::function<void()> callback) {
        if (!m_Entity || actionName.empty()) return;
        if (auto* ctx = GetUIDataContext()) {
            const UUID ownerId = (static_cast<u64>(m_SlotID) != 0) ? m_SlotID : m_Entity.GetUUID();
            ctx->RegisterAction(actionName, std::move(callback), ownerId);
        }
    }

    void ScriptableEntity::UnregisterUIActions() {
        if (!m_Entity) return;
        if (auto* ctx = GetUIDataContext()) {
            if (static_cast<u64>(m_SlotID) != 0) {
                ctx->UnregisterActionsByOwner(m_SlotID);
            }
            ctx->UnregisterActionsByOwner(m_Entity.GetUUID());
        }
    }

    void ScriptableEntity::RequestPause(bool paused) {
        if (!m_Entity || !m_Entity.GetScene()) return;
        if (auto* runtimeScene = m_Entity.GetScene()->GetRuntimeScene()) {
            runtimeScene->RequestPause(paused);
        }
    }

    bool ScriptableEntity::IsPaused() const {
        if (!m_Entity || !m_Entity.GetScene()) return false;
        if (auto* runtimeScene = m_Entity.GetScene()->GetRuntimeScene()) {
            return runtimeScene->IsPaused();
        }
        return false;
    }

    void ScriptableEntity::RequestQuit() {
        if (!m_Entity || !m_Entity.GetScene()) return;
        if (auto* runtimeScene = m_Entity.GetScene()->GetRuntimeScene()) {
            runtimeScene->RequestQuit();
        }
    }

    float ScriptableEntity::GetUnscaledDeltaTime() const {
        if (!m_Entity || !m_Entity.GetScene()) return 0.0f;
        if (auto* runtimeScene = m_Entity.GetScene()->GetRuntimeScene()) {
            return runtimeScene->GetUnscaledDeltaTime();
        }
        return 0.0f;
    }

    float ScriptableEntity::GetTimeScale() const {
        if (!m_Entity || !m_Entity.GetScene()) return 1.0f;
        if (auto* runtimeScene = m_Entity.GetScene()->GetRuntimeScene()) {
            return runtimeScene->GetTimeScale();
        }
        return 1.0f;
    }

    void ScriptableEntity::SetTimeScale(float timeScale) {
        if (!m_Entity || !m_Entity.GetScene()) return;
        if (auto* runtimeScene = m_Entity.GetScene()->GetRuntimeScene()) {
            runtimeScene->SetTimeScale(timeScale);
        }
    }

    void ScriptableEntity::RequestSceneLoad(const std::filesystem::path& scenePath) {
        if (!m_Entity || !m_Entity.GetScene()) return;
        if (auto* runtimeScene = m_Entity.GetScene()->GetRuntimeScene()) {
            runtimeScene->RequestSceneLoad(scenePath);
        }
    }

    std::vector<Entity> ScriptableEntity::FindEntitiesByGameplayTag(std::string_view tag, bool includeSubtags) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return {};
        return m_Entity.GetSceneData()->FindEntitiesByGameplayTag(tag, includeSubtags);
    }

    std::vector<Entity> ScriptableEntity::FindEntitiesInLayer(u8 layer) const {
        if (!m_Entity || !m_Entity.GetSceneData()) return {};
        return m_Entity.GetSceneData()->FindEntitiesInLayer(layer);
    }

    u64 ScriptableEntity::SubscribeEvent(std::string eventName, SceneEventBus::CallbackFn callback) {
        if (!m_Entity || !m_Entity.GetScene()) return 0;
        if (auto* runtimeScene = m_Entity.GetScene()->GetRuntimeScene()) {
            const UUID ownerId = (static_cast<u64>(m_SlotID) != 0) ? m_SlotID : m_Entity.GetUUID();
            return runtimeScene->GetEventBus().Subscribe(std::move(eventName), ownerId, std::move(callback));
        }
        return 0;
    }

    bool ScriptableEntity::UnsubscribeEvent(u64 subscriptionId) {
        if (!m_Entity || !m_Entity.GetScene()) return false;
        if (auto* runtimeScene = m_Entity.GetScene()->GetRuntimeScene()) {
            return runtimeScene->GetEventBus().Unsubscribe(subscriptionId);
        }
        return false;
    }

    void ScriptableEntity::PublishEvent(SceneEvent event) {
        if (!m_Entity || !m_Entity.GetScene()) return;
        if (auto* runtimeScene = m_Entity.GetScene()->GetRuntimeScene()) {
            if (static_cast<u64>(event.SenderUUID) == 0) {
                event.SenderUUID = m_Entity.GetUUID();
            }
            runtimeScene->GetEventBus().Publish(std::move(event));
        }
    }

    void ScriptableEntity::PossessPawn(Entity pawn) {
        if (!m_Entity || !m_Entity.GetScene()) return;
        if (auto* runtimeScene = m_Entity.GetScene()->GetRuntimeScene()) {
            runtimeScene->PossessPawn(m_Entity, pawn);
        }
    }

    void ScriptableEntity::UnpossessPawn() {
        if (!m_Entity || !m_Entity.GetScene()) return;
        if (auto* runtimeScene = m_Entity.GetScene()->GetRuntimeScene()) {
            runtimeScene->UnpossessPawn(m_Entity);
        }
    }

    Entity ScriptableEntity::GetPossessedPawn() const {
        if (!m_Entity || !m_Entity.GetScene()) return {};
        if (auto* runtimeScene = m_Entity.GetScene()->GetRuntimeScene()) {
            return runtimeScene->GetPossessedPawn(m_Entity);
        }
        return {};
    }

    namespace {
        inline VFXInstanceHandle ToVFXHandle(ScriptVFXHandle h) {
            return VFXInstanceHandle{h.Slot, h.Generation};
        }
        inline ScriptVFXHandle ToScriptVFXHandle(VFXInstanceHandle h) {
            return ScriptVFXHandle{h.Slot, h.Generation};
        }
    } // namespace

    ScriptVFXHandle ScriptableEntity::SpawnVFXAtWorld(const std::string& assetPath,
                                                      const glm::vec3& worldPos,
                                                      const glm::quat& worldRot,
                                                      bool autoPlay) {
        if (!m_Entity || !m_Entity.GetSceneData() || !m_Entity.GetScene()) return {};
        auto* sceneData = m_Entity.GetSceneData();
        auto* runtimeScene = m_Entity.GetScene()->GetRuntimeScene();
        if (!runtimeScene) return {};

        Entity fxEntity = sceneData->CreateEntity("ScriptSpawnedVFX");
        auto& tc = fxEntity.GetComponent<TransformComponent>();
        tc.Translation = worldPos;
        tc.Rotation = worldRot;
        fxEntity.RecomputeWorldTransform();

        auto& comp = fxEntity.AddComponent<VFXComponent>();
        if (!assetPath.empty()) {
            comp.SetReference(UUID{0}, assetPath);
        }
        comp.AutoPlay = autoPlay;
        const auto h = runtimeScene->GetVFXSystem().EnsureInstance(
            *sceneData, static_cast<entt::entity>(fxEntity), runtimeScene->GetPhysicsScene());
        if (auto* inst = runtimeScene->GetVFXSystem().GetInstance(h)) {
            inst->LastWorldPosition = worldPos;
            inst->LastWorldRotation = worldRot;
        }
        return ToScriptVFXHandle(h);
    }

    ScriptVFXHandle ScriptableEntity::SpawnVFXAtSocket(Entity socketEntity,
                                                       const std::string& assetPath,
                                                       bool autoPlay) {
        if (!m_Entity || !m_Entity.GetSceneData() || !m_Entity.GetScene()) return {};
        auto* sceneData = m_Entity.GetSceneData();
        auto* runtimeScene = m_Entity.GetScene()->GetRuntimeScene();
        if (!runtimeScene) return {};

        Entity fxEntity = sceneData->CreateEntity("SocketSpawnedVFX");
        if (socketEntity) {
            fxEntity.SetParent(socketEntity, false);
            auto& tc = fxEntity.GetComponent<TransformComponent>();
            tc.Translation = glm::vec3(0.0f);
            tc.Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
            tc.Scale = glm::vec3(1.0f);
        }
        const glm::mat4 worldMat = fxEntity.RecomputeWorldTransform();

        auto& comp = fxEntity.AddComponent<VFXComponent>();
        if (!assetPath.empty()) {
            comp.SetReference(UUID{0}, assetPath);
        }
        comp.AutoPlay = autoPlay;
        const auto h = runtimeScene->GetVFXSystem().EnsureInstance(
            *sceneData, static_cast<entt::entity>(fxEntity), runtimeScene->GetPhysicsScene());
        if (auto* inst = runtimeScene->GetVFXSystem().GetInstance(h)) {
            inst->LastWorldPosition = glm::vec3(worldMat[3]);
            glm::vec3 scale{
                glm::length(glm::vec3(worldMat[0])),
                glm::length(glm::vec3(worldMat[1])),
                glm::length(glm::vec3(worldMat[2]))
            };
            glm::mat3 axes(worldMat);
            for (int a = 0; a < 3; ++a) axes[a] /= std::max(scale[a], 0.0001f);
            inst->LastWorldScale = scale;
            inst->LastWorldRotation = glm::normalize(glm::quat_cast(axes));
        }
        return ToScriptVFXHandle(h);
    }

    ScriptVFXHandle ScriptableEntity::GetEntityVFXHandle(Entity targetEntity) const {
        Entity e = targetEntity ? targetEntity : m_Entity;
        if (!e || !e.GetScene() || !e.GetScene()->GetRuntimeScene() || !e.GetSceneData()) return {};
        auto* runtimeScene = e.GetScene()->GetRuntimeScene();
        if (auto* inst = runtimeScene->GetVFXSystem().GetEntityInstance(*e.GetSceneData(), static_cast<entt::entity>(e))) {
            return ToScriptVFXHandle(inst->Handle);
        }
        return {};
    }

    bool ScriptableEntity::IsVFXHandleValid(ScriptVFXHandle handle) const {
        if (!handle.IsValid() || !m_Entity || !m_Entity.GetScene() || !m_Entity.GetScene()->GetRuntimeScene()) {
            return false;
        }
        return m_Entity.GetScene()->GetRuntimeScene()->GetVFXSystem().GetInstance(ToVFXHandle(handle)) != nullptr;
    }

    void ScriptableEntity::PlayVFX(ScriptVFXHandle handle) {
        if (!m_Entity || !m_Entity.GetScene() || !m_Entity.GetScene()->GetRuntimeScene()) return;
        m_Entity.GetScene()->GetRuntimeScene()->GetVFXSystem().Play(ToVFXHandle(handle));
    }

    void ScriptableEntity::PauseVFX(ScriptVFXHandle handle) {
        if (!m_Entity || !m_Entity.GetScene() || !m_Entity.GetScene()->GetRuntimeScene()) return;
        m_Entity.GetScene()->GetRuntimeScene()->GetVFXSystem().Pause(ToVFXHandle(handle));
    }

    void ScriptableEntity::ResumeVFX(ScriptVFXHandle handle) {
        if (!m_Entity || !m_Entity.GetScene() || !m_Entity.GetScene()->GetRuntimeScene()) return;
        m_Entity.GetScene()->GetRuntimeScene()->GetVFXSystem().Resume(ToVFXHandle(handle));
    }

    void ScriptableEntity::StopVFXEmitting(ScriptVFXHandle handle) {
        if (!m_Entity || !m_Entity.GetScene() || !m_Entity.GetScene()->GetRuntimeScene()) return;
        m_Entity.GetScene()->GetRuntimeScene()->GetVFXSystem().StopEmitting(ToVFXHandle(handle));
    }

    void ScriptableEntity::StopVFXAndClear(ScriptVFXHandle handle) {
        if (!m_Entity || !m_Entity.GetScene() || !m_Entity.GetScene()->GetRuntimeScene()) return;
        m_Entity.GetScene()->GetRuntimeScene()->GetVFXSystem().StopAndClear(ToVFXHandle(handle));
    }

    void ScriptableEntity::RestartVFX(ScriptVFXHandle handle) {
        if (!m_Entity || !m_Entity.GetScene() || !m_Entity.GetScene()->GetRuntimeScene()) return;
        auto* rt = m_Entity.GetScene()->GetRuntimeScene();
        rt->GetVFXSystem().Restart(ToVFXHandle(handle), rt->GetPhysicsScene());
    }

    void ScriptableEntity::EmitVFXBurst(ScriptVFXHandle handle,
                                          uint32_t count,
                                          const glm::vec3& worldPos,
                                          const glm::quat& worldRot) {
        if (!m_Entity || !m_Entity.GetScene() || !m_Entity.GetScene()->GetRuntimeScene()) return;
        m_Entity.GetScene()->GetRuntimeScene()->GetVFXSystem().EmitBurst(ToVFXHandle(handle), count, worldPos, worldRot);
    }

    void ScriptableEntity::NotifyVFXTeleportCut(ScriptVFXHandle handle) {
        if (!m_Entity || !m_Entity.GetScene() || !m_Entity.GetScene()->GetRuntimeScene()) return;
        m_Entity.GetScene()->GetRuntimeScene()->GetVFXSystem().NotifyTeleportCut(ToVFXHandle(handle));
    }

    bool ScriptableEntity::SetVFXFloat(ScriptVFXHandle handle, const std::string& paramId, float value) {
        if (!m_Entity || !m_Entity.GetScene() || !m_Entity.GetScene()->GetRuntimeScene()) return false;
        return m_Entity.GetScene()->GetRuntimeScene()->GetVFXSystem().SetInstanceParameter(
            ToVFXHandle(handle), paramId, VFXTypedValue::FromFloat(value));
    }

    bool ScriptableEntity::SetVFXBool(ScriptVFXHandle handle, const std::string& paramId, bool value) {
        if (!m_Entity || !m_Entity.GetScene() || !m_Entity.GetScene()->GetRuntimeScene()) return false;
        return m_Entity.GetScene()->GetRuntimeScene()->GetVFXSystem().SetInstanceParameter(
            ToVFXHandle(handle), paramId, VFXTypedValue::FromBool(value));
    }

    bool ScriptableEntity::SetVFXInt(ScriptVFXHandle handle, const std::string& paramId, int32_t value) {
        if (!m_Entity || !m_Entity.GetScene() || !m_Entity.GetScene()->GetRuntimeScene()) return false;
        return m_Entity.GetScene()->GetRuntimeScene()->GetVFXSystem().SetInstanceParameter(
            ToVFXHandle(handle), paramId, VFXTypedValue::FromInt(value));
    }

    bool ScriptableEntity::SetVFXVec3(ScriptVFXHandle handle, const std::string& paramId, const glm::vec3& value) {
        if (!m_Entity || !m_Entity.GetScene() || !m_Entity.GetScene()->GetRuntimeScene()) return false;
        return m_Entity.GetScene()->GetRuntimeScene()->GetVFXSystem().SetInstanceParameter(
            ToVFXHandle(handle), paramId, VFXTypedValue::FromVec3(value));
    }

    bool ScriptableEntity::SetVFXColor(ScriptVFXHandle handle, const std::string& paramId, const glm::vec4& value) {
        if (!m_Entity || !m_Entity.GetScene() || !m_Entity.GetScene()->GetRuntimeScene()) return false;
        return m_Entity.GetScene()->GetRuntimeScene()->GetVFXSystem().SetInstanceParameter(
            ToVFXHandle(handle), paramId, VFXTypedValue::FromColor(value));
    }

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

    bool ScriptableEntity::ResetRigControl(const std::string& controlName) {
        if (!m_Entity || controlName.empty() || !m_Entity.HasComponent<AnimatorComponent>()) return false;
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        ac.PendingRigControlTransforms.erase(controlName);
        ac.PendingRigControlScalars.erase(controlName);
        ac.PendingRigControlResets.push_back(controlName);
        ac.RigControlStateDirty = true;
        return true;
    }

    void ScriptableEntity::ResetAllRigControls() {
        if (!m_Entity || !m_Entity.HasComponent<AnimatorComponent>()) return;
        auto& ac = m_Entity.GetComponent<AnimatorComponent>();
        ac.PendingRigControlTransforms.clear();
        ac.PendingRigControlScalars.clear();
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

}
