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

#include "PluginServicesInternal.hpp"
#include <Kite/Contracts/AIPluginContracts.hpp>
#include <Kite/Contracts/WorldPluginContracts.hpp>
#include <Kite/ScenePluginContractBridge.hpp>
#include <Kite/WorldQueryRegistry.hpp>
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace Kite::PluginServicesDetail {

namespace {

SDK::PluginBusStatus ValidateBusCall(void* user,
                                     std::uint64_t owner,
                                     PluginServiceSession::State*& outState) {
    outState = nullptr;
    auto* state = static_cast<PluginServiceSession::State*>(user);
    if (!state) return SDK::PluginBusStatus::InactiveScope;
    if (state->Thread != std::this_thread::get_id() || JobSystem::GetActiveTaskDepth() != 0)
        return SDK::PluginBusStatus::WrongThread;
    if (!state->Access(owner)) return SDK::PluginBusStatus::InactiveScope;
    outState = state;
    return SDK::PluginBusStatus::Ok;
}

void SyncAIWorldQueryBridge(PluginServiceSession::State& st) {
    const std::uint64_t bridgeOwner = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(&st));
    const auto percIt = st.PluginBusInterfaces.find(SDK::Contracts::kAIPerceptionInterfaceV1);
    const auto agentIt = st.PluginBusInterfaces.find(SDK::Contracts::kAIAgentInterfaceV1);
    const bool hasPerc = (percIt != st.PluginBusInterfaces.end() &&
                          percIt->second.VTablePtr != nullptr &&
                          percIt->second.StructSize >= sizeof(SDK::Contracts::AIPerceptionInterfaceV1) &&
                          st.Access(percIt->second.Owner) && percIt->second.CodeLease);
    const bool hasAgent = (agentIt != st.PluginBusInterfaces.end() &&
                           agentIt->second.VTablePtr != nullptr &&
                           agentIt->second.StructSize >= sizeof(SDK::Contracts::AIAgentInterfaceV1) &&
                           st.Access(agentIt->second.Owner) && agentIt->second.CodeLease);
    if (!hasPerc && !hasAgent) {
        WorldQueryRegistry::UnregisterAIPluginBridge(bridgeOwner);
        return;
    }

    WorldQueryRegistry::AIPluginBridgeCallbacks cb{};
    if (hasPerc) {
        cb.ReportNoiseStimulus = [&st](uint64_t sceneId, uint64_t sourceEntityId,
                                       const glm::vec3& pos, float radius, float loudness) -> bool {
            const auto it = st.PluginBusInterfaces.find(SDK::Contracts::kAIPerceptionInterfaceV1);
            if (it == st.PluginBusInterfaces.end() || !st.Access(it->second.Owner) || !it->second.CodeLease) return false;
            const auto* iface = static_cast<const SDK::Contracts::AIPerceptionInterfaceV1*>(it->second.VTablePtr);
            if (!iface || !iface->ReportNoiseStimulus) return false;
            const float p3[3]{ pos.x, pos.y, pos.z };
            return iface->ReportNoiseStimulus(iface->User, sceneId, sourceEntityId, p3, radius * std::max(0.0f, loudness), 0u);
        };
        cb.ReportDamageStimulus = [&st](uint64_t sceneId, uint64_t victimEntityId,
                                        uint64_t attackerEntityId, float amount,
                                        const glm::vec3& hitPos) -> bool {
            const auto it = st.PluginBusInterfaces.find(SDK::Contracts::kAIPerceptionInterfaceV1);
            if (it == st.PluginBusInterfaces.end() || !st.Access(it->second.Owner) || !it->second.CodeLease) return false;
            const auto* iface = static_cast<const SDK::Contracts::AIPerceptionInterfaceV1*>(it->second.VTablePtr);
            if (!iface || !iface->ReportDamageStimulus) return false;
            const float p3[3]{ hitPos.x, hitPos.y, hitPos.z };
            return iface->ReportDamageStimulus(iface->User, sceneId, victimEntityId, attackerEntityId, p3, amount);
        };
    }
    if (hasAgent) {
        cb.SetBlackboardFloat = [&st](uint64_t sceneId, uint64_t agentEntityId, const char* key, float value) -> bool {
            const auto it = st.PluginBusInterfaces.find(SDK::Contracts::kAIAgentInterfaceV1);
            if (it == st.PluginBusInterfaces.end() || !st.Access(it->second.Owner) || !it->second.CodeLease) return false;
            const auto* iface = static_cast<const SDK::Contracts::AIAgentInterfaceV1*>(it->second.VTablePtr);
            return iface && iface->SetBlackboardFloat &&
                   iface->SetBlackboardFloat(iface->User, sceneId, agentEntityId, key, value);
        };
        cb.SetBlackboardBool = [&st](uint64_t sceneId, uint64_t agentEntityId, const char* key, bool value) -> bool {
            const auto it = st.PluginBusInterfaces.find(SDK::Contracts::kAIAgentInterfaceV1);
            if (it == st.PluginBusInterfaces.end() || !st.Access(it->second.Owner) || !it->second.CodeLease) return false;
            const auto* iface = static_cast<const SDK::Contracts::AIAgentInterfaceV1*>(it->second.VTablePtr);
            return iface && iface->SetBlackboardBool &&
                   iface->SetBlackboardBool(iface->User, sceneId, agentEntityId, key, value);
        };
        cb.GetBlackboardFloat = [&st](uint64_t sceneId, uint64_t agentEntityId, const char* key, float& outValue) -> bool {
            const auto it = st.PluginBusInterfaces.find(SDK::Contracts::kAIAgentInterfaceV1);
            if (it == st.PluginBusInterfaces.end() || !st.Access(it->second.Owner) || !it->second.CodeLease) return false;
            const auto* iface = static_cast<const SDK::Contracts::AIAgentInterfaceV1*>(it->second.VTablePtr);
            return iface && iface->GetBlackboardFloat &&
                   iface->GetBlackboardFloat(iface->User, sceneId, agentEntityId, key, &outValue);
        };
        cb.GetBlackboardBool = [&st](uint64_t sceneId, uint64_t agentEntityId, const char* key, bool& outValue) -> bool {
            const auto it = st.PluginBusInterfaces.find(SDK::Contracts::kAIAgentInterfaceV1);
            if (it == st.PluginBusInterfaces.end() || !st.Access(it->second.Owner) || !it->second.CodeLease) return false;
            const auto* iface = static_cast<const SDK::Contracts::AIAgentInterfaceV1*>(it->second.VTablePtr);
            return iface && iface->GetBlackboardBool &&
                   iface->GetBlackboardBool(iface->User, sceneId, agentEntityId, key, &outValue);
        };
    }
    WorldQueryRegistry::RegisterAIPluginBridge(bridgeOwner, std::move(cb));
}

bool IsAIBridgeInterfaceName(std::string_view name) noexcept {
    return name == SDK::Contracts::kAIPerceptionInterfaceV1 ||
           name == SDK::Contracts::kAIAgentInterfaceV1;
}

bool DispatchPluginBusEventInternal(PluginServiceSession::State& st,
                                    std::uint64_t sceneId,
                                    const char* topic,
                                    const void* payloadBytes,
                                    std::uint32_t byteSize) {
    if (!topic || topic[0] == '\0' || (!payloadBytes && byteSize > 0u)) {
        return false;
    }

    // Forward terrain sculpt/spline-carve dirty world rects to Scene so RVT tiles invalidate promptly.
    if (std::string_view(topic) == SDK::Contracts::kTerrainModifiedEventTopic &&
        payloadBytes != nullptr &&
        byteSize >= sizeof(SDK::Contracts::TerrainModifiedEventV1)) {
        SDK::Contracts::TerrainModifiedEventV1 evt{};
        std::memcpy(&evt, payloadBytes, sizeof(evt));
        if (PluginScene* pScene = FindPluginScene(st, sceneId)) {
            Scene* edScene = dynamic_cast<Scene*>(&pScene->Scene);
            Scene* rtScene = pScene->Scene.GetRuntimeScene();
            if (edScene) {
                edScene->NotifyTerrainSurfaceModified(
                    evt.BoundsMin[0], evt.BoundsMin[2], evt.BoundsMax[0], evt.BoundsMax[2]);
            }
            if (rtScene && rtScene != edScene) {
                rtScene->NotifyTerrainSurfaceModified(
                    evt.BoundsMin[0], evt.BoundsMin[2], evt.BoundsMax[0], evt.BoundsMax[2]);
            }
        }
    }

    // Snapshot matching subscribers before dispatch so handlers may safely subscribe/unsubscribe.
    std::vector<PluginBusSubscriptionEntry> dispatchList;
    for (const auto& sub : st.PluginBusSubscriptions) {
        if (sub.Topic == topic) {
            dispatchList.push_back(sub);
        }
    }
    for (const auto& sub : dispatchList) {
        if (!st.Access(sub.Owner) || !sub.CodeLease || !sub.Callback) continue;
        Checked([&] {
            sub.Callback(sub.SubscriberUser, sceneId, topic, payloadBytes, byteSize);
            return true;
        });
    }
    ScenePluginContractBridge::DispatchPluginEvent(sceneId, topic, payloadBytes, byteSize);
    return true;
}

} // namespace

void ClearPluginBusHostBridge(PluginServiceSession::State& state) noexcept {
    const std::uint64_t bridgeOwner = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(&state));
    ScenePluginContractBridge::ClearHostCallbacks(bridgeOwner);
}

void ClearOwnerPluginBus(PluginServiceSession::State& state, std::uint64_t owner) {
    bool touchedAI = false;
    std::erase_if(state.PluginBusInterfaces, [owner, &touchedAI](const auto& kv) {
        if (kv.second.Owner == owner) {
            if (IsAIBridgeInterfaceName(kv.first)) touchedAI = true;
            return true;
        }
        return false;
    });
    if (touchedAI) {
        SyncAIWorldQueryBridge(state);
    }
    std::erase_if(state.PluginBusSubscriptions, [owner](const PluginBusSubscriptionEntry& sub) {
        return sub.Owner == owner;
    });
}

void InitPluginBusService(PluginServiceSession::State& state) {
    state.RegisterOwnerTeardownHook(&ClearOwnerPluginBus);
    {
        const std::uint64_t bridgeOwner = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(&state));
        PluginContractHostCallbacks hostCb{};
        hostCb.User = &state;
        hostCb.QueryContract = [](void* user, const char* contractId, std::uint32_t minStructSize) -> const void* {
            auto* st = static_cast<PluginServiceSession::State*>(user);
            if (!st || !st->Alive || st->Thread != std::this_thread::get_id() ||
                JobSystem::GetActiveTaskDepth() != 0 || !contractId || contractId[0] == '\0') {
                return nullptr;
            }
            const auto it = st->PluginBusInterfaces.find(contractId);
            if (it == st->PluginBusInterfaces.end()) return nullptr;
            if (!st->Access(it->second.Owner) || !it->second.CodeLease) return nullptr;
            if (it->second.StructSize < minStructSize) return nullptr;
            return it->second.VTablePtr;
        };
        hostCb.PublishEvent = [](void* user, std::uint64_t sceneId, const char* topic,
                                 const void* payloadBytes, std::uint32_t byteSize) -> bool {
            auto* st = static_cast<PluginServiceSession::State*>(user);
            if (!st || !st->Alive || st->Thread != std::this_thread::get_id() ||
                JobSystem::GetActiveTaskDepth() != 0) {
                return false;
            }
            return DispatchPluginBusEventInternal(*st, sceneId, topic, payloadBytes, byteSize);
        };
        ScenePluginContractBridge::SetHostCallbacks(bridgeOwner, hostCb);
    }
    state.PluginBusApi = {};
    state.PluginBusApi.StructSize = sizeof(SDK::PluginBusService);
    state.PluginBusApi.Version = SDK::Version;
    state.PluginBusApi.SdkFingerprint = KITE_PLUGIN_SDK_FINGERPRINT;
    state.PluginBusApi.User = &state;

    state.PluginBusApi.RegisterPluginInterface = [](void* user, std::uint64_t owner,
                                                    const char* interfaceName, const void* vtablePtr,
                                                    std::uint32_t structSize) -> SDK::PluginBusStatus {
        PluginServiceSession::State* st = nullptr;
        if (const auto s = ValidateBusCall(user, owner, st); s != SDK::PluginBusStatus::Ok) return s;
        if (!interfaceName || interfaceName[0] == '\0' || !vtablePtr || structSize < sizeof(std::uint32_t) * 2u) {
            return SDK::PluginBusStatus::InvalidArgument;
        }
        auto ctx = st->EnsureOwner(owner);
        if (!ctx || !ctx->Code) return SDK::PluginBusStatus::InactiveScope;

        const std::string key(interfaceName);
        if (const auto it = st->PluginBusInterfaces.find(key); it != st->PluginBusInterfaces.end()) {
            if (it->second.Owner != owner && st->Access(it->second.Owner)) {
                return SDK::PluginBusStatus::AlreadyExists;
            }
        }
        PluginBusInterfaceEntry entry;
        entry.Owner = owner;
        entry.CodeLease = ctx->Code;
        entry.VTablePtr = vtablePtr;
        entry.StructSize = structSize;
        st->PluginBusInterfaces[key] = std::move(entry);
        if (IsAIBridgeInterfaceName(key)) {
            SyncAIWorldQueryBridge(*st);
        }
        return SDK::PluginBusStatus::Ok;
    };

    state.PluginBusApi.UnregisterPluginInterface = [](void* user, std::uint64_t owner,
                                                      const char* interfaceName) -> SDK::PluginBusStatus {
        PluginServiceSession::State* st = nullptr;
        if (const auto s = ValidateBusCall(user, owner, st); s != SDK::PluginBusStatus::Ok) return s;
        if (!interfaceName || interfaceName[0] == '\0') return SDK::PluginBusStatus::InvalidArgument;
        const auto it = st->PluginBusInterfaces.find(interfaceName);
        if (it == st->PluginBusInterfaces.end()) return SDK::PluginBusStatus::NotFound;
        if (it->second.Owner != owner) return SDK::PluginBusStatus::InactiveScope;
        const bool wasAI = IsAIBridgeInterfaceName(it->first);
        st->PluginBusInterfaces.erase(it);
        if (wasAI) {
            SyncAIWorldQueryBridge(*st);
        }
        return SDK::PluginBusStatus::Ok;
    };

    state.PluginBusApi.QueryPluginInterface = [](void* user, std::uint64_t owner,
                                                 const char* interfaceName,
                                                 std::uint32_t minStructSize) -> const void* {
        PluginServiceSession::State* st = nullptr;
        if (ValidateBusCall(user, owner, st) != SDK::PluginBusStatus::Ok) return nullptr;
        if (!interfaceName || interfaceName[0] == '\0') return nullptr;
        const auto it = st->PluginBusInterfaces.find(interfaceName);
        if (it == st->PluginBusInterfaces.end()) return nullptr;
        if (!st->Access(it->second.Owner) || !it->second.CodeLease) return nullptr;
        if (it->second.StructSize < minStructSize) return nullptr;
        return it->second.VTablePtr;
    };

    state.PluginBusApi.PublishPluginEvent = [](void* user, std::uint64_t owner,
                                                 std::uint64_t sceneId, const char* topic,
                                                 const void* payloadBytes, std::uint32_t byteSize) -> SDK::PluginBusStatus {
        PluginServiceSession::State* st = nullptr;
        if (const auto s = ValidateBusCall(user, owner, st); s != SDK::PluginBusStatus::Ok) return s;
        if (!DispatchPluginBusEventInternal(*st, sceneId, topic, payloadBytes, byteSize)) {
            return SDK::PluginBusStatus::InvalidArgument;
        }
        return SDK::PluginBusStatus::Ok;
    };

    state.PluginBusApi.SubscribePluginEvent = [](void* user, std::uint64_t owner,
                                                   const char* topic, SDK::PluginEventCallback callback,
                                                   void* subscriberUser,
                                                   std::uint64_t* outSubscriptionId) -> SDK::PluginBusStatus {
        PluginServiceSession::State* st = nullptr;
        if (const auto s = ValidateBusCall(user, owner, st); s != SDK::PluginBusStatus::Ok) return s;
        if (!topic || topic[0] == '\0' || !callback || !outSubscriptionId) {
            return SDK::PluginBusStatus::InvalidArgument;
        }
        auto ctx = st->EnsureOwner(owner);
        if (!ctx || !ctx->Code) return SDK::PluginBusStatus::InactiveScope;

        const std::uint64_t id = st->NextPluginBusSubscriptionId++;
        PluginBusSubscriptionEntry entry;
        entry.SubscriptionId = id;
        entry.Owner = owner;
        entry.CodeLease = ctx->Code;
        entry.Topic = topic;
        entry.Callback = callback;
        entry.SubscriberUser = subscriberUser;
        st->PluginBusSubscriptions.push_back(std::move(entry));
        *outSubscriptionId = id;
        return SDK::PluginBusStatus::Ok;
    };

    state.PluginBusApi.UnsubscribePluginEvent = [](void* user, std::uint64_t owner,
                                                     std::uint64_t subscriptionId) -> SDK::PluginBusStatus {
        PluginServiceSession::State* st = nullptr;
        if (const auto s = ValidateBusCall(user, owner, st); s != SDK::PluginBusStatus::Ok) return s;
        const auto it = std::find_if(st->PluginBusSubscriptions.begin(), st->PluginBusSubscriptions.end(),
            [subscriptionId](const PluginBusSubscriptionEntry& sub) {
                return sub.SubscriptionId == subscriptionId;
            });
        if (it == st->PluginBusSubscriptions.end()) return SDK::PluginBusStatus::NotFound;
        if (it->Owner != owner) return SDK::PluginBusStatus::InactiveScope;
        st->PluginBusSubscriptions.erase(it);
        return SDK::PluginBusStatus::Ok;
    };
}

} // namespace Kite::PluginServicesDetail
