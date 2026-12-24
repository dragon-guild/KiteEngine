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

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "winmm.lib")
#endif

#include <Kite/PluginSDK.hpp>
#include <enet/enet.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <unordered_map>

namespace KiteNetENet {
namespace {

constexpr std::uint32_t kENetChannelCount = 8u;
// Matching Kite::TransportCapabilities bitmask values (SupportsChannels | SupportsPacketStats).
constexpr std::uint32_t kENetCapabilities = (1u << 3) | (1u << 4);

std::atomic<int> g_ENetInitCount{ 0 };

bool EnsureENetInitialized() noexcept {
    if (g_ENetInitCount.fetch_add(1) == 0) {
        if (enet_initialize() != 0) {
            g_ENetInitCount.fetch_sub(1);
            return false;
        }
    }
    return true;
}

void ReleaseENetInitialized() noexcept {
    if (g_ENetInitCount.fetch_sub(1) == 1) {
        enet_deinitialize();
    }
}

enet_uint32 MapSendFlags(std::uint8_t kiteFlags) noexcept {
    switch (kiteFlags) {
        case 0: return ENET_PACKET_FLAG_UNSEQUENCED;
        case 1: return 0u; // unreliable sequenced (default ENet channel behavior)
        case 2: return ENET_PACKET_FLAG_RELIABLE;
        case 3: return ENET_PACKET_FLAG_RELIABLE;
        default: return 0u;
    }
}

struct ENetInstance {
    ENetHost* Host = nullptr;
    std::uint16_t BoundPort = 0u;
    std::uint64_t NextHandle = 1u;
    std::unordered_map<std::uint64_t, ENetPeer*> HandleToPeer;
    std::unordered_map<std::uint64_t, std::uint64_t> PacketsSent;
    std::unordered_map<std::uint64_t, std::uint64_t> PacketsRecv;
    std::unordered_map<std::uint64_t, std::uint64_t> BytesSentWin;
    std::unordered_map<std::uint64_t, std::uint64_t> BytesRecvWin;
    float StatsTimer = 0.0f;
    float LastBytesSentPerSec = 0.0f;
    float LastBytesRecvPerSec = 0.0f;

    std::uint64_t AssignHandle(ENetPeer* peer) {
        if (!peer) return 0u;
        if (peer->data != nullptr) {
            return static_cast<std::uint64_t>(reinterpret_cast<uintptr_t>(peer->data));
        }
        const std::uint64_t h = NextHandle++;
        peer->data = reinterpret_cast<void*>(static_cast<uintptr_t>(h));
        HandleToPeer[h] = peer;
        return h;
    }

    void RemovePeer(ENetPeer* peer, std::uint64_t& outHandle) {
        outHandle = 0u;
        if (!peer) return;
        outHandle = static_cast<std::uint64_t>(reinterpret_cast<uintptr_t>(peer->data));
        if (outHandle != 0u) {
            HandleToPeer.erase(outHandle);
            PacketsSent.erase(outHandle);
            PacketsRecv.erase(outHandle);
            BytesSentWin.erase(outHandle);
            BytesRecvWin.erase(outHandle);
        }
        peer->data = nullptr;
    }

    void DestroyHost() {
        if (Host) {
            enet_host_flush(Host);
            enet_host_destroy(Host);
            Host = nullptr;
        }
        HandleToPeer.clear();
        PacketsSent.clear();
        PacketsRecv.clear();
        BytesSentWin.clear();
        BytesRecvWin.clear();
        BoundPort = 0u;
    }
};

void* CreateInst(void*) {
    if (!EnsureENetInitialized()) return nullptr;
    return new ENetInstance();
}

void DestroyInst(void*, void* raw) {
    auto* inst = static_cast<ENetInstance*>(raw);
    if (!inst) return;
    inst->DestroyHost();
    delete inst;
    ReleaseENetInitialized();
}

bool ListenInst(void* raw, const Kite::SDK::NetworkEndpointPOD* ep, std::uint32_t maxPeers) {
    auto* inst = static_cast<ENetInstance*>(raw);
    if (!inst || !ep) return false;
    inst->DestroyHost();

    ENetAddress addr{};
    addr.host = ENET_HOST_ANY;
    if (ep->Address[0] != '\0' && ep->Address[0] != '*') {
        if (enet_address_set_host_ip(&addr, ep->Address) != 0) {
            enet_address_set_host(&addr, ep->Address);
        }
    }
    addr.port = ep->Port;

    inst->Host = enet_host_create(&addr, std::max<size_t>(1u, maxPeers), kENetChannelCount, 0u, 0u);
    if (!inst->Host) return false;
    inst->BoundPort = inst->Host->address.port;
    return true;
}

std::uint64_t ConnectInst(void* raw, const Kite::SDK::NetworkEndpointPOD* ep) {
    auto* inst = static_cast<ENetInstance*>(raw);
    if (!inst || !ep) return 0u;
    inst->DestroyHost();

    inst->Host = enet_host_create(nullptr, 1u, kENetChannelCount, 0u, 0u);
    if (!inst->Host) return 0u;

    ENetAddress addr{};
    const char* hostStr = (ep->Address[0] != '\0') ? ep->Address : "127.0.0.1";
    if (enet_address_set_host(&addr, hostStr) != 0) {
        inst->DestroyHost();
        return 0u;
    }
    addr.port = ep->Port;

    ENetPeer* peer = enet_host_connect(inst->Host, &addr, kENetChannelCount, 0u);
    if (!peer) {
        inst->DestroyHost();
        return 0u;
    }
    enet_host_flush(inst->Host);
    return inst->AssignHandle(peer);
}

void DisconnectInst(void* raw, std::uint64_t conn, std::uint32_t reasonCode) {
    auto* inst = static_cast<ENetInstance*>(raw);
    if (!inst || !inst->Host) return;
    const auto it = inst->HandleToPeer.find(conn);
    if (it == inst->HandleToPeer.end() || !it->second) return;
    enet_peer_disconnect_now(it->second, reasonCode);
    std::uint64_t removed = 0u;
    inst->RemovePeer(it->second, removed);
}

bool SendPacketInst(void* raw, std::uint64_t conn, std::uint8_t channel,
                    std::uint8_t sendFlags, const std::uint8_t* data, std::uint32_t sizeBytes) {
    auto* inst = static_cast<ENetInstance*>(raw);
    if (!inst || !inst->Host || channel >= kENetChannelCount) return false;
    const auto it = inst->HandleToPeer.find(conn);
    if (it == inst->HandleToPeer.end() || !it->second) return false;

    ENetPacket* pkt = enet_packet_create(data, sizeBytes, MapSendFlags(sendFlags));
    if (!pkt) return false;
    if (enet_peer_send(it->second, channel, pkt) != 0) {
        enet_packet_destroy(pkt);
        return false;
    }
    enet_host_flush(inst->Host);
    inst->PacketsSent[conn]++;
    inst->BytesSentWin[conn] += sizeBytes;
    return true;
}

void FillStats(const ENetInstance& inst, std::uint64_t conn, ENetPeer* peer,
               Kite::SDK::ConnectionStatsPOD& outStats) noexcept {
    outStats = {};
    if (!peer) return;
    outStats.RttMs = static_cast<float>(peer->roundTripTime);
    outStats.JitterMs = static_cast<float>(peer->roundTripTimeVariance);
    outStats.PacketLossRatio = static_cast<float>(peer->packetLoss) / static_cast<float>(ENET_PEER_PACKET_LOSS_SCALE);
    outStats.BytesSentPerSec = inst.LastBytesSentPerSec;
    outStats.BytesRecvPerSec = inst.LastBytesRecvPerSec;
    if (auto it = inst.PacketsSent.find(conn); it != inst.PacketsSent.end()) outStats.PacketsSent = it->second;
    if (auto it = inst.PacketsRecv.find(conn); it != inst.PacketsRecv.end()) outStats.PacketsRecv = it->second;
}

void PollEventsInst(void* raw, float dtSeconds, Kite::SDK::NetworkEventCallbackPOD cb, void* cbUser) {
    auto* inst = static_cast<ENetInstance*>(raw);
    if (!inst || !inst->Host) return;

    ENetEvent ev{};
    while (enet_host_service(inst->Host, &ev, 0u) > 0) {
        if (ev.type == ENET_EVENT_TYPE_CONNECT) {
            const std::uint64_t h = inst->AssignHandle(ev.peer);
            if (cb) {
                Kite::SDK::NetworkEventPOD out{};
                out.Kind = Kite::SDK::NetworkEventKindPOD::Connected;
                out.Connection = h;
                FillStats(*inst, h, ev.peer, out.Stats);
                cb(cbUser, &out);
            }
        } else if (ev.type == ENET_EVENT_TYPE_DISCONNECT) {
            std::uint64_t h = 0u;
            inst->RemovePeer(ev.peer, h);
            if (cb && h != 0u) {
                Kite::SDK::NetworkEventPOD out{};
                out.Kind = Kite::SDK::NetworkEventKindPOD::Disconnected;
                out.Connection = h;
                out.ReasonCode = ev.data;
                cb(cbUser, &out);
            }
        } else if (ev.type == ENET_EVENT_TYPE_RECEIVE) {
            const std::uint64_t h = inst->AssignHandle(ev.peer);
            inst->PacketsRecv[h]++;
            inst->BytesRecvWin[h] += static_cast<std::uint64_t>(ev.packet ? ev.packet->dataLength : 0u);
            if (cb && ev.packet) {
                Kite::SDK::NetworkEventPOD out{};
                out.Kind = Kite::SDK::NetworkEventKindPOD::PacketReceived;
                out.Connection = h;
                out.Channel = ev.channelID;
                out.Data = ev.packet->data;
                out.DataSize = static_cast<std::uint32_t>(ev.packet->dataLength);
                FillStats(*inst, h, ev.peer, out.Stats);
                cb(cbUser, &out);
            }
            if (ev.packet) enet_packet_destroy(ev.packet);
        }
    }

    if (dtSeconds > 0.0f) {
        inst->StatsTimer += dtSeconds;
        if (inst->StatsTimer >= 0.25f) {
            std::uint64_t sentSum = 0u, recvSum = 0u;
            for (const auto& [_, b] : inst->BytesSentWin) sentSum += b;
            for (const auto& [_, b] : inst->BytesRecvWin) recvSum += b;
            const float inv = 1.0f / inst->StatsTimer;
            inst->LastBytesSentPerSec = static_cast<float>(sentSum) * inv;
            inst->LastBytesRecvPerSec = static_cast<float>(recvSum) * inv;
            inst->BytesSentWin.clear();
            inst->BytesRecvWin.clear();
            inst->StatsTimer = 0.0f;
        }
    }
}

bool GetStatsInst(void* raw, std::uint64_t conn, Kite::SDK::ConnectionStatsPOD* outStats) {
    auto* inst = static_cast<ENetInstance*>(raw);
    if (!inst || !outStats) return false;
    const auto it = inst->HandleToPeer.find(conn);
    if (it == inst->HandleToPeer.end() || !it->second) return false;
    FillStats(*inst, conn, it->second, *outStats);
    return true;
}

std::uint16_t GetBoundPortInst(void* raw) {
    auto* inst = static_cast<ENetInstance*>(raw);
    return inst ? inst->BoundPort : 0u;
}

void ShutdownInst(void* raw) {
    auto* inst = static_cast<ENetInstance*>(raw);
    if (inst) inst->DestroyHost();
}

} // namespace

void FillENetProviderV1(Kite::SDK::NetworkTransportProviderV1& out) noexcept {
    out = {};
    out.StructSize = sizeof(out);
    out.Version = Kite::SDK::Version;
    out.BackendName = "enet";
    out.Capabilities = kENetCapabilities;
    out.User = nullptr;
    out.CreateInstance = &CreateInst;
    out.DestroyInstance = &DestroyInst;
    out.Listen = &ListenInst;
    out.Connect = &ConnectInst;
    out.Disconnect = &DisconnectInst;
    out.SendPacket = &SendPacketInst;
    out.PollEvents = &PollEventsInst;
    out.GetConnectionStats = &GetStatsInst;
    out.GetBoundPort = &GetBoundPortInst;
    out.Shutdown = &ShutdownInst;
}

} // namespace KiteNetENet
