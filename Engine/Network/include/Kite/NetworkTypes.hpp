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

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    using ConnectionHandle = uint64_t;
    using PeerId = uint32_t;

    inline constexpr ConnectionHandle kInvalidConnectionHandle = 0u;
    inline constexpr PeerId kInvalidPeerId = 0u;
    inline constexpr PeerId kServerPeerId = 1u;
    inline constexpr uint8_t kNetworkChannelCount = 8u;

    enum class NetChannel : uint8_t {
        Control = 0,
        Snapshots = 1,
        Inputs = 2,
        ReliableRPC = 3,
        UnreliableRPC = 4,
        Bulk = 5,
        User0 = 6,
        User1 = 7
    };

    enum class SendFlags : uint8_t {
        Unreliable = 0,
        UnreliableSequenced = 1,
        Reliable = 2,
        ReliableOrdered = 3
    };

    enum class TransportCapabilities : uint32_t {
        None = 0,
        SupportsEncryption = 1u << 0,
        SupportsNatTraversal = 1u << 1,
        SupportsRelay = 1u << 2,
        SupportsChannels = 1u << 3,
        SupportsPacketStats = 1u << 4
    };

    inline constexpr TransportCapabilities operator|(TransportCapabilities a, TransportCapabilities b) noexcept {
        return static_cast<TransportCapabilities>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
    }

    inline constexpr bool HasTransportCapability(TransportCapabilities mask, TransportCapabilities cap) noexcept {
        return (static_cast<uint32_t>(mask) & static_cast<uint32_t>(cap)) != 0u;
    }

    struct NetworkEndpoint {
        std::string Address = "127.0.0.1";
        uint16_t Port = 7777u;
        std::string Identity; // Optional relay/platform identity (e.g., "steamid:...")

        KITE_API static NetworkEndpoint Parse(std::string_view text, uint16_t defaultPort = 7777u);
        KITE_API std::string ToString() const;
    };

    struct ConnectionStats {
        float RttMs = 0.0f;
        float JitterMs = 0.0f;
        float PacketLossRatio = 0.0f;
        float BytesSentPerSec = 0.0f;
        float BytesRecvPerSec = 0.0f;
        uint64_t PacketsSent = 0u;
        uint64_t PacketsRecv = 0u;
    };

    enum class NetworkEventKind : uint8_t {
        Connected = 0,
        Disconnected = 1,
        PacketReceived = 2,
        StatsUpdated = 3
    };

    struct NetworkEvent {
        NetworkEventKind Kind = NetworkEventKind::PacketReceived;
        ConnectionHandle Connection = kInvalidConnectionHandle;
        uint8_t Channel = 0u;
        uint32_t ReasonCode = 0u;
        std::vector<uint8_t> Payload;
        ConnectionStats Stats{};
    };

    struct NetworkFaultConfig {
        float LatencyMs = 0.0f;
        float JitterMs = 0.0f;
        float PacketLossPct = 0.0f;
        float DuplicatePct = 0.0f;
        float ReorderPct = 0.0f;
        uint64_t Seed = 1337u;
    };

} // namespace Kite
