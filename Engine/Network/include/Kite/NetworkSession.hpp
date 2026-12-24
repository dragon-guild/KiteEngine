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
#include <Kite/NetworkTransport.hpp>
#include <Kite/NetworkTypes.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Kite {

    enum class NetworkRole : uint8_t {
        None = 0,
        DedicatedServer = 1,
        ListenServer = 2,
        Client = 3
    };

    struct NetworkSessionConfig {
        std::string Backend = "loopback";
        uint32_t ProtocolVersion = 1u;
        uint32_t MaxPeers = 32u;
        float HeartbeatIntervalSec = 2.0f;
        float HeartbeatTimeoutSec = 10.0f;
    };

    struct PeerInfo {
        PeerId Id = kInvalidPeerId;
        ConnectionHandle Handle = kInvalidConnectionHandle;
        bool HandshakeComplete = false;
        float TimeSinceLastPacketSec = 0.0f;
        ConnectionStats Stats{};
    };

    struct SessionPacketEvent {
        PeerId FromPeer = kInvalidPeerId;
        uint8_t Channel = 0u;
        std::vector<uint8_t> Payload;
    };

    class KITE_API NetworkSession {
    public:
        NetworkSession() = default;
        ~NetworkSession();

        NetworkSession(const NetworkSession&) = delete;
        NetworkSession& operator=(const NetworkSession&) = delete;

        bool StartServer(const NetworkSessionConfig& config, const NetworkEndpoint& bindEndpoint,
                         bool dedicated = true, std::string* outError = nullptr);
        bool Connect(const NetworkSessionConfig& config, const NetworkEndpoint& serverEndpoint,
                     std::string* outError = nullptr);
        void Shutdown();

        void Tick(float dtSeconds);

        bool SendToPeer(PeerId peerId, uint8_t channel, SendFlags flags,
                        const uint8_t* data, size_t sizeBytes);
        bool SendToServer(uint8_t channel, SendFlags flags,
                          const uint8_t* data, size_t sizeBytes);
        void Broadcast(uint8_t channel, SendFlags flags,
                       const uint8_t* data, size_t sizeBytes,
                       PeerId excludePeer = kInvalidPeerId);
        void DisconnectPeer(PeerId peerId, uint32_t reasonCode = 0u);

        void SetFaultConfig(const NetworkFaultConfig& cfg);

        NetworkRole GetRole() const noexcept { return m_Role; }
        bool IsActive() const noexcept { return m_Transport != nullptr && m_Role != NetworkRole::None; }
        bool IsServer() const noexcept { return m_Role == NetworkRole::DedicatedServer || m_Role == NetworkRole::ListenServer; }
        bool IsClient() const noexcept { return m_Role == NetworkRole::Client; }
        bool IsConnected() const noexcept { return m_Connected; }
        PeerId GetLocalPeerId() const noexcept { return m_LocalPeerId; }
        uint16_t GetBoundPort() const noexcept { return m_Transport ? m_Transport->GetBoundPort() : 0u; }
        std::string_view GetBackendName() const noexcept { return m_Transport ? m_Transport->GetBackendName() : std::string_view{}; }
        uint32_t GetLastDisconnectReason() const noexcept { return m_LastDisconnectReason; }

        const std::unordered_map<PeerId, PeerInfo>& GetPeers() const noexcept { return m_Peers; }
        size_t GetConnectedPeerCount() const noexcept;
        bool GetPeerStats(PeerId peerId, ConnectionStats& outStats) const;

        std::function<void(PeerId)> OnPeerConnected;
        std::function<void(PeerId, uint32_t)> OnPeerDisconnected;
        std::function<void(const SessionPacketEvent&)> OnPacketReceived;

    private:
        enum class ControlMessage : uint8_t {
            Hello = 1,
            Welcome = 2,
            Reject = 3,
            Heartbeat = 4
        };

        void HandleControlPacket(ConnectionHandle conn, const uint8_t* data, size_t size);
        void SendControlHello(ConnectionHandle conn);
        void SendControlWelcome(ConnectionHandle conn, PeerId assignedPeer);
        void SendControlReject(ConnectionHandle conn, uint32_t reason);
        void SendControlHeartbeat(ConnectionHandle conn);
        PeerId FindPeerByHandle(ConnectionHandle conn) const noexcept;

        NetworkSessionConfig m_Config{};
        NetworkRole m_Role = NetworkRole::None;
        std::unique_ptr<INetworkTransport> m_Transport;
        ConnectionHandle m_ServerConn = kInvalidConnectionHandle;
        PeerId m_LocalPeerId = kInvalidPeerId;
        PeerId m_NextPeerId = kServerPeerId + 1u;
        bool m_Connected = false;
        uint32_t m_LastDisconnectReason = 0u;
        float m_HeartbeatTimer = 0.0f;
        std::unordered_map<PeerId, PeerInfo> m_Peers;
        std::unordered_map<ConnectionHandle, PeerId> m_HandleToPeer;
    };

} // namespace Kite
