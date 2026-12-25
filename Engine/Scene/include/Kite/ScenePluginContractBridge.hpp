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

#include <cstddef>
#include <cstdint>

namespace Kite {

    using ScriptPluginEventCallback = void (*)(void* userData,
                                               const char* topic,
                                               const void* payload,
                                               uint32_t payloadBytes);

    struct PluginContractHostCallbacks {
        void* User = nullptr;
        const void* (*QueryContract)(void* user, const char* contractId, uint32_t minStructSize) = nullptr;
        bool (*PublishEvent)(void* user, uint64_t sceneId, const char* topic,
                             const void* payload, uint32_t payloadBytes) = nullptr;
    };

    // Pure C++ host bridge allowing Engine/Scene & KiteScripts.dll to query PluginBus contracts
    // and exchange POD events without pulling PluginSDK or PluginServices dependencies into Level 3.
    class ScenePluginContractBridge {
    public:
        KITE_API static void SetHostCallbacks(uint64_t hostOwner, const PluginContractHostCallbacks& callbacks);
        KITE_API static void ClearHostCallbacks(uint64_t hostOwner) noexcept;

        KITE_API static const void* QueryContract(const char* contractId, uint32_t minStructSize) noexcept;
        KITE_API static bool PublishEvent(uint64_t sceneId, const char* topic,
                                          const void* payload, uint32_t payloadBytes) noexcept;

        KITE_API static bool SubscribeEvent(uint64_t sceneId, uint64_t entityUUID, uint64_t slotID,
                                            const char* topic, ScriptPluginEventCallback callback,
                                            void* userData);
        KITE_API static void DispatchPluginEvent(uint64_t sceneId, const char* topic,
                                                 const void* payload, uint32_t payloadBytes) noexcept;
        KITE_API static void UnsubscribeBySlot(uint64_t sceneId, uint64_t entityUUID, uint64_t slotID) noexcept;
        KITE_API static void ClearSceneSubscriptions(uint64_t sceneId) noexcept;
        KITE_API static size_t GetSubscriptionCount(uint64_t sceneId = 0u) noexcept;
    };

} // namespace Kite
