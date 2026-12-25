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

#include <Kite/ScenePluginContractBridge.hpp>

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

namespace Kite {
namespace {

    struct ScriptSubscription {
        uint64_t SubId = 0u;
        uint64_t SceneId = 0u;
        uint64_t EntityUUID = 0u;
        uint64_t SlotID = 0u;
        std::string Topic;
        ScriptPluginEventCallback Callback = nullptr;
        void* UserData = nullptr;
    };

    struct BridgeState {
        std::mutex Mutex;
        uint64_t HostOwner = 0u;
        PluginContractHostCallbacks HostCallbacks{};
        uint64_t NextSubId = 1u;
        std::vector<ScriptSubscription> Subscriptions;
    };

    BridgeState& GetState() {
        static BridgeState s_State;
        return s_State;
    }

    bool IsSubscriptionLiveLocked(const BridgeState& state, uint64_t subId) noexcept {
        return std::any_of(state.Subscriptions.begin(), state.Subscriptions.end(),
                           [subId](const ScriptSubscription& s) { return s.SubId == subId; });
    }

} // namespace

void ScenePluginContractBridge::SetHostCallbacks(uint64_t hostOwner, const PluginContractHostCallbacks& callbacks) {
    if (hostOwner == 0u) return;
    BridgeState& state = GetState();
    std::lock_guard<std::mutex> lock(state.Mutex);
    state.HostOwner = hostOwner;
    state.HostCallbacks = callbacks;
}

void ScenePluginContractBridge::ClearHostCallbacks(uint64_t hostOwner) noexcept {
    BridgeState& state = GetState();
    std::lock_guard<std::mutex> lock(state.Mutex);
    if (state.HostOwner == hostOwner) {
        state.HostOwner = 0u;
        state.HostCallbacks = {};
    }
}

const void* ScenePluginContractBridge::QueryContract(const char* contractId, uint32_t minStructSize) noexcept {
    if (!contractId || contractId[0] == '\0') return nullptr;
    PluginContractHostCallbacks cb{};
    {
        BridgeState& state = GetState();
        std::lock_guard<std::mutex> lock(state.Mutex);
        cb = state.HostCallbacks;
    }
    if (!cb.QueryContract) return nullptr;
    try {
        return cb.QueryContract(cb.User, contractId, minStructSize);
    } catch (...) {
        return nullptr;
    }
}

bool ScenePluginContractBridge::PublishEvent(uint64_t sceneId, const char* topic,
                                             const void* payload, uint32_t payloadBytes) noexcept {
    if (!topic || topic[0] == '\0' || (!payload && payloadBytes > 0u)) return false;
    PluginContractHostCallbacks cb{};
    {
        BridgeState& state = GetState();
        std::lock_guard<std::mutex> lock(state.Mutex);
        cb = state.HostCallbacks;
    }
    if (cb.PublishEvent) {
        try {
            return cb.PublishEvent(cb.User, sceneId, topic, payload, payloadBytes);
        } catch (...) {
            return false;
        }
    }
    DispatchPluginEvent(sceneId, topic, payload, payloadBytes);
    return true;
}

bool ScenePluginContractBridge::SubscribeEvent(uint64_t sceneId, uint64_t entityUUID, uint64_t slotID,
                                               const char* topic, ScriptPluginEventCallback callback,
                                               void* userData) {
    if (!topic || topic[0] == '\0' || !callback) return false;
    BridgeState& state = GetState();
    std::lock_guard<std::mutex> lock(state.Mutex);
    ScriptSubscription sub;
    sub.SubId = state.NextSubId++;
    sub.SceneId = sceneId;
    sub.EntityUUID = entityUUID;
    sub.SlotID = slotID;
    sub.Topic = topic;
    sub.Callback = callback;
    sub.UserData = userData;
    state.Subscriptions.push_back(std::move(sub));
    return true;
}

void ScenePluginContractBridge::DispatchPluginEvent(uint64_t sceneId, const char* topic,
                                                    const void* payload, uint32_t payloadBytes) noexcept {
    if (!topic || topic[0] == '\0' || (!payload && payloadBytes > 0u)) return;
    BridgeState& state = GetState();
    std::vector<ScriptSubscription> snapshot;
    try {
        std::lock_guard<std::mutex> lock(state.Mutex);
        for (const auto& sub : state.Subscriptions) {
            if (sub.Topic == topic &&
                (sceneId == 0u || sub.SceneId == 0u || sub.SceneId == sceneId)) {
                snapshot.push_back(sub);
            }
        }
    } catch (...) {
        return;
    }
    for (const auto& sub : snapshot) {
        bool stillLive = false;
        {
            std::lock_guard<std::mutex> lock(state.Mutex);
            stillLive = IsSubscriptionLiveLocked(state, sub.SubId);
        }
        if (!stillLive || !sub.Callback) continue;
        try {
            sub.Callback(sub.UserData, topic, payload, payloadBytes);
        } catch (...) {
        }
    }
}

void ScenePluginContractBridge::UnsubscribeBySlot(uint64_t sceneId, uint64_t entityUUID, uint64_t slotID) noexcept {
    if (sceneId == 0u && entityUUID == 0u && slotID == 0u) return;
    BridgeState& state = GetState();
    std::lock_guard<std::mutex> lock(state.Mutex);
    std::erase_if(state.Subscriptions, [=](const ScriptSubscription& sub) {
        if (sceneId != 0u && sub.SceneId != sceneId) return false;
        if (slotID != 0u) return sub.SlotID == slotID;
        return entityUUID != 0u && sub.EntityUUID == entityUUID;
    });
}

void ScenePluginContractBridge::ClearSceneSubscriptions(uint64_t sceneId) noexcept {
    if (sceneId == 0u) return;
    BridgeState& state = GetState();
    std::lock_guard<std::mutex> lock(state.Mutex);
    std::erase_if(state.Subscriptions, [sceneId](const ScriptSubscription& sub) {
        return sub.SceneId == sceneId;
    });
}

size_t ScenePluginContractBridge::GetSubscriptionCount(uint64_t sceneId) noexcept {
    BridgeState& state = GetState();
    std::lock_guard<std::mutex> lock(state.Mutex);
    if (sceneId == 0u) return state.Subscriptions.size();
    return static_cast<size_t>(std::count_if(
        state.Subscriptions.begin(), state.Subscriptions.end(),
        [sceneId](const ScriptSubscription& sub) { return sub.SceneId == sceneId; }));
}

} // namespace Kite
