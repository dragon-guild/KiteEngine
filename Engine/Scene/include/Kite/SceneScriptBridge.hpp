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

    class SceneScriptBridge {
    public:
        // Instantiate and initialize native scripts for runtime execution
        static void OnRuntimeStart(SceneData& scene);

        // Execute frame updates for native scripts
        static void OnUpdate(SceneData& scene, Timestep ts);

        // Execute fixed simulation tick updates for native scripts (OnFixedUpdate)
        static void OnFixedUpdate(SceneData& scene, Timestep ts);

        // Execute late presentation updates for native scripts (OnLateUpdate)
        static void OnLateUpdate(SceneData& scene, Timestep ts);

        static u64 GetSlotOrderRebuildCount(const SceneData& scene);
        static u64 GetFullSlotScanCount(const SceneData& scene);
        static void OnEntityDormancyChanged(SceneData& scene, entt::entity entityID, bool dormant);
        static void MarkEntityDirty(SceneData& scene, entt::entity entityID);
        static void SetDirectSlotAuditMode(SceneData& scene, bool enabled);

        // Teardown and destroy all active native script instances
        static void OnRuntimeStop(SceneData& scene);

        // Hot-reload preservation and sync
        static void OnPreScriptReload(SceneData& scene);
        static void OnPostScriptReload(SceneData& scene, bool isRuntimeActive);

        // Clean up single entity script on destruction
        static void TeardownEntityScript(SceneData& scene, entt::entity entityID);

        // Synchronize entity active state with script lifecycle (OnEnable/OnDisable/lazy OnCreate)
        static void SyncEntityState(SceneData& scene, entt::entity entityID);
    };

}
