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

#include <Kite/PhysicsHandles.hpp>
#include <entt/entt.hpp>
#include <cstdint>
#include <string>

namespace Kite {

    class PhysicsScene;
    class SceneData;

    /// Lifecycle and simulation bridge between ECS RagdollComponent / AnimatorComponent and PhysicsRagdoll (Jolt-free header).
    class SceneRagdollBridge {
    public:
        static void InitializeSceneRagdolls(SceneData& scene, PhysicsScene* physicsScene, bool resetRuntimeState = true);
        static void SyncEntityRagdoll(SceneData& scene, entt::entity entityID, PhysicsScene* physicsScene);
        static void SyncEntityState(SceneData& scene, entt::entity entityID, PhysicsScene* physicsScene);

        /// Drive kinematic hitboxes or ActiveRagdoll motor targets from pre-physics animated skeleton poses.
        static void DrivePrePhysicsPoses(SceneData& scene, PhysicsScene* physicsScene, float dt);

        /// Read simulated ragdoll bone poses back after PhysicsScene::Step and apply them to Animator/Transform.
        static void WriteBackRagdollPoses(SceneData& scene, PhysicsScene* physicsScene);

        /// Re-apply FullRagdoll bone overrides after Animator evaluation before CurrTickPose / BoneSocket commit.
        static void ApplyPostAnimationOverrides(SceneData& scene);

        static bool IsEntityDrivenByFullRagdoll(const SceneData& scene, entt::entity entityID);

        static void TeardownEntityRagdoll(SceneData& scene, entt::entity entityID);
        static void TeardownAllRagdolls(SceneData& scene, bool resetModeState = false);

        /// Resolve which ragdoll entity and skeleton bone index own the hit PhysicsBodyHandle.
        static entt::entity FindEntityAndBoneByBody(const SceneData& scene,
                                                    PhysicsBodyHandle bodyHandle,
                                                    int32_t* outSkeletonBoneIndex = nullptr,
                                                    std::string* outBoneName = nullptr);
    };

}
