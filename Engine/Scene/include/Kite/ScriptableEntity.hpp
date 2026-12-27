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
#include <Kite/Entity.hpp>
#include <Kite/DestructionField.hpp>
#include <Kite/Export.hpp>
#include <Kite/Navigation/NavTypes.hpp>
#include <Kite/ChooserTable.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PhysicsHandles.hpp>
#include <Kite/SceneEventBus.hpp>
#include <Kite/ScenePhase.hpp>
#include <Kite/Timestep.hpp>
#include <Kite/UI/UIDataContext.hpp>
#include <Kite/WindField.hpp>
#include <Kite/WorldQueryRegistry.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>
#include <string>

namespace Kite {

    class SceneCommandBuffer;
    class PhysicsScene;
    struct AnimationEventBufferComponent;
    struct AnimationNotifyStateEvent;
    class CompiledMontage;
    class CompiledControllerProgram;

    struct CollisionInfo {
        Entity OtherEntity;
        glm::vec3 ContactPoint{ 0.0f };
        glm::vec3 Normal{ 0.0f, 1.0f, 0.0f };
        float Impulse = 0.0f;
    };

    // Extended collision/trigger telemetry borrowed during OnCollision* / OnTrigger* callbacks (keeps CollisionInfo & ABI v5 intact).
    struct CollisionDetail {
        Entity OtherEntity;
        glm::vec3 ContactPoint{ 0.0f };
        glm::vec3 Normal{ 0.0f, 1.0f, 0.0f };
        float RelativeImpactSpeed = 0.0f;
        float NormalImpulse = 0.0f;
        uint32_t SurfaceTagId = 0;
        uint32_t SelfSurfaceTagId = 0;
        uint32_t SubShapeIndex = 0;
        uint32_t SelfSubShapeIndex = 0;
        bool IsTrigger = false;
    };

    struct SceneHitResult {
        Entity HitEntity;
        glm::vec3 Position{ 0.0f };
        glm::vec3 Normal{ 0.0f, 1.0f, 0.0f };
        float Distance = 0.0f;
        float Fraction = 0.0f;
        uint32_t SubShapeIndex = 0;
        uint32_t SurfaceTagId = 0;
        bool IsTrigger = false;
    };

    enum class SceneQueryTriggerMode : uint8_t {
        Ignore = 0,
        Include = 1,
        TriggersOnly = 2
    };

    struct SceneMotionTypeMask {
        static constexpr uint8_t None = 0;
        static constexpr uint8_t Static = 1u << 0;
        static constexpr uint8_t Kinematic = 1u << 1;
        static constexpr uint8_t Dynamic = 1u << 2;
        static constexpr uint8_t All = Static | Kinematic | Dynamic;
    };

    struct SceneQueryFilter {
        uint32_t LayerMask = 0xFFFFFFFFu;
        SceneQueryTriggerMode TriggerMode = SceneQueryTriggerMode::Ignore;
        uint8_t MotionTypeMask = SceneMotionTypeMask::All;
        std::span<const Entity> IgnoreEntities{};
        std::span<const PhysicsBodyHandle> IgnoreBodies{};
        entt::entity SourceEntity = entt::null;
        bool IgnoreSelfHierarchy = false;
        bool HitBackFaces = false;
    };

    struct SceneOverlapResult {
        Entity HitEntity;
        PhysicsBodyHandle Body{};
        uint32_t SubShapeIndex = 0;
        uint32_t SurfaceTagId = 0;
        bool IsTrigger = false;
    };

    // ABI-safe POD handle matching VFXInstanceHandle slot/generation layout without pulling Engine/VFX headers.
    struct ScriptVFXHandle {
        uint32_t Slot = UINT32_MAX;
        uint32_t Generation = 0;

        bool IsValid() const { return Slot != UINT32_MAX && Generation != 0; }
        bool operator==(const ScriptVFXHandle&) const = default;
    };

    class ScriptableEntity {
    public:
        virtual ~ScriptableEntity() = default;

        template<typename T>
        T& GetComponent() {
            return m_Entity.GetComponent<T>();
        }

        template<typename T>
        const T& GetComponent() const {
            return m_Entity.GetComponent<T>();
        }

        template<typename T>
        bool HasComponent() const {
            return m_Entity.HasComponent<T>();
        }

        Entity GetEntity() const { return m_Entity; }
        void SetEntity(Entity entity) { m_Entity = entity; }
        UUID GetSlotID() const { return m_SlotID; }
        void SetSlotID(UUID slotID) { m_SlotID = slotID; }

        // Borrowed for the duration of the current fixed tick.
        const FixedTickContext* GetActiveFixedTickContext() const;
        // Borrowed only for the duration of an active OnCollision* / OnTrigger* callback (preserves KITE_SCRIPT_ABI_VERSION == 5).
        const CollisionDetail* GetActiveCollisionDetail() const;
        uint64_t GetLastCommittedTickId() const;
        bool RegisterScheduledTask(const std::string& name, uint32_t intervalTicks,
            uint32_t maxDeferralTicks, std::function<void(uint64_t)> callback);
        bool CancelScheduledTask(const std::string& name);
        KITE_API void NotifyTransformDiscontinuity();
        KITE_API void TeleportLocal(const glm::vec3& translation,
                           const glm::quat& rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
                           const glm::vec3& scale = glm::vec3(1.0f));

        // Non-virtual ABI v5 physics helpers (preserves vtable layout and KITE_SCRIPT_ABI_VERSION)
        void AddForce(const glm::vec3& force);
        void AddForceAtPosition(const glm::vec3& force, const glm::vec3& worldPosition);
        void AddTorque(const glm::vec3& torque);
        void AddImpulse(const glm::vec3& impulse);
        void AddImpulseAtPosition(const glm::vec3& impulse, const glm::vec3& worldPosition);
        void AddAngularImpulse(const glm::vec3& angularImpulse);
        glm::vec3 GetLinearVelocity() const;
        void SetLinearVelocity(const glm::vec3& velocity);
        glm::vec3 GetAngularVelocity() const;
        void SetAngularVelocity(const glm::vec3& velocity);
        glm::vec3 GetPointVelocity(const glm::vec3& worldPosition) const;
        bool Raycast(const glm::vec3& origin,
                     const glm::vec3& direction,
                     float maxDistance,
                     SceneHitResult& outHit,
                     const SceneQueryFilter& filter = {}) const;
        bool RaycastAll(const glm::vec3& origin,
                        const glm::vec3& direction,
                        float maxDistance,
                        std::vector<SceneHitResult>& outHits,
                        const SceneQueryFilter& filter = {}) const;
        bool RaycastAny(const glm::vec3& origin,
                        const glm::vec3& direction,
                        float maxDistance,
                        const SceneQueryFilter& filter = {}) const;
        bool SphereCast(const glm::vec3& origin,
                        float radius,
                        const glm::vec3& direction,
                        float maxDistance,
                        SceneHitResult& outHit,
                        const SceneQueryFilter& filter = {}) const;
        bool BoxCast(const glm::vec3& center,
                     const glm::vec3& halfExtents,
                     const glm::quat& orientation,
                     const glm::vec3& direction,
                     float maxDistance,
                     SceneHitResult& outHit,
                     const SceneQueryFilter& filter = {}) const;
        bool CapsuleCast(const glm::vec3& center,
                         float radius,
                         float halfHeight,
                         const glm::quat& orientation,
                         const glm::vec3& direction,
                         float maxDistance,
                         SceneHitResult& outHit,
                         const SceneQueryFilter& filter = {}) const;
        bool OverlapSphere(const glm::vec3& center,
                           float radius,
                           std::vector<SceneOverlapResult>& outResults,
                           const SceneQueryFilter& filter = {}) const;
        bool OverlapBox(const glm::vec3& center,
                        const glm::vec3& halfExtents,
                        const glm::quat& orientation,
                        std::vector<SceneOverlapResult>& outResults,
                        const SceneQueryFilter& filter = {}) const;
        bool OverlapCapsule(const glm::vec3& center,
                            float radius,
                            float halfHeight,
                            const glm::quat& orientation,
                            std::vector<SceneOverlapResult>& outResults,
                            const SceneQueryFilter& filter = {}) const;
        bool CollidePoint(const glm::vec3& point,
                          std::vector<SceneOverlapResult>& outResults,
                          const SceneQueryFilter& filter = {}) const;
        bool ClosestPoint(const glm::vec3& point,
                          float maxDistance,
                          SceneHitResult& outHit,
                          const SceneQueryFilter& filter = {}) const;

        // Hierarchy Traversal & Relationship Helpers
        Entity GetParent() const { return m_Entity.GetParent(); }
        void SetParent(Entity parent, bool keepWorldPosition = true) { m_Entity.SetParent(parent, keepWorldPosition); }
        std::vector<Entity> GetChildren() const { return m_Entity.GetChildren(); }
        size_t GetChildCount() const { return m_Entity.GetChildCount(); }
        Entity FindChildByTag(const std::string& tag, bool recursive = true) const { return m_Entity.FindChildByTag(tag, recursive); }
        void ForEachChild(const std::function<void(Entity)>& func, bool recursive = true) const { m_Entity.ForEachChild(func, recursive); }
        bool IsChildOf(Entity potentialParent) const { return m_Entity.IsChildOf(potentialParent); }
        const std::string& GetName() const { return m_Entity.GetName(); }
        glm::mat4 GetWorldTransform() const { return m_Entity.GetWorldTransform(); }
        glm::mat4 RecomputeWorldTransform() { return m_Entity.RecomputeWorldTransform(); }

        // Non-virtual ABI-safe animation event helpers (preserves vtable layout and KITE_SCRIPT_ABI_VERSION)
        template<typename TBuffer = AnimationEventBufferComponent>
        bool HasAnimationEvents() const {
            return m_Entity.HasComponent<TBuffer>() && !m_Entity.GetComponent<TBuffer>().Events.empty();
        }

        template<typename TBuffer = AnimationEventBufferComponent>
        const TBuffer* GetAnimationEvents() const {
            return m_Entity.HasComponent<TBuffer>() ? &m_Entity.GetComponent<TBuffer>() : nullptr;
        }

        template<typename TBuffer = AnimationEventBufferComponent>
        bool HasAnimationNotifyStateEvents() const {
            return m_Entity.HasComponent<TBuffer>() && !m_Entity.GetComponent<TBuffer>().NotifyStateEvents.empty();
        }

        template<typename TBuffer = AnimationEventBufferComponent>
        const TBuffer* GetAnimationNotifyStateEvents() const {
            return m_Entity.HasComponent<TBuffer>() ? &m_Entity.GetComponent<TBuffer>() : nullptr;
        }

        // Non-virtual ABI-safe Montage & NotifyState helpers (preserves vtable layout and KITE_SCRIPT_ABI_VERSION == 5)
        KITE_API bool RegisterAnimationNotifyStateHandler(std::function<void(const AnimationNotifyStateEvent&)> callback);
        KITE_API void UnregisterAnimationNotifyStateHandlers();
        KITE_API uint64_t MontagePlay(const std::shared_ptr<const CompiledMontage>& montage,
                                      const std::string& startSection = "",
                                      float playRate = 1.0f,
                                      float blendInOverride = -1.0f);
        KITE_API bool MontageStop(uint64_t handle, float blendOutOverride = -1.0f);
        KITE_API bool MontageJumpToSection(uint64_t handle, const std::string& sectionName, bool inertialize = true);
        KITE_API bool MontageSetNextSection(uint64_t handle, const std::string& sectionName, const std::string& nextSectionName);
        KITE_API bool IsMontageActive(uint64_t handle = 0) const;
        KITE_API bool LinkAnimLayer(const std::string& slotName,
                                    const std::shared_ptr<const CompiledControllerProgram>& subProgram,
                                    float blendSeconds = 0.15f,
                                    std::string* outDiagnostic = nullptr);
        KITE_API bool UnlinkAnimLayer(const std::string& slotName, float blendSeconds = 0.15f);
        KITE_API bool IsAnimLayerLinked(const std::string& slotName) const;
        KITE_API bool SetMotionMatchQuery(const PoseSearchQuery& query);
        KITE_API bool SetMotionMatchEventTag(std::string_view tag, float costBias = -0.5f, bool requireExact = false);
        KITE_API bool ClearMotionMatchEventTag();
        KITE_API bool SetMotionMatchBranchInOnly(bool branchInOnly, float branchInBias = 0.0f);
        KITE_API PoseSearchResult GetLastMotionMatchResult() const;
        KITE_API int32_t GetMotionMatchActiveClipIndex() const;
        KITE_API float GetMotionMatchActiveTime() const;
        KITE_API bool SetRigControlTransform(const std::string& controlName,
                                             const glm::vec3& position,
                                             const glm::quat& rotation,
                                             const glm::vec3& scale = glm::vec3(1.0f));
        KITE_API bool SetRigControlFloat(const std::string& controlName, float value);
        KITE_API bool SetRigControlBool(const std::string& controlName, bool value);
        KITE_API bool ResetRigControl(const std::string& controlName);
        KITE_API void ResetAllRigControls();

        // Unified Actor State, Layer & GameplayTag Helpers
        void SetEnabled(bool enabled) { m_Entity.SetEnabled(enabled); }
        bool IsEnabledSelf() const { return m_Entity.IsEnabledSelf(); }
        bool IsEnabledInHierarchy() const { return m_Entity.IsEnabledInHierarchy(); }
        void SetVisible(bool visible) { m_Entity.SetVisible(visible); }
        bool IsVisibleSelf() const { return m_Entity.IsVisibleSelf(); }
        bool IsVisibleInHierarchy() const { return m_Entity.IsVisibleInHierarchy(); }
        void SetHiddenInGame(bool hiddenInGame) { m_Entity.SetHiddenInGame(hiddenInGame); }
        bool IsHiddenInGame() const { return m_Entity.IsHiddenInGame(); }
        void SetEditorOnly(bool editorOnly) { m_Entity.SetEditorOnly(editorOnly); }
        bool IsEditorOnly() const { return m_Entity.IsEditorOnly(); }
        void SetLayer(u8 layer) { m_Entity.SetLayer(layer); }
        u8 GetLayer() const { return m_Entity.GetLayer(); }
        bool AddGameplayTag(const std::string& tag) { return m_Entity.AddGameplayTag(tag); }
        bool RemoveGameplayTag(std::string_view tag) { return m_Entity.RemoveGameplayTag(tag); }
        bool HasGameplayTag(std::string_view tag, bool includeSubtags = false) const { return m_Entity.HasGameplayTag(tag, includeSubtags); }
        std::vector<Entity> FindEntitiesByGameplayTag(std::string_view tag, bool includeSubtags = false) const;
        std::vector<Entity> FindEntitiesInLayer(u8 layer) const;

        // Owner-Scoped Gameplay Event Bus & Possession Helpers
        u64 SubscribeEvent(std::string eventName, SceneEventBus::CallbackFn callback);
        bool UnsubscribeEvent(u64 subscriptionId);
        void PublishEvent(SceneEvent event);
        void PossessPawn(Entity pawn);
        void UnpossessPawn();
        Entity GetPossessedPawn() const;

        // Non-virtual ABI-safe VFX Gameplay Control & Socket Spawning (M20-04.3, keeps KITE_SCRIPT_ABI_VERSION == 5)
        ScriptVFXHandle SpawnVFXAtWorld(const std::string& assetPath,
                                        const glm::vec3& worldPos,
                                        const glm::quat& worldRot = glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
                                        bool autoPlay = true);
        ScriptVFXHandle SpawnVFXAtSocket(Entity socketEntity,
                                         const std::string& assetPath,
                                         bool autoPlay = true);
        ScriptVFXHandle GetEntityVFXHandle(Entity targetEntity = {}) const;
        bool IsVFXHandleValid(ScriptVFXHandle handle) const;
        void PlayVFX(ScriptVFXHandle handle);
        void PauseVFX(ScriptVFXHandle handle);
        void ResumeVFX(ScriptVFXHandle handle);
        void StopVFXEmitting(ScriptVFXHandle handle);
        void StopVFXAndClear(ScriptVFXHandle handle);
        void RestartVFX(ScriptVFXHandle handle);
        void EmitVFXBurst(ScriptVFXHandle handle,
                          uint32_t count,
                          const glm::vec3& worldPos,
                          const glm::quat& worldRot = glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
        void NotifyVFXTeleportCut(ScriptVFXHandle handle);
        bool SetVFXFloat(ScriptVFXHandle handle, const std::string& paramId, float value);
        bool SetVFXBool(ScriptVFXHandle handle, const std::string& paramId, bool value);
        bool SetVFXInt(ScriptVFXHandle handle, const std::string& paramId, int32_t value);
        bool SetVFXVec3(ScriptVFXHandle handle, const std::string& paramId, const glm::vec3& value);
        bool SetVFXColor(ScriptVFXHandle handle, const std::string& paramId, const glm::vec4& value);

        // Gameplay SDK Helpers (deferred mutations, sibling scripts, prefab spawning)
        SceneCommandBuffer& GetCommandBuffer();
        PhysicsScene* GetPhysicsScene() const;
        void DestroySelf();
        Entity InstantiatePrefab(const std::filesystem::path& filepath,
                                 const glm::vec3& spawnPosition = glm::vec3(0.0f));
        std::vector<ScriptableEntity*> GetAllScripts() const;

        template<typename T>
        T* GetScript() const {
            for (ScriptableEntity* script : GetAllScripts()) {
                if (auto* cast = dynamic_cast<T*>(script)) {
                    return cast;
                }
            }
            return nullptr;
        }

        // Scoped Canvas2D UI Bridge & Host Runtime Control
        KITE_API UIDataContext* GetUIDataContext() const;

        template<typename T>
        void SetUI(std::string_view key, T&& value) {
            if (auto* ctx = GetUIDataContext()) {
                ctx->Set(key, std::forward<T>(value));
            }
        }

        KITE_API void RegisterUIAction(std::string_view actionName, std::function<void()> callback);
        KITE_API void UnregisterUIActions();
        KITE_API void RequestPause(bool paused);
        KITE_API bool IsPaused() const;
        KITE_API void RequestQuit();
        KITE_API float GetUnscaledDeltaTime() const;
        KITE_API float GetTimeScale() const;
        KITE_API void SetTimeScale(float timeScale);
        KITE_API void RequestSceneLoad(const std::filesystem::path& scenePath);

        // Non-virtual ABI v5 navigation helpers (preserves vtable layout and KITE_SCRIPT_ABI_VERSION)
        KITE_API Navigation::NavPathResult FindNavPath(
            const glm::vec3& start,
            const glm::vec3& end,
            uint32_t agentTypeId = 0,
            const Navigation::NavQueryFilter& filter = {},
            const glm::vec3& halfExtents = { 2.0f, 4.0f, 2.0f }) const;
        KITE_API Navigation::NavRaycastHit RaycastNavMesh(
            const glm::vec3& start,
            const glm::vec3& end,
            uint32_t agentTypeId = 0,
            const Navigation::NavQueryFilter& filter = {},
            const glm::vec3& halfExtents = { 2.0f, 4.0f, 2.0f }) const;
        KITE_API Navigation::NavPointSample SampleNavMeshPoint(
            const glm::vec3& point,
            uint32_t agentTypeId = 0,
            const Navigation::NavQueryFilter& filter = {},
            const glm::vec3& halfExtents = { 2.0f, 4.0f, 2.0f }) const;
        KITE_API bool SetNavDestination(const glm::vec3& target);
        KITE_API bool StopNavAgent();
        KITE_API Navigation::NavCrowdAgentState GetNavAgentState() const;

        // Non-virtual ABI v5 environment helper (preserves vtable layout and KITE_SCRIPT_ABI_VERSION)
        KITE_API WindSample SampleWind(const glm::vec3& worldPos, uint32_t layerMask = 0xFFFFFFFFu) const;

        // Non-virtual ABI v5 world-authoring queries (preserves vtable layout and KITE_SCRIPT_ABI_VERSION)
        KITE_API TerrainSurfaceSample SampleTerrainSurface(float worldX, float worldZ) const;
        KITE_API SplineQuerySample SampleSplineAtDistance(Entity splineEntity, float distance) const;
        KITE_API SplineQuerySample ClosestPointOnSpline(Entity splineEntity, const glm::vec3& worldPos) const;
        KITE_API float GetSplineLength(Entity splineEntity = Entity{}) const;
        KITE_API SplineQuerySample SampleSplineAtParam(Entity splineEntity, float t01) const;
        KITE_API uint32_t GetSplinePointCount(Entity splineEntity = Entity{}) const;
        KITE_API SplineControlPointQuery GetSplineControlPoint(Entity splineEntity, uint32_t index) const;
        KITE_API float SampleSplineAttribute(Entity splineEntity, uint32_t attrIndex, float distance, float defaultValue = 0.0f) const;
        KITE_API bool ClearSplinePoints(Entity splineEntity = Entity{}) const;
        KITE_API bool AddSplinePoint(Entity splineEntity, const glm::vec3& localPos, float width = -1.0f, float rollDeg = 0.0f) const;
        KITE_API bool SetSplinePoint(Entity splineEntity, uint32_t index, const glm::vec3& localPos, float width = -1.0f, float rollDeg = 0.0f) const;
        KITE_API bool RebuildSpline(Entity splineEntity = Entity{}) const;
        [[nodiscard]] KITE_API FoliageFellResult FellFoliageInstance(const glm::vec3& worldPos, float searchRadius = 2.0f) const;
        [[nodiscard]] KITE_API WaterSurfaceSample SampleWaterSurface(double worldX, double worldZ) const;
        [[nodiscard]] KITE_API WaterSurfaceSample SampleWaterSurface(const glm::vec3& worldPos) const;

        // Non-virtual ABI v5 AI plugin helpers (preserves vtable layout and KITE_SCRIPT_ABI_VERSION)
        KITE_API bool ReportAINoiseStimulus(const glm::vec3& position, float radius, float loudness = 1.0f, uint64_t sourceEntityId = 0u) const;
        KITE_API bool ReportAIDamageStimulus(uint64_t victimEntityId, uint64_t attackerEntityId, float amount, const glm::vec3& hitPosition) const;
        KITE_API bool SetAIBlackboardFloat(const std::string& key, float value) const;
        KITE_API bool SetAIBlackboardBool(const std::string& key, bool value) const;
        KITE_API float GetAIBlackboardFloat(const std::string& key, float defaultValue = 0.0f) const;
        KITE_API bool GetAIBlackboardBool(const std::string& key, bool defaultValue = false) const;

        // Non-virtual ABI v5 Audio 2.0 helpers (preserves vtable layout and KITE_SCRIPT_ABI_VERSION == 5)
        KITE_API uint64_t PlaySoundCue(const std::string& cuePath, const glm::vec3& position, float volumeScale = 1.0f, float pitchScale = 1.0f) const;
        KITE_API uint64_t PlaySoundCue2D(const std::string& cuePath, float volumeScale = 1.0f, float pitchScale = 1.0f) const;
        KITE_API bool SetBusVolume(const std::string& busName, float volume) const;
        KITE_API float GetBusVolume(const std::string& busName) const;
        KITE_API bool PushMixerSnapshot(const std::string& snapshotName, float fadeSeconds = 0.25f) const;
        KITE_API bool PopMixerSnapshot(float fadeSeconds = 0.25f) const;
        KITE_API void SetAudioSwitch(const std::string& paramName, const std::string& value) const;

        // Non-virtual ABI v5 Motion Matching 2.0 / ChooserTable helper (preserves KITE_SCRIPT_ABI_VERSION == 5)
        KITE_API bool EvaluateChooser(const std::string& chooserAssetPath,
                                      const ChooserEvalContext& ctx,
                                      ChooserEvalResult& outResult,
                                      std::string* outResolvedAssetRef = nullptr) const;

        // Non-virtual ABI v5 Weather helpers (preserves vtable layout and KITE_SCRIPT_ABI_VERSION == 5)
        KITE_API float GetTimeOfDay() const;
        KITE_API bool SetTimeOfDay(float hours) const;
        KITE_API bool SetWeatherPreset(std::string_view presetOrProfilePath, float transitionSeconds = 5.0f) const;
        KITE_API float GetWeatherWetness() const;
        KITE_API float GetWeatherSnow() const;
        KITE_API bool IsPositionSheltered(const glm::vec3& worldPos) const;

        // Non-virtual ABI v5 networking helpers (M63-C0.2; preserves KITE_SCRIPT_ABI_VERSION == 5)
        KITE_API bool IsServer() const;
        KITE_API bool IsClient() const;
        KITE_API bool HasAuthority() const;
        KITE_API uint32_t GetLocalPeerId() const;
        KITE_API bool SendServerRPC(std::string_view name, const std::vector<uint8_t>& payload = {}, bool reliable = true);
        KITE_API bool SendClientRPC(uint32_t targetPeerId, std::string_view name, const std::vector<uint8_t>& payload = {}, bool reliable = true);
        KITE_API bool SendMulticastRPC(std::string_view name, const std::vector<uint8_t>& payload = {}, bool reliable = true);

        // Non-virtual ABI v5 DynamicMaterialInstance & MaterialParameterCollection helpers
        KITE_API bool CreateDynamicMaterialInstance(uint32_t slot = 0u);
        KITE_API bool SetMaterialScalar(std::string_view name, float value, uint32_t slot = 0u);
        KITE_API bool SetMaterialVector(std::string_view name, const glm::vec4& value, uint32_t slot = 0u);
        KITE_API bool SetMaterialTexture(std::string_view name, std::string_view vfsPath, uint32_t slot = 0u);
        KITE_API bool SetMaterialCollectionScalar(std::string_view collectionPath, std::string_view name, float value) const;
        KITE_API bool SetMaterialCollectionVector(std::string_view collectionPath, std::string_view name, const glm::vec4& value) const;

        // Non-virtual ABI v5 Destruction 1.0 helpers (M70-D0.1; preserves KITE_SCRIPT_ABI_VERSION == 5)
        KITE_API uint32_t ApplyDestructibleRadialDamage(const glm::vec3& worldCenter,
                                                        float radius,
                                                        float damage,
                                                        float impulse = 10.0f,
                                                        float falloff = 1.0f) const;
        KITE_API bool ApplyDestructiblePointDamage(Entity target,
                                                   const glm::vec3& worldPoint,
                                                   const glm::vec3& worldDir,
                                                   float damage,
                                                   float impulse = 10.0f) const;
        KITE_API float GetDestructibleIntactRatio(Entity target = Entity{}) const;
        KITE_API bool ResetDestructible(Entity target = Entity{}) const;
        KITE_API uint32_t ApplyDestructionField(const DestructionFieldDesc& field) const;

        // Non-virtual ABI v5 Plugin 2.0 contract & event helpers (preserves KITE_SCRIPT_ABI_VERSION == 5)
        KITE_API const void* QueryPluginContractRaw(const char* contractId, uint32_t minStructSize) const;
        KITE_API bool PublishPluginEventRaw(const char* topic, const void* payload, uint32_t payloadBytes);
        KITE_API bool SubscribePluginEventRaw(const char* topic,
                                              void (*callback)(void* userData, const char* topic,
                                                               const void* payload, uint32_t payloadBytes),
                                              void* userData);
        KITE_API void UnsubscribePluginEvents();

        template<typename T>
        const T* QueryPluginContract(const char* contractId) const {
            return static_cast<const T*>(QueryPluginContractRaw(contractId, static_cast<uint32_t>(sizeof(T))));
        }

        template<typename T>
        bool PublishPluginEvent(const char* topic, const T& payload) {
            static_assert(std::is_trivially_copyable_v<T>, "PluginBus event payloads must be trivially copyable POD");
            return PublishPluginEventRaw(topic, &payload, static_cast<uint32_t>(sizeof(T)));
        }

        virtual void OnCreate() {}
        virtual void OnEnable() {}
        virtual void OnDisable() {}
        virtual void OnUpdate(Timestep ts) {}
        virtual void OnFixedUpdate(Timestep ts) {}
        virtual void OnLateUpdate(Timestep ts) {}
        virtual void OnCollisionEnter(const CollisionInfo& collision) { (void)collision; }
        virtual void OnCollisionStay(const CollisionInfo& collision) { (void)collision; }
        virtual void OnCollisionExit(const CollisionInfo& collision) { (void)collision; }
        virtual void OnTriggerEnter(Entity other) { (void)other; }
        virtual void OnTriggerStay(Entity other) { (void)other; }
        virtual void OnTriggerExit(Entity other) { (void)other; }
        virtual void OnDestroy() {}

    private:
        Entity m_Entity;
        UUID m_SlotID{ 0 };
        friend class Scene;
        friend class SceneScriptBridge;
    };

}
