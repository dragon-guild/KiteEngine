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

#include <Kite/NetworkTransport.hpp>

#include <algorithm>
#include <atomic>
#include <deque>
#include <map>
#include <mutex>
#include <unordered_map>

namespace Kite {
    namespace {

        uint64_t NextRng(uint64_t& state) noexcept {
            state ^= state << 13u;
            state ^= state >> 7u;
            state ^= state << 17u;
            return state;
        }

        float Rand01(uint64_t& state) noexcept {
            return static_cast<float>(NextRng(state) & 0xFFFFFFu) / static_cast<float>(0x1000000u);
        }

        class LoopbackTransport;

        struct LoopbackHub {
            std::mutex Mutex;
            std::unordered_map<uint16_t, LoopbackTransport*> Servers;
            std::atomic<ConnectionHandle> NextHandle{ 1u };
        };

        LoopbackHub& GetHub() {
            static LoopbackHub s_Hub;
            return s_Hub;
        }

        struct PendingPacket {
            double DeliverAtSec = 0.0;
            uint64_t Seq = 0u;
            ConnectionHandle From = kInvalidConnectionHandle;
            uint8_t Channel = 0u;
            SendFlags Flags = SendFlags::Unreliable;
            bool IsReliableAck = false;
            std::vector<uint8_t> Data;
        };

        struct PeerLink {
            LoopbackTransport* Remote = nullptr;
            ConnectionHandle RemoteHandle = kInvalidConnectionHandle;
            ConnectionStats Stats{};
            uint64_t NextReliableSeq[kNetworkChannelCount]{};
            uint64_t ExpectedRecvOrderedSeq[kNetworkChannelCount]{};
            std::map<uint64_t, std::vector<uint8_t>> OrderedHoldback[kNetworkChannelCount];
            uint64_t BytesSentWindow = 0u;
            uint64_t BytesRecvWindow = 0u;
            uint64_t PacketsDropped = 0u;
            uint64_t PacketsAttempted = 0u;
        };

        class LoopbackTransport final : public INetworkTransport {
        public:
            LoopbackTransport() = default;
            ~LoopbackTransport() override { Shutdown(); }

            std::string_view GetBackendName() const noexcept override { return "loopback"; }
            TransportCapabilities GetCapabilities() const noexcept override {
                return TransportCapabilities::SupportsChannels | TransportCapabilities::SupportsPacketStats;
            }
            uint16_t GetBoundPort() const noexcept override { return m_ListenPort; }

            void SetFaultConfig(const NetworkFaultConfig& cfg) override {
                std::lock_guard<std::mutex> lock(m_Mutex);
                m_Fault = cfg;
                m_RngState = (cfg.Seed == 0u) ? 0x9E3779B97F4A7C15ull : cfg.Seed;
            }

            bool Listen(const NetworkEndpoint& endpoint, uint32_t maxPeers) override {
                Shutdown();
                auto& hub = GetHub();
                std::lock_guard<std::mutex> lock(hub.Mutex);
                uint16_t port = endpoint.Port;
                if (port == 0u) {
                    for (uint16_t p = 49000u; p < 65000u; ++p) {
                        if (!hub.Servers.contains(p)) { port = p; break; }
                    }
                }
                if (hub.Servers.contains(port)) return false;
                m_ListenPort = port;
                m_MaxPeers = std::max(1u, maxPeers);
                m_IsServer = true;
                hub.Servers[port] = this;
                return true;
            }

            ConnectionHandle Connect(const NetworkEndpoint& endpoint) override {
                auto& hub = GetHub();
                LoopbackTransport* server = nullptr;
                {
                    std::lock_guard<std::mutex> lock(hub.Mutex);
                    const auto it = hub.Servers.find(endpoint.Port);
                    if (it == hub.Servers.end() || !it->second) return kInvalidConnectionHandle;
                    server = it->second;
                }

                const ConnectionHandle clientHandle = hub.NextHandle.fetch_add(1u);
                const ConnectionHandle serverHandle = hub.NextHandle.fetch_add(1u);

                {
                    std::lock_guard<std::mutex> lock(server->m_Mutex);
                    if (server->m_Links.size() >= server->m_MaxPeers) return kInvalidConnectionHandle;
                    PeerLink sLink{};
                    sLink.Remote = this;
                    sLink.RemoteHandle = clientHandle;
                    server->m_Links[serverHandle] = sLink;
                    NetworkEvent ev{};
                    ev.Kind = NetworkEventKind::Connected;
                    ev.Connection = serverHandle;
                    server->m_ImmediateEvents.push_back(std::move(ev));
                }
                {
                    std::lock_guard<std::mutex> lock(m_Mutex);
                    PeerLink cLink{};
                    cLink.Remote = server;
                    cLink.RemoteHandle = serverHandle;
                    m_Links[clientHandle] = cLink;
                    NetworkEvent ev{};
                    ev.Kind = NetworkEventKind::Connected;
                    ev.Connection = clientHandle;
                    m_ImmediateEvents.push_back(std::move(ev));
                }
                return clientHandle;
            }

            void Disconnect(ConnectionHandle handle, uint32_t reasonCode) override {
                LoopbackTransport* remote = nullptr;
                ConnectionHandle remoteHandle = kInvalidConnectionHandle;
                {
                    std::lock_guard<std::mutex> lock(m_Mutex);
                    const auto it = m_Links.find(handle);
                    if (it == m_Links.end()) return;
                    remote = it->second.Remote;
                    remoteHandle = it->second.RemoteHandle;
                    m_Links.erase(it);
                    NetworkEvent ev{};
                    ev.Kind = NetworkEventKind::Disconnected;
                    ev.Connection = handle;
                    ev.ReasonCode = reasonCode;
                    m_ImmediateEvents.push_back(std::move(ev));
                }
                if (remote && remoteHandle != kInvalidConnectionHandle) {
                    std::lock_guard<std::mutex> rlock(remote->m_Mutex);
                    const auto rit = remote->m_Links.find(remoteHandle);
                    if (rit != remote->m_Links.end()) {
                        remote->m_Links.erase(rit);
                        NetworkEvent ev{};
                        ev.Kind = NetworkEventKind::Disconnected;
                        ev.Connection = remoteHandle;
                        ev.ReasonCode = reasonCode;
                        remote->m_ImmediateEvents.push_back(std::move(ev));
                    }
                }
            }

            bool SendPacket(ConnectionHandle handle, uint8_t channel, SendFlags flags,
                            const uint8_t* data, size_t sizeBytes) override {
                if (channel >= kNetworkChannelCount) return false;
                LoopbackTransport* remote = nullptr;
                ConnectionHandle remoteHandle = kInvalidConnectionHandle;
                NetworkFaultConfig fault{};
                uint64_t rngSnapshot = 0u;
                uint64_t seq = 0u;
                double now = 0.0;
                {
                    std::lock_guard<std::mutex> lock(m_Mutex);
                    const auto it = m_Links.find(handle);
                    if (it == m_Links.end() || !it->second.Remote) return false;
                    remote = it->second.Remote;
                    remoteHandle = it->second.RemoteHandle;
                    it->second.Stats.PacketsSent++;
                    it->second.BytesSentWindow += sizeBytes;
                    it->second.PacketsAttempted++;
                    fault = m_Fault;
                    now = m_ClockSec;
                    if (flags == SendFlags::Reliable || flags == SendFlags::ReliableOrdered) {
                        uint64_t& nextSeq = it->second.NextReliableSeq[channel];
                        if (nextSeq == 0u) nextSeq = 1u;
                        seq = nextSeq++;
                    }
                    rngSnapshot = NextRng(m_RngState);
                }

                const bool reliable = (flags == SendFlags::Reliable || flags == SendFlags::ReliableOrdered);
                uint64_t localRng = rngSnapshot;
                const bool dropped = (!reliable) && (fault.PacketLossPct > 0.0f) &&
                                     (Rand01(localRng) * 100.0f < fault.PacketLossPct);
                if (dropped) {
                    std::lock_guard<std::mutex> lock(m_Mutex);
                    auto it = m_Links.find(handle);
                    if (it != m_Links.end()) it->second.PacketsDropped++;
                    return true; // Simulated wire drop.
                }

                // Simulated reliable retransmission adds RTT penalty when hit by packet loss.
                int retransmits = 0;
                if (reliable && fault.PacketLossPct > 0.0f) {
                    while (retransmits < 6 && Rand01(localRng) * 100.0f < fault.PacketLossPct) {
                        ++retransmits;
                    }
                    if (retransmits > 0) {
                        std::lock_guard<std::mutex> lock(m_Mutex);
                        auto it = m_Links.find(handle);
                        if (it != m_Links.end()) it->second.PacketsDropped += static_cast<uint64_t>(retransmits);
                    }
                }

                const double baseDelay = std::max(0.0, static_cast<double>(fault.LatencyMs) * 0.0005); // one-way
                const double jitter = (fault.JitterMs > 0.0f)
                    ? ((static_cast<double>(Rand01(localRng)) * 2.0 - 1.0) * static_cast<double>(fault.JitterMs) * 0.0005)
                    : 0.0;
                const double retransmitPenalty = static_cast<double>(retransmits) * std::max(0.02, baseDelay * 2.0);
                double reorderDelay = 0.0;
                if (!reliable && fault.ReorderPct > 0.0f && Rand01(localRng) * 100.0f < fault.ReorderPct) {
                    reorderDelay = 0.015 + static_cast<double>(Rand01(localRng)) * 0.04;
                }

                const int copies = (!reliable && fault.DuplicatePct > 0.0f &&
                                    Rand01(localRng) * 100.0f < fault.DuplicatePct) ? 2 : 1;

                std::lock_guard<std::mutex> rlock(remote->m_Mutex);
                if (!remote->m_Links.contains(remoteHandle)) return false;
                for (int c = 0; c < copies; ++c) {
                    PendingPacket pkt{};
                    pkt.DeliverAtSec = std::max(remote->m_ClockSec, now + std::max(0.0, baseDelay + jitter) + retransmitPenalty + reorderDelay);
                    pkt.Seq = seq;
                    pkt.From = remoteHandle;
                    pkt.Channel = channel;
                    pkt.Flags = flags;
                    if (data && sizeBytes > 0u) pkt.Data.assign(data, data + sizeBytes);
                    remote->m_Inbox.push_back(std::move(pkt));
                }
                return true;
            }

            void PollEvents(float dtSeconds, std::vector<NetworkEvent>& outEvents) override {
                std::lock_guard<std::mutex> lock(m_Mutex);
                if (dtSeconds > 0.0f) {
                    m_ClockSec += static_cast<double>(dtSeconds);
                    m_StatsTimer += dtSeconds;
                }

                while (!m_ImmediateEvents.empty()) {
                    outEvents.push_back(std::move(m_ImmediateEvents.front()));
                    m_ImmediateEvents.pop_front();
                }

                std::vector<PendingPacket> remaining;
                remaining.reserve(m_Inbox.size());
                for (auto& pkt : m_Inbox) {
                    if (pkt.DeliverAtSec > m_ClockSec + 1e-6) {
                        remaining.push_back(std::move(pkt));
                        continue;
                    }
                    auto lit = m_Links.find(pkt.From);
                    if (lit == m_Links.end()) continue;
                    PeerLink& link = lit->second;

                    if (pkt.Flags == SendFlags::ReliableOrdered && pkt.Seq > 0u) {
                        uint64_t& expect = link.ExpectedRecvOrderedSeq[pkt.Channel];
                        if (expect == 0u) expect = 1u;
                        if (pkt.Seq < expect) continue;
                        if (pkt.Seq > expect) {
                            link.OrderedHoldback[pkt.Channel][pkt.Seq] = std::move(pkt.Data);
                            continue;
                        }
                        link.Stats.PacketsRecv++;
                        link.BytesRecvWindow += pkt.Data.size();
                        NetworkEvent ev{};
                        ev.Kind = NetworkEventKind::PacketReceived;
                        ev.Connection = pkt.From;
                        ev.Channel = pkt.Channel;
                        ev.Payload = std::move(pkt.Data);
                        outEvents.push_back(std::move(ev));
                        ++expect;
                        auto& hold = link.OrderedHoldback[pkt.Channel];
                        while (true) {
                            auto hit = hold.find(expect);
                            if (hit == hold.end()) break;
                            link.Stats.PacketsRecv++;
                            link.BytesRecvWindow += hit->second.size();
                            NetworkEvent hev{};
                            hev.Kind = NetworkEventKind::PacketReceived;
                            hev.Connection = pkt.From;
                            hev.Channel = pkt.Channel;
                            hev.Payload = std::move(hit->second);
                            outEvents.push_back(std::move(hev));
                            hold.erase(hit);
                            ++expect;
                        }
                    } else {
                        link.Stats.PacketsRecv++;
                        link.BytesRecvWindow += pkt.Data.size();
                        NetworkEvent ev{};
                        ev.Kind = NetworkEventKind::PacketReceived;
                        ev.Connection = pkt.From;
                        ev.Channel = pkt.Channel;
                        ev.Payload = std::move(pkt.Data);
                        outEvents.push_back(std::move(ev));
                    }
                }
                m_Inbox = std::move(remaining);

                if (m_StatsTimer >= 0.25f) {
                    const float inv = 1.0f / m_StatsTimer;
                    for (auto& [_, link] : m_Links) {
                        link.Stats.RttMs = m_Fault.LatencyMs;
                        link.Stats.JitterMs = m_Fault.JitterMs;
                        link.Stats.BytesSentPerSec = static_cast<float>(link.BytesSentWindow) * inv;
                        link.Stats.BytesRecvPerSec = static_cast<float>(link.BytesRecvWindow) * inv;
                        link.Stats.PacketLossRatio = (link.PacketsAttempted > 0u)
                            ? static_cast<float>(link.PacketsDropped) / static_cast<float>(link.PacketsAttempted)
                            : 0.0f;
                        link.BytesSentWindow = 0u;
                        link.BytesRecvWindow = 0u;
                    }
                    m_StatsTimer = 0.0f;
                }
            }

            bool GetConnectionStats(ConnectionHandle handle, ConnectionStats& outStats) const override {
                std::lock_guard<std::mutex> lock(m_Mutex);
                const auto it = m_Links.find(handle);
                if (it == m_Links.end()) return false;
                outStats = it->second.Stats;
                return true;
            }

            void Shutdown() override {
                if (m_IsServer) {
                    auto& hub = GetHub();
                    std::lock_guard<std::mutex> lock(hub.Mutex);
                    const auto it = hub.Servers.find(m_ListenPort);
                    if (it != hub.Servers.end() && it->second == this) hub.Servers.erase(it);
                    m_IsServer = false;
                }
                std::vector<ConnectionHandle> handles;
                {
                    std::lock_guard<std::mutex> lock(m_Mutex);
                    for (const auto& [h, _] : m_Links) handles.push_back(h);
                }
                for (ConnectionHandle h : handles) Disconnect(h, 0u);
                std::lock_guard<std::mutex> lock(m_Mutex);
                m_Inbox.clear();
                m_ImmediateEvents.clear();
                m_ListenPort = 0u;
            }

        private:
            mutable std::mutex m_Mutex;
            std::unordered_map<ConnectionHandle, PeerLink> m_Links;
            std::deque<NetworkEvent> m_ImmediateEvents;
            std::vector<PendingPacket> m_Inbox;
            NetworkFaultConfig m_Fault{};
            uint64_t m_RngState = 1337u;
            double m_ClockSec = 0.0;
            float m_StatsTimer = 0.0f;
            uint16_t m_ListenPort = 0u;
            uint32_t m_MaxPeers = 32u;
            bool m_IsServer = false;
        };

    } // namespace

    std::unique_ptr<INetworkTransport> CreateLoopbackTransport() {
        return std::make_unique<LoopbackTransport>();
    }

} // namespace Kite
