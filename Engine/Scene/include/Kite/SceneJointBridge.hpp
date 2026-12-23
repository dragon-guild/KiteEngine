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
#include <Kite/Types.hpp>
#include <entt/entt.hpp>

namespace Kite {

    class PhysicsScene;
    class SceneData;

    /// Bridges ECS joint components (Fixed, Hinge, Slider, Distance, ConeTwist, SixDOF)
    /// to PhysicsScene Jolt TwoBodyConstraints, breakage telemetry, and endpoint safety.
    class SceneJointBridge {
    public:
        KITE_API static void InitializeSceneJoints(SceneData& scene, PhysicsScene* physicsScene, bool resetRuntimeState = true);
        KITE_API static void SyncEntityJoints(SceneData& scene, entt::entity entityID, PhysicsScene* physicsScene);
        KITE_API static void SyncJointsBeforeStep(SceneData& scene, PhysicsScene* physicsScene);
        KITE_API static void EvaluateBreakageAndSync(SceneData& scene, PhysicsScene* physicsScene, float fixedDt);
        KITE_API static void TeardownEntityJoints(SceneData& scene, entt::entity entityID, PhysicsScene* physicsScene);
        KITE_API static void TeardownJointComponent(SceneData& scene, entt::entity entityID, PhysicsScene* physicsScene, entt::id_type componentType);
        KITE_API static void TeardownAllJoints(SceneData& scene, PhysicsScene* physicsScene, bool resetBrokenState = false);
    };

}
