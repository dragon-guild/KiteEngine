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

#include <Kite/SDK/CoreTypes.hpp>

#include <cstdint>
#include <type_traits>

namespace Kite::SDK {

enum class NetworkEventKindPOD : std::uint32_t {
    Connected = 0,
    Disconnected = 1,
    PacketReceived = 2,
    StatsUpdated = 3
};

struct NetworkEndpointPOD {
    char Address[128];
    char Identity[128];
    std::uint16_t Port;
    std::uint16_t Reserved;
};
static_assert(std::is_standard_layout_v<NetworkEndpointPOD> && std::is_trivially_copyable_v<NetworkEndpointPOD>);

struct ConnectionStatsPOD {
    float RttMs;
    float JitterMs;
    float PacketLossRatio;
    float BytesSentPerSec;
    float BytesRecvPerSec;
    std::uint64_t PacketsSent;
    std::uint64_t PacketsRecv;
};
static_assert(std::is_standard_layout_v<ConnectionStatsPOD> && std::is_trivially_copyable_v<ConnectionStatsPOD>);

struct NetworkEventPOD {
    NetworkEventKindPOD Kind;
    std::uint64_t Connection;
    std::uint8_t Channel;
    std::uint8_t Reserved[3];
    std::uint32_t ReasonCode;
    const std::uint8_t* Data;
    std::uint32_t DataSize;
    ConnectionStatsPOD Stats;
};
static_assert(std::is_standard_layout_v<NetworkEventPOD> && std::is_trivially_copyable_v<NetworkEventPOD>);

using NetworkEventCallbackPOD = void (*)(void* cbUser, const NetworkEventPOD* ev);

// Implemented by transport plugins (e.g., Plugins/NetENet, future Plugins/NetGNS).
struct NetworkTransportProviderV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    const char* BackendName; // e.g., "enet", "gns"
    std::uint32_t Capabilities; // Bitmask matching Kite::TransportCapabilities
    void* User;
    void* (*CreateInstance)(void* user);
    void (*DestroyInstance)(void* user, void* instance);
    bool (*Listen)(void* instance, const NetworkEndpointPOD* endpoint, std::uint32_t maxPeers);
    std::uint64_t (*Connect)(void* instance, const NetworkEndpointPOD* endpoint);
    void (*Disconnect)(void* instance, std::uint64_t connection, std::uint32_t reasonCode);
    bool (*SendPacket)(void* instance, std::uint64_t connection, std::uint8_t channel,
                       std::uint8_t sendFlags, const std::uint8_t* data, std::uint32_t sizeBytes);
    void (*PollEvents)(void* instance, float dtSeconds, NetworkEventCallbackPOD cb, void* cbUser);
    bool (*GetConnectionStats)(void* instance, std::uint64_t connection, ConnectionStatsPOD* outStats);
    std::uint16_t (*GetBoundPort)(void* instance);
    void (*Shutdown)(void* instance);
};
static_assert(std::is_standard_layout_v<NetworkTransportProviderV1> && std::is_trivially_copyable_v<NetworkTransportProviderV1>);

// Host service 13: SDK::NetworkTransportServiceId = 13.
struct NetworkTransportService {
    std::uint32_t StructSize;
    std::uint32_t Version;
    void* User;
    bool (*RegisterTransportProvider)(void* user, std::uint64_t owner, const NetworkTransportProviderV1* provider);
    void (*UnregisterTransportProvider)(void* user, std::uint64_t owner, const char* backendName);
};
static_assert(std::is_standard_layout_v<NetworkTransportService> && std::is_trivially_copyable_v<NetworkTransportService>);

} // namespace Kite::SDK
