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

#include <Kite/NetworkSession.hpp>
#include <Kite/BitStream.hpp>

#include <vector>

namespace Kite {
    namespace {
        constexpr uint32_t kHandshakeMagic = 0x4B4E4554u; // "KNET"
        constexpr uint32_t kReasonProtocolMismatch = 1001u;
        constexpr uint32_t kReasonHeartbeatTimeout = 1002u;
    } // namespace

    NetworkSession::~NetworkSession() {
        Shutdown();
    }

    bool NetworkSession::StartServer(const NetworkSessionConfig& config,
                                     const NetworkEndpoint& bindEndpoint,
                                     bool dedicated,
                                     std::string* outError) {
        Shutdown();
        auto transport = NetworkTransportRegistry::Create(config.Backend);
        if (!transport) {
            if (outError) *outError = "Network backend unavailable: " + config.Backend;
            return false;
        }
        if (!transport->Listen(bindEndpoint, config.MaxPeers)) {
            if (outError) *outError = "Failed to listen on " + bindEndpoint.ToString() + " via " + config.Backend;
            return false;
        }
        m_Config = config;
        m_Transport = std::move(transport);
        m_Role = dedicated ? NetworkRole::DedicatedServer : NetworkRole::ListenServer;
        m_LocalPeerId = kServerPeerId;
        m_NextPeerId = kServerPeerId + 1u;
        m_Connected = true;
        m_LastDisconnectReason = 0u;
        m_HeartbeatTimer = 0.0f;
        return true;
    }

    bool NetworkSession::Connect(const NetworkSessionConfig& config,
                                 const NetworkEndpoint& serverEndpoint,
                                 std::string* outError) {
        Shutdown();
        auto transport = NetworkTransportRegistry::Create(config.Backend);
        if (!transport) {
            if (outError) *outError = "Network backend unavailable: " + config.Backend;
            return false;
        }
        const ConnectionHandle conn = transport->Connect(serverEndpoint);
        if (conn == kInvalidConnectionHandle) {
            if (outError) *outError = "Failed to initiate connection to " + serverEndpoint.ToString();
            return false;
        }
        m_Config = config;
        m_Transport = std::move(transport);
        m_Role = NetworkRole::Client;
        m_ServerConn = conn;
        m_LocalPeerId = kInvalidPeerId;
        m_Connected = false;
        m_LastDisconnectReason = 0u;
        m_HeartbeatTimer = 0.0f;
        return true;
    }

    void NetworkSession::Shutdown() {
        if (m_Transport) {
            m_Transport->Shutdown();
            m_Transport.reset();
        }
        m_Role = NetworkRole::None;
        m_ServerConn = kInvalidConnectionHandle;
        m_LocalPeerId = kInvalidPeerId;
        m_Connected = false;
        m_HeartbeatTimer = 0.0f;
        m_Peers.clear();
        m_HandleToPeer.clear();
    }

    void NetworkSession::SetFaultConfig(const NetworkFaultConfig& cfg) {
        if (m_Transport) m_Transport->SetFaultConfig(cfg);
    }

    void NetworkSession::SendControlHello(ConnectionHandle conn) {
        BitWriter w(16u);
        w.WriteUInt8(static_cast<uint8_t>(ControlMessage::Hello));
        w.WriteUInt32(kHandshakeMagic);
        w.WriteUInt32(m_Config.ProtocolVersion);
        m_Transport->SendPacket(conn, static_cast<uint8_t>(NetChannel::Control),
                                SendFlags::ReliableOrdered, w.GetBuffer().data(), w.GetByteCount());
    }

    void NetworkSession::SendControlWelcome(ConnectionHandle conn, PeerId assignedPeer) {
        BitWriter w(16u);
        w.WriteUInt8(static_cast<uint8_t>(ControlMessage::Welcome));
        w.WriteUInt32(kHandshakeMagic);
        w.WriteUInt32(m_Config.ProtocolVersion);
        w.WriteUInt32(assignedPeer);
        m_Transport->SendPacket(conn, static_cast<uint8_t>(NetChannel::Control),
                                SendFlags::ReliableOrdered, w.GetBuffer().data(), w.GetByteCount());
    }

    void NetworkSession::SendControlReject(ConnectionHandle conn, uint32_t reason) {
        BitWriter w(16u);
        w.WriteUInt8(static_cast<uint8_t>(ControlMessage::Reject));
        w.WriteUInt32(reason);
        m_Transport->SendPacket(conn, static_cast<uint8_t>(NetChannel::Control),
                                SendFlags::ReliableOrdered, w.GetBuffer().data(), w.GetByteCount());
    }

    void NetworkSession::SendControlHeartbeat(ConnectionHandle conn) {
        BitWriter w(8u);
        w.WriteUInt8(static_cast<uint8_t>(ControlMessage::Heartbeat));
        m_Transport->SendPacket(conn, static_cast<uint8_t>(NetChannel::Control),
                                SendFlags::Unreliable, w.GetBuffer().data(), w.GetByteCount());
    }

    PeerId NetworkSession::FindPeerByHandle(ConnectionHandle conn) const noexcept {
        const auto it = m_HandleToPeer.find(conn);
        return (it != m_HandleToPeer.end()) ? it->second : kInvalidPeerId;
    }

    void NetworkSession::HandleControlPacket(ConnectionHandle conn, const uint8_t* data, size_t size) {
        BitReader r(data, size);
        const auto msg = static_cast<ControlMessage>(r.ReadUInt8());
        if (r.HasError()) return;

        if (IsServer()) {
            if (msg == ControlMessage::Hello) {
                const uint32_t magic = r.ReadUInt32();
                const uint32_t ver = r.ReadUInt32();
                if (r.HasError() || magic != kHandshakeMagic || ver != m_Config.ProtocolVersion) {
                    SendControlReject(conn, kReasonProtocolMismatch);
                    m_Transport->Disconnect(conn, kReasonProtocolMismatch);
                    return;
                }
                const PeerId existing = FindPeerByHandle(conn);
                if (existing != kInvalidPeerId) {
                    SendControlWelcome(conn, existing);
                    return;
                }
                const PeerId id = m_NextPeerId++;
                PeerInfo info{};
                info.Id = id;
                info.Handle = conn;
                info.HandshakeComplete = true;
                m_Peers[id] = info;
                m_HandleToPeer[conn] = id;
                SendControlWelcome(conn, id);
                if (OnPeerConnected) OnPeerConnected(id);
            } else if (msg == ControlMessage::Heartbeat) {
                const PeerId pid = FindPeerByHandle(conn);
                if (auto it = m_Peers.find(pid); it != m_Peers.end()) {
                    it->second.TimeSinceLastPacketSec = 0.0f;
                }
            }
        } else if (IsClient()) {
            if (msg == ControlMessage::Welcome) {
                const uint32_t magic = r.ReadUInt32();
                const uint32_t ver = r.ReadUInt32();
                const PeerId assigned = r.ReadUInt32();
                if (r.HasError() || magic != kHandshakeMagic || ver != m_Config.ProtocolVersion) {
                    m_LastDisconnectReason = kReasonProtocolMismatch;
                    m_Transport->Disconnect(conn, kReasonProtocolMismatch);
                    return;
                }
                m_LocalPeerId = assigned;
                m_Connected = true;
                if (OnPeerConnected) OnPeerConnected(m_LocalPeerId);
            } else if (msg == ControlMessage::Reject) {
                m_LastDisconnectReason = r.ReadUInt32();
                m_Connected = false;
                m_Transport->Disconnect(conn, m_LastDisconnectReason);
            }
        }
    }

    void NetworkSession::Tick(float dtSeconds) {
        if (!m_Transport) return;

        std::vector<NetworkEvent> events;
        m_Transport->PollEvents(dtSeconds, events);

        for (auto& ev : events) {
            if (ev.Kind == NetworkEventKind::Connected) {
                if (IsClient() && ev.Connection == m_ServerConn) {
                    SendControlHello(ev.Connection);
                }
            } else if (ev.Kind == NetworkEventKind::Disconnected) {
                if (IsServer()) {
                    const PeerId pid = FindPeerByHandle(ev.Connection);
                    if (pid != kInvalidPeerId) {
                        m_Peers.erase(pid);
                        m_HandleToPeer.erase(ev.Connection);
                        if (OnPeerDisconnected) OnPeerDisconnected(pid, ev.ReasonCode);
                    }
                } else if (IsClient() && ev.Connection == m_ServerConn) {
                    const bool wasConnected = m_Connected;
                    m_Connected = false;
                    m_LastDisconnectReason = (ev.ReasonCode != 0u) ? ev.ReasonCode : m_LastDisconnectReason;
                    if (wasConnected && OnPeerDisconnected) {
                        OnPeerDisconnected(m_LocalPeerId, m_LastDisconnectReason);
                    }
                }
            } else if (ev.Kind == NetworkEventKind::PacketReceived) {
                if (ev.Channel == static_cast<uint8_t>(NetChannel::Control)) {
                    HandleControlPacket(ev.Connection, ev.Payload.data(), ev.Payload.size());
                    continue;
                }
                if (IsServer()) {
                    const PeerId pid = FindPeerByHandle(ev.Connection);
                    if (pid == kInvalidPeerId) continue; // Ignore unauthenticated traffic before handshake.
                    if (auto it = m_Peers.find(pid); it != m_Peers.end()) {
                        it->second.TimeSinceLastPacketSec = 0.0f;
                    }
                    if (OnPacketReceived) {
                        OnPacketReceived(SessionPacketEvent{ pid, ev.Channel, std::move(ev.Payload) });
                    }
                } else if (IsClient() && m_Connected) {
                    if (OnPacketReceived) {
                        OnPacketReceived(SessionPacketEvent{ kServerPeerId, ev.Channel, std::move(ev.Payload) });
                    }
                }
            }
        }

        if (dtSeconds > 0.0f) {
            if (IsServer()) {
                std::vector<PeerId> timedOut;
                for (auto& [pid, info] : m_Peers) {
                    info.TimeSinceLastPacketSec += dtSeconds;
                    m_Transport->GetConnectionStats(info.Handle, info.Stats);
                    if (m_Config.HeartbeatTimeoutSec > 0.0f &&
                        info.TimeSinceLastPacketSec > m_Config.HeartbeatTimeoutSec) {
                        timedOut.push_back(pid);
                    }
                }
                for (PeerId pid : timedOut) {
                    DisconnectPeer(pid, kReasonHeartbeatTimeout);
                }
            } else if (IsClient() && m_Connected) {
                m_HeartbeatTimer += dtSeconds;
                if (m_Config.HeartbeatIntervalSec > 0.0f && m_HeartbeatTimer >= m_Config.HeartbeatIntervalSec) {
                    m_HeartbeatTimer = 0.0f;
                    SendControlHeartbeat(m_ServerConn);
                }
            }
        }
    }

    bool NetworkSession::SendToPeer(PeerId peerId, uint8_t channel, SendFlags flags,
                                    const uint8_t* data, size_t sizeBytes) {
        if (!m_Transport || !IsServer()) return false;
        const auto it = m_Peers.find(peerId);
        if (it == m_Peers.end() || !it->second.HandshakeComplete) return false;
        return m_Transport->SendPacket(it->second.Handle, channel, flags, data, sizeBytes);
    }

    bool NetworkSession::SendToServer(uint8_t channel, SendFlags flags,
                                      const uint8_t* data, size_t sizeBytes) {
        if (!m_Transport || !IsClient() || !m_Connected) return false;
        return m_Transport->SendPacket(m_ServerConn, channel, flags, data, sizeBytes);
    }

    void NetworkSession::Broadcast(uint8_t channel, SendFlags flags,
                                   const uint8_t* data, size_t sizeBytes,
                                   PeerId excludePeer) {
        if (!m_Transport || !IsServer()) return;
        for (const auto& [pid, info] : m_Peers) {
            if (pid == excludePeer || !info.HandshakeComplete) continue;
            (void)m_Transport->SendPacket(info.Handle, channel, flags, data, sizeBytes);
        }
    }

    void NetworkSession::DisconnectPeer(PeerId peerId, uint32_t reasonCode) {
        if (!m_Transport || !IsServer()) return;
        const auto it = m_Peers.find(peerId);
        if (it == m_Peers.end()) return;
        const ConnectionHandle handle = it->second.Handle;
        m_Peers.erase(it);
        m_HandleToPeer.erase(handle);
        m_Transport->Disconnect(handle, reasonCode);
        if (OnPeerDisconnected) OnPeerDisconnected(peerId, reasonCode);
    }

    size_t NetworkSession::GetConnectedPeerCount() const noexcept {
        return IsServer() ? m_Peers.size() : (m_Connected ? 1u : 0u);
    }

    bool NetworkSession::GetPeerStats(PeerId peerId, ConnectionStats& outStats) const {
        if (!m_Transport) return false;
        if (IsServer()) {
            const auto it = m_Peers.find(peerId);
            if (it == m_Peers.end()) return false;
            return m_Transport->GetConnectionStats(it->second.Handle, outStats);
        }
        if (IsClient() && m_ServerConn != kInvalidConnectionHandle) {
            return m_Transport->GetConnectionStats(m_ServerConn, outStats);
        }
        return false;
    }

} // namespace Kite
