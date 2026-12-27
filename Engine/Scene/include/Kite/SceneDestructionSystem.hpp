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
#include <Kite/DestructionField.hpp>
#include <Kite/DestructibleMeshAsset.hpp>
#include <Kite/PhysicsHandles.hpp>
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Kite {

    class Scene;
    class PhysicsScene;

    struct DestructibleChunkDrawInstance {
        const DestructibleMeshData* Asset = nullptr;
        uint32_t ChunkIndex = 0u;
        glm::mat4 WorldTransform{1.0f};
        float FadeAlpha = 1.0f;
        uint32_t ExteriorMatHash = 0u;
        uint32_t InteriorMatHash = 0u;
    };

    struct DestructibleStaticBatchDraw {
        const DestructibleMeshData* Asset = nullptr;
        std::uintptr_t EntityKey = 0;
        uint64_t StaticVersion = 0ull;
        glm::mat4 BaseWorldTransform{1.0f};
        std::vector<uint32_t> GroundedChunkIndices;
    };

    struct DestructionImpactEvent {
        entt::entity Entity = entt::null;
        glm::vec3 WorldPoint{0.0f};
        glm::vec3 WorldDirection{0.0f, 1.0f, 0.0f};
        float Damage = 0.0f;
        float Impulse = 0.0f;
        uint32_t ChunksDetached = 0u;
        uint32_t MicroDebrisCount = 0u;
        bool TriggeredAudio = false;
        bool SpawnScorchDecal = false;
    };

    class SceneDestructionSystem {
    public:
        struct DebrisPoolConfig {
            uint32_t MaxActiveDebrisBodies = 128u;
            uint32_t MaxTrailingDebrisBodies = 8u;
            float TrailDustMinSpeed = 2.2f;
            float MaxDebrisLifetimeSec = 12.0f;
            float DebrisFadeOutSec = 2.0f;
            float MinAudioCooldownSec = 0.08f;
            uint32_t MaxAudioBurstsPerFrame = 4u;
        };

        struct DynamicBodyEntry {
            entt::entity Owner = entt::null;
            PhysicsBodyHandle Body{};
            std::vector<uint32_t> ChunkIndices;
            bool IsMacroCluster = false;
            float L1Strain = 0.0f;
            float AgeSec = 0.0f;
            float TrailDustAccumSec = 0.0f;
            float LifetimeSec = 12.0f;
            float FadeOutSec = 2.0f;
            glm::vec3 LastVelocity{0.0f};
            glm::vec3 SpawnPosition{0.0f};
            glm::quat SpawnRotation{1.0f, 0.0f, 0.0f, 0.0f};
        };

        enum class ChunkState : uint8_t {
            StaticGrounded = 0,
            DetachedDynamic = 1,
            Removed = 2
        };

        struct ActiveEntityState {
            std::shared_ptr<const DestructibleMeshData> Asset;
            glm::mat4 BaseWorldTransform{1.0f};
            glm::mat4 BaseWorldTransformInv{1.0f};
            glm::vec3 BaseWorldPos{0.0f};
            glm::quat BaseWorldRot{1.0f, 0.0f, 0.0f, 0.0f};
            glm::vec3 BaseWorldScale{1.0f};
            uint64_t StaticGeometryVersion = 1ull;
            PhysicsBodyHandle StaticBody{};
            bool HidOriginalMesh = false;
            std::vector<ChunkState> ChunkStates;
            std::vector<float> EdgeStrain;
            std::vector<uint8_t> EdgeSevered;
            std::vector<uint32_t> ActiveBodyIds; // indices into m_DynamicBodies? Managed via Owner match
        };

        KITE_API SceneDestructionSystem() = default;
        KITE_API ~SceneDestructionSystem() = default;

        KITE_API void SetPoolConfig(const DebrisPoolConfig& cfg) { m_PoolConfig = cfg; }
        const DebrisPoolConfig& GetPoolConfig() const { return m_PoolConfig; }

        // Optional in-memory asset registration (used by tests, editor previews & preloaded caches).
        KITE_API void RegisterAsset(const std::string& pathKey, std::shared_ptr<const DestructibleMeshData> data);
        KITE_API void InvalidateAssetCache(const std::string& pathKey = "");
        KITE_API std::shared_ptr<const DestructibleMeshData> ResolveAsset(const std::string& pathKey) const;

        KITE_API void SetImpactCallback(std::function<void(const DestructionImpactEvent&)> cb) { m_ImpactCallback = std::move(cb); }

        KITE_API bool ApplyPointDamage(Scene& scene,
                                       PhysicsScene* physicsScene,
                                       entt::entity entity,
                                       const glm::vec3& worldPoint,
                                       const glm::vec3& worldDir,
                                       float damage,
                                       float impulse = 10.0f);

        KITE_API uint32_t ApplyRadialDamage(Scene& scene,
                                            PhysicsScene* physicsScene,
                                            const glm::vec3& worldCenter,
                                            float radius,
                                            float damage,
                                            float impulse = 10.0f,
                                            float falloff = 1.0f);

        // Unified Physics / Destruction / VFX field query (RadialImpulse, CuttingBeam, GravityVortex)
        KITE_API DestructionFieldResult ApplyField(Scene& scene,
                                                   PhysicsScene* physicsScene,
                                                   const DestructionFieldDesc& field);

        KITE_API bool ResetDestructible(Scene& scene, PhysicsScene* physicsScene, entt::entity entity);
        KITE_API bool ApplyDestroyedChunkMask(Scene& scene, PhysicsScene* physicsScene, entt::entity entity);

        KITE_API void Step(Scene& scene, PhysicsScene* physicsScene, float dt);
        KITE_API void Clear(PhysicsScene* physicsScene = nullptr);
        KITE_API void TeardownEntity(entt::entity entity, PhysicsScene* physicsScene = nullptr);

        KITE_API void CollectActiveChunkDraws(std::vector<DestructibleChunkDrawInstance>& outDraws,
                                              PhysicsScene* physicsScene = nullptr) const;
        KITE_API void CollectActiveStaticBatches(std::vector<DestructibleStaticBatchDraw>& outBatches) const;
        KITE_API void CollectActiveDynamicAndPreviewDraws(std::vector<DestructibleChunkDrawInstance>& outDraws,
                                                          PhysicsScene* physicsScene = nullptr) const;

        // Telemetry & diagnostics (read by tests and Editor connectivity overlay)
        size_t GetActiveFracturedEntityCount() const { return m_ActiveEntities.size(); }
        size_t GetActiveDebrisBodyCount() const { return m_DynamicBodies.size(); }
        size_t GetActiveScorchDecalCount() const { return m_ScorchDecals.size(); }
        uint32_t GetLastImpactDetachedCount() const { return m_LastImpactDetachedCount; }
        uint32_t GetTotalAudioTriggers() const { return m_TotalAudioTriggers; }
        uint32_t GetTotalAudioThrottled() const { return m_TotalAudioThrottled; }
        uint32_t GetTotalMacroClustersSpawned() const { return m_TotalMacroClustersSpawned; }
        uint32_t GetTotalSubFractures() const { return m_TotalSubFractures; }
        uint32_t GetTotalRecycledBodies() const { return m_TotalRecycledBodies; }
        uint64_t GetTotalVfxChipsSpawned() const { return m_TotalVfxChipsSpawned; }
        uint64_t GetTotalTrailDustBursts() const { return m_TotalTrailDustBursts; }
        const ActiveEntityState* FindActiveState(entt::entity entity) const;

        // Editor Fracture Tool live preview (Exploded View & Anchor Support box)
        KITE_API void SetPreviewExplodedFactor(Scene& scene, entt::entity entity, float factor);
        KITE_API void SetPreviewAnchorBox(entt::entity entity, bool enabled, const glm::vec3& localMin, const glm::vec3& localMax);
        KITE_API bool HasActivePreview(entt::entity entity) const;
        bool HasAnyActiveDraws() const { return !m_ActiveEntities.empty() || !m_PreviewStates.empty(); }

        // Debug connectivity visualization helper (M70-D0 ShowDestructionConnectivity)
        KITE_API void DrawConnectivityDebug(PhysicsScene& physicsScene, entt::entity filterEntity = entt::null) const;

        // Optional Scene pointer used when Clear() destroys transient scorch decals
        void BindScene(Scene* scene) noexcept { m_BoundScene = scene; }

    private:
        struct PreviewEntityState {
            std::shared_ptr<const DestructibleMeshData> Asset;
            glm::mat4 BaseWorldTransform{1.0f};
            float ExplodedFactor = 0.0f;
            bool ShowAnchorBox = false;
            glm::vec3 AnchorBoxMin{0.0f};
            glm::vec3 AnchorBoxMax{0.0f};
        };

        struct ScorchDecalEntry {
            entt::entity Entity = entt::null;
            float HeatAgeSec = 0.0f;
            bool IsMolten = false;
            glm::vec3 WorldPos{0.0f};
        };

        KITE_API static glm::mat4 ComputeAssetBaseTransform(const entt::registry& reg,
                                                            entt::entity entity,
                                                            const glm::mat4& entityWorldMatrix,
                                                            const DestructibleMeshData& asset);
        bool EnsureFractured(Scene& scene, PhysicsScene* physicsScene, entt::entity entity, bool clearDestroyedBits = true);
        void SpawnOrRecycleScorchDecal(Scene& scene, const glm::vec3& worldPoint, const glm::vec3& worldDir);
        void SpawnMeltScorchDecal(Scene& scene, const glm::vec3& worldPoint, const glm::vec3& worldNormal);
        void RunConnectivityBFSAndDetach(Scene& scene,
                                         PhysicsScene* physicsScene,
                                         entt::entity entity,
                                         ActiveEntityState& state,
                                         const glm::vec3& blastCenter,
                                         const glm::vec3& blastDir,
                                         float impulse);
        void RebuildStaticGroundedBody(PhysicsScene* physicsScene, entt::entity entity, ActiveEntityState& state);
        void SpawnClusterBody(PhysicsScene* physicsScene,
                              entt::entity entity,
                              ActiveEntityState& state,
                              const std::vector<uint32_t>& chunks,
                              bool isMacroCluster,
                              const glm::vec3& blastCenter,
                              const glm::vec3& blastDir,
                              float impulse,
                              const glm::vec3& inheritVel);
        void EnforceDebrisPoolCap(PhysicsScene* physicsScene);
        void DestroyDynamicBodyAt(size_t index, PhysicsScene* physicsScene);
        void UpdateIntactRatio(Scene& scene, entt::entity entity, const ActiveEntityState& state);
        bool TryEmitAudioBurst();

        DebrisPoolConfig m_PoolConfig{};
        std::unordered_map<std::string, std::shared_ptr<const DestructibleMeshData>> m_AssetCache;
        std::unordered_map<entt::entity, ActiveEntityState> m_ActiveEntities;
        std::unordered_map<entt::entity, PreviewEntityState> m_PreviewStates;
        std::vector<DynamicBodyEntry> m_DynamicBodies;
        std::deque<ScorchDecalEntry> m_ScorchDecals;
        Scene* m_BoundScene = nullptr;

        // Pre-reserved zero-alloc BFS scratch buffers (reused across all impacts)
        std::vector<uint32_t> m_BfsQueue;
        std::vector<uint8_t> m_BfsVisited;
        std::vector<uint8_t> m_GroundedMask;
        std::vector<uint32_t> m_IslandScratch;
        std::vector<uint32_t> m_ClusterScratch;
        std::vector<glm::vec3> m_LastDetachedWorldPositions;
        std::vector<size_t> m_SubFractureScratch;

        std::function<void(const DestructionImpactEvent&)> m_ImpactCallback;
        float m_ClockSec = 0.0f;
        float m_LastAudioTimeSec = -100.0f;
        uint32_t m_AudioBurstsThisFrame = 0u;
        uint32_t m_LastImpactDetachedCount = 0u;
        uint32_t m_TotalAudioTriggers = 0u;
        uint32_t m_TotalAudioThrottled = 0u;
        uint32_t m_TotalMacroClustersSpawned = 0u;
        uint32_t m_TotalSubFractures = 0u;
        uint32_t m_TotalRecycledBodies = 0u;
        uint64_t m_TotalVfxChipsSpawned = 0ull;
        uint64_t m_TotalTrailDustBursts = 0ull;
    };

} // namespace Kite
