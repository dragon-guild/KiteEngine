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
#include <Kite/NetworkSession.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Kite {

    class Scene;

    enum class RpcTarget : uint8_t {
        Server = 0,
        Client = 1,
        Multicast = 2
    };

    enum class RpcReliability : uint8_t {
        Reliable = 0,
        Unreliable = 1
    };

    struct RpcInvocation {
        PeerId SenderPeer = kInvalidPeerId;
        uint64_t NetId = 0u;
        RpcTarget Target = RpcTarget::Server;
        std::string Name;
        std::vector<uint8_t> Payload;
    };

    using RpcHandlerFn = std::function<void(const RpcInvocation&)>;

    class KITE_API NetworkRpcDispatcher {
    public:
        void AttachSession(NetworkSession* session);
        NetworkSession* GetSession() const noexcept { return m_Session; }

        void RegisterHandler(std::string_view rpcName, RpcHandlerFn handler);
        void UnregisterHandler(std::string_view rpcName);
        void ClearHandlers();

        bool SendServerRpc(uint64_t netId, std::string_view rpcName,
                           const std::vector<uint8_t>& payload,
                           RpcReliability reliability = RpcReliability::Reliable);
        bool SendClientRpc(PeerId targetPeer, uint64_t netId, std::string_view rpcName,
                           const std::vector<uint8_t>& payload,
                           RpcReliability reliability = RpcReliability::Reliable);
        bool SendMulticastRpc(uint64_t netId, std::string_view rpcName,
                              const std::vector<uint8_t>& payload,
                              RpcReliability reliability = RpcReliability::Reliable);

        // Returns true if the packet was valid and dispatched (false on malformed or unauthorized).
        bool HandlePacket(PeerId fromPeer, const uint8_t* data, size_t sizeBytes,
                          const std::function<PeerId(uint64_t netId)>& ownerLookup = {});

        uint64_t GetDispatchedCount() const noexcept { return m_DispatchedCount; }
        uint64_t GetRejectedCount() const noexcept { return m_RejectedCount; }

    private:
        std::vector<uint8_t> EncodeRpc(RpcTarget target, uint64_t netId,
                                       std::string_view rpcName,
                                       const std::vector<uint8_t>& payload) const;

        NetworkSession* m_Session = nullptr;
        std::unordered_map<std::string, RpcHandlerFn> m_Handlers;
        uint64_t m_DispatchedCount = 0u;
        uint64_t m_RejectedCount = 0u;
    };

    // Compact M62 Weather sync state (<= 32 bytes serialized on the wire).
    struct WeatherSyncPacket {
        float TimeOfDayHours = 12.0f;
        uint32_t ActivePreset = 0u;
        uint32_t TargetPreset = 0u;
        float BlendAlpha = 1.0f;
        uint32_t ForecastSeed = 1337u;
        uint32_t LightningSeq = 0u;
        float LightningDistanceM = 0.0f;
    };

    KITE_API std::vector<uint8_t> PackWeatherSyncPacket(const WeatherSyncPacket& pkt);
    KITE_API bool UnpackWeatherSyncPacket(const uint8_t* data, size_t sizeBytes, WeatherSyncPacket& outPkt);
    KITE_API void ApplyWeatherSyncToScene(Scene& scene, const WeatherSyncPacket& pkt, uint64_t ownerId = 0x6363u);

    // M61 Audio multicast helper & headless server device guard.
    KITE_API bool BroadcastSoundCueRpc(NetworkRpcDispatcher& rpc,
                                       std::string_view soundCuePath,
                                       const glm::vec3& worldPos,
                                       float gain = 1.0f,
                                       RpcReliability reliability = RpcReliability::Unreliable);
    KITE_API bool UnpackSoundCueRpcPayload(const std::vector<uint8_t>& payload,
                                           std::string& outCuePath,
                                           glm::vec3& outWorldPos,
                                           float& outGain);
    inline constexpr bool ShouldInitializeAudioDevice(bool isHeadlessDedicatedServer) noexcept {
        return !isHeadlessDedicatedServer;
    }

    // M60 AI server-authoritative tick guard.
    KITE_API bool ShouldTickAISimulation(const NetworkSession* session) noexcept;

} // namespace Kite
