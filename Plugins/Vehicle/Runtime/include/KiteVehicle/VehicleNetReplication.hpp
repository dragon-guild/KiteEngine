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

#include <cstdint>
#include <type_traits>

namespace KiteVehicle {

// Compact 16-byte quantized dynamic state packet per vehicle assembly (replaces per-part transforms).
struct VehicleDynamicStatePacket16B {
    std::uint16_t EngineRpmQ = 0u;     // [0..16383 RPM]
    std::int8_t ThrottleQ = 0;         // [-127..127]
    std::int8_t SteerQ = 0;            // [-127..127]
    std::uint8_t BrakeQ = 0u;          // [0..255]
    std::int8_t Gear = 0;              // [-1..10]
    std::uint16_t SprocketPhaseQ = 0u; // [0..65535] wrapped [0..1)
    std::int16_t SprocketVelQ = 0;     // mm/s (clamped +-32.767 m/s)
    std::uint8_t WheelCompPacked[4]{}; // 4x quantized suspension compressions [0..255]
    std::uint8_t Flags = 0u;           // bit0 DetrackL, bit1 DetrackR, bit2 Handbrake, bit3 PivotTurn
    std::uint8_t TopologyRevLow = 0u;  // Low 8 bits of assembly TopologyRevision
};
static_assert(sizeof(VehicleDynamicStatePacket16B) == 16u, "VehicleDynamicStatePacket16B must be exactly 16 bytes");
static_assert(std::is_standard_layout_v<VehicleDynamicStatePacket16B> && std::is_trivially_copyable_v<VehicleDynamicStatePacket16B>);

struct VehicleDynamicStateInput {
    float EngineRpm = 0.0f;
    float Throttle = 0.0f;
    float Steer = 0.0f;
    float Brake = 0.0f;
    std::int32_t Gear = 0;
    float SprocketPhaseNorm = 0.0f;
    float SprocketVelMps = 0.0f;
    float WheelCompression[4]{};
    bool IsDetrackedLeft = false;
    bool IsDetrackedRight = false;
    bool Handbrake = false;
    bool PivotTurn = false;
    std::uint32_t TopologyRevision = 0u;
};

struct VehicleTopologyDeltaRpc {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t PartEntity = 0u;
    std::uint64_t ParentPartEntity = 0u;
    std::uint64_t SocketIdHash = 0u;
    std::uint32_t Op = 0u; // 0=Attach, 1=Detach, 2=Breakoff
    std::uint32_t TopologyRevision = 0u;
    float LocalOffset[3]{};
    float LocalRotationWxyz[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
};

VehicleDynamicStatePacket16B PackVehicleDynamicState16B(const VehicleDynamicStateInput& in) noexcept;
VehicleDynamicStateInput UnpackVehicleDynamicState16B(const VehicleDynamicStatePacket16B& pkt) noexcept;

void EncodeTopologyDeltaRpc(const VehicleTopologyDeltaRpc& rpc, std::uint8_t outBytes[68]) noexcept;
bool DecodeTopologyDeltaRpc(const std::uint8_t bytes[68], VehicleTopologyDeltaRpc& outRpc) noexcept;

// Smooth client prediction reconciliation with hard snap above snapThresholdMeters.
void ReconcileDriverPrediction(const float predictedPos3[3],
                               const float serverPos3[3],
                               float smoothAlpha,
                               float snapThresholdMeters,
                               float outCorrectedPos3[3]) noexcept;

} // namespace KiteVehicle
