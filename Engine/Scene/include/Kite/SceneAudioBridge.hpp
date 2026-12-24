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
#include <Kite/AudioAcoustics.hpp>
#include <Kite/Export.hpp>
#include <Kite/Types.hpp>
#include <Kite/Timestep.hpp>
#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <memory>

namespace Kite {

    class SceneData;
    class PhysicsScene;
    struct PhysicsImpactAudioComponent;
    class SurfaceAudioTable;

    struct SceneAudioOcclusionSettings {
        u32 MaxOcclusionQueriesPerTick = 8;
        float ObstructionRayOffset = 0.35f;
    };

    class SceneAudioBridge {
    public:
        // Initialize audio sources and trigger PlayOnAwake
        KITE_API static void OnRuntimeStart(SceneData& scene);

        // Update listener velocity/transform, spatial sources, reverb zones, Doppler, virtualization, and budgeted occlusion
        KITE_API static void OnUpdate(SceneData& scene, Timestep ts, PhysicsScene* physicsScene = nullptr);

        // Stop all active audio sources and clear runtime impact/occlusion state
        KITE_API static void OnRuntimeStop(SceneData& scene);

        // Return cached scene wind speed (m/s) sampled at the active audio listener on the latest OnUpdate
        KITE_API static float GetListenerWindSpeed(const SceneData& scene);

        // Return cached water submersion depth (meters, 0 if above water) and flow speed (m/s) at the listener
        KITE_API static float GetListenerUnderwaterDepth(const SceneData& scene);
        KITE_API static float GetListenerWaterFlowSpeed(const SceneData& scene);

        // Return blended reverb zone state at the active audio listener (M61-C0.1)
        KITE_API static BlendedReverbState GetListenerReverbState(const SceneData& scene);

        // M22 dormancy hook for voice virtualization (M61-C1.1)
        KITE_API static void OnEntityDormancyChanged(SceneData& scene, entt::entity entityID, bool dormant);

        // SurfaceAudioTable attachment & AnimationEvent SFX processing (M61-D0.1)
        KITE_API static void SetSurfaceAudioTable(SceneData& scene, std::shared_ptr<SurfaceAudioTable> table);
        KITE_API static std::shared_ptr<SurfaceAudioTable> GetSurfaceAudioTable(const SceneData& scene);
        KITE_API static u32 ProcessAnimationAudioEvents(SceneData& scene, PhysicsScene* physicsScene = nullptr);

        // Clean up entity audio on destruction
        static void TeardownEntityAudio(SceneData& scene, entt::entity entityID);

        // Synchronize entity active state with audio playback
        static void SyncEntityState(SceneData& scene, entt::entity entityID);

        // Evaluate physics impact contact against PhysicsImpactAudioComponent cooldown/impulse/surface rules
        static bool OnPhysicsContact(SceneData& scene,
                                     entt::entity selfEntity,
                                     u64 otherPairKey,
                                     float relativeImpactSpeed,
                                     float normalImpulse,
                                     u32 otherSurfaceTagId,
                                     const glm::vec3& contactPoint,
                                     bool isTrigger);

        KITE_API static void SetOcclusionSettings(SceneData& scene, const SceneAudioOcclusionSettings& settings);
        KITE_API static SceneAudioOcclusionSettings GetOcclusionSettings(const SceneData& scene);
        KITE_API static u32 GetLastTickOcclusionQueryCount(const SceneData& scene);

    private:
        friend struct SceneAudioAcousticsHelper;
        static BlendedReverbState EvaluateAndApplyReverbZones(SceneData& scene, const glm::vec3& listenerPos, bool hasListener);
        static void UpdateBudgetedOcclusionAndObstruction(SceneData& scene,
                                                          PhysicsScene* physicsScene,
                                                          const glm::vec3& listenerPos,
                                                          bool hasListener,
                                                          entt::entity listenerHandle,
                                                          const std::vector<entt::entity>& candidates,
                                                          const std::vector<glm::vec3>& candidatePositions,
                                                          const SceneAudioOcclusionSettings& settings,
                                                          float dt,
                                                          size_t& ioCursor,
                                                          u32& outQueryCount);
        static void UpdateVirtualizationAndDoppler(SceneData& scene,
                                                   const glm::vec3& listenerPos,
                                                   const glm::vec3& listenerVel,
                                                   bool hasListener,
                                                   PhysicsScene* physicsScene,
                                                   float dt);
    };

}
