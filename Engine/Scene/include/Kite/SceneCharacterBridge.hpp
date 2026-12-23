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
#include <Kite/Types.hpp>
#include <Kite/Timestep.hpp>
#include <entt/entt.hpp>

namespace Kite {

    class SceneData;
    class PhysicsScene;

    class SceneCharacterBridge {
    public:
        // Initialize character controllers, character VFX, and particle emitters
        static void OnRuntimeStart(SceneData& scene, PhysicsScene* physicsScene);

        // Pre-physics fixed update for kinematic character controllers
        static void OnFixedUpdate(SceneData& scene, Timestep fixedDt, PhysicsScene* physicsScene = nullptr);

        // Post-step telemetry sync (velocities, grounding, animator states, character VFX)
        static void OnPostStepSync(SceneData& scene, PhysicsScene* physicsScene = nullptr);

        // Animation and particle VFX updates
        static void UpdateAnimationAndVFX(SceneData& scene, Timestep fixedDt, PhysicsScene* physicsScene = nullptr);

        // Combined update (calls OnFixedUpdate, OnPostStepSync, and UpdateAnimationAndVFX)
        static void OnUpdate(SceneData& scene, Timestep ts, PhysicsScene* physicsScene = nullptr);

        // Stop controllers, VFX, and reset particle emitters
        static void OnRuntimeStop(SceneData& scene);

        // Clean up entity character controller and VFX on destruction
        static void TeardownEntityCharacter(SceneData& scene, entt::entity entityID);

        // Synchronize entity active state and collision layer with character simulation
        static void SyncEntityState(SceneData& scene, entt::entity entityID);
        static void SyncEntityLayer(SceneData& scene, entt::entity entityID, u8 newLayer);
        static void OnEntityDormancyChanged(SceneData& scene, entt::entity entityID, bool dormant);

        // Post-pose topological BoneSocket resolution
        static void ResolveBoneSockets(SceneData& scene);

        // Root motion / IK / event buffer continuity & purge hooks
        static void NotifyCharacterTeleported(SceneData& scene, entt::entity entityID);
        static void NotifyControllerRebound(SceneData& scene, entt::entity entityID);
        static void NotifyAnimatorRemoved(SceneData& scene, entt::entity entityID);
        static void OnRuntimePause(SceneData& scene, bool paused);
    };

}
