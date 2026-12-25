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

#include "KiteVehicle/VehicleNetReplication.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace KiteVehicle {

VehicleDynamicStatePacket16B PackVehicleDynamicState16B(const VehicleDynamicStateInput& in) noexcept {
    VehicleDynamicStatePacket16B p{};
    p.EngineRpmQ = static_cast<std::uint16_t>(std::clamp(std::round(in.EngineRpm), 0.0f, 16383.0f));
    p.ThrottleQ = static_cast<std::int8_t>(std::clamp(std::round(in.Throttle * 127.0f), -127.0f, 127.0f));
    p.SteerQ = static_cast<std::int8_t>(std::clamp(std::round(in.Steer * 127.0f), -127.0f, 127.0f));
    p.BrakeQ = static_cast<std::uint8_t>(std::clamp(std::round(in.Brake * 255.0f), 0.0f, 255.0f));
    p.Gear = static_cast<std::int8_t>(std::clamp(in.Gear, -1, 10));

    float wrapped = std::fmod(in.SprocketPhaseNorm, 1.0f);
    if (wrapped < 0.0f) wrapped += 1.0f;
    p.SprocketPhaseQ = static_cast<std::uint16_t>(std::clamp(std::round(wrapped * 65535.0f), 0.0f, 65535.0f));
    p.SprocketVelQ = static_cast<std::int16_t>(std::clamp(std::round(in.SprocketVelMps * 1000.0f), -32767.0f, 32767.0f));

    for (int i = 0; i < 4; ++i) {
        p.WheelCompPacked[i] = static_cast<std::uint8_t>(std::clamp(std::round(in.WheelCompression[i] * 255.0f), 0.0f, 255.0f));
    }
    p.Flags = static_cast<std::uint8_t>(
        (in.IsDetrackedLeft ? 0x01u : 0u) |
        (in.IsDetrackedRight ? 0x02u : 0u) |
        (in.Handbrake ? 0x04u : 0u) |
        (in.PivotTurn ? 0x08u : 0u));
    p.TopologyRevLow = static_cast<std::uint8_t>(in.TopologyRevision & 0xFFu);
    return p;
}

VehicleDynamicStateInput UnpackVehicleDynamicState16B(const VehicleDynamicStatePacket16B& p) noexcept {
    VehicleDynamicStateInput out{};
    out.EngineRpm = static_cast<float>(p.EngineRpmQ);
    out.Throttle = static_cast<float>(p.ThrottleQ) / 127.0f;
    out.Steer = static_cast<float>(p.SteerQ) / 127.0f;
    out.Brake = static_cast<float>(p.BrakeQ) / 255.0f;
    out.Gear = static_cast<std::int32_t>(p.Gear);
    out.SprocketPhaseNorm = static_cast<float>(p.SprocketPhaseQ) / 65535.0f;
    out.SprocketVelMps = static_cast<float>(p.SprocketVelQ) * 0.001f;
    for (int i = 0; i < 4; ++i) {
        out.WheelCompression[i] = static_cast<float>(p.WheelCompPacked[i]) / 255.0f;
    }
    out.IsDetrackedLeft = (p.Flags & 0x01u) != 0u;
    out.IsDetrackedRight = (p.Flags & 0x02u) != 0u;
    out.Handbrake = (p.Flags & 0x04u) != 0u;
    out.PivotTurn = (p.Flags & 0x08u) != 0u;
    out.TopologyRevision = static_cast<std::uint32_t>(p.TopologyRevLow);
    return out;
}

void EncodeTopologyDeltaRpc(const VehicleTopologyDeltaRpc& rpc, std::uint8_t outBytes[68]) noexcept {
    std::uint8_t* ptr = outBytes;
    auto write = [&](const void* src, std::size_t n) { std::memcpy(ptr, src, n); ptr += n; };
    write(&rpc.AssemblyRootEntity, 8u);
    write(&rpc.PartEntity, 8u);
    write(&rpc.ParentPartEntity, 8u);
    write(&rpc.SocketIdHash, 8u);
    write(&rpc.Op, 4u);
    write(&rpc.TopologyRevision, 4u);
    write(rpc.LocalOffset, 12u);
    write(rpc.LocalRotationWxyz, 16u);
}

bool DecodeTopologyDeltaRpc(const std::uint8_t bytes[68], VehicleTopologyDeltaRpc& outRpc) noexcept {
    if (!bytes) return false;
    const std::uint8_t* ptr = bytes;
    auto read = [&](void* dst, std::size_t n) { std::memcpy(dst, ptr, n); ptr += n; };
    read(&outRpc.AssemblyRootEntity, 8u);
    read(&outRpc.PartEntity, 8u);
    read(&outRpc.ParentPartEntity, 8u);
    read(&outRpc.SocketIdHash, 8u);
    read(&outRpc.Op, 4u);
    read(&outRpc.TopologyRevision, 4u);
    read(outRpc.LocalOffset, 12u);
    read(outRpc.LocalRotationWxyz, 16u);
    return outRpc.Op <= 2u && outRpc.AssemblyRootEntity != 0u;
}

void ReconcileDriverPrediction(const float predictedPos3[3],
                               const float serverPos3[3],
                               float smoothAlpha,
                               float snapThresholdMeters,
                               float outCorrectedPos3[3]) noexcept {
    const float dx = serverPos3[0] - predictedPos3[0];
    const float dy = serverPos3[1] - predictedPos3[1];
    const float dz = serverPos3[2] - predictedPos3[2];
    const float distSq = dx * dx + dy * dy + dz * dz;
    const float snap = std::max(0.05f, snapThresholdMeters);
    if (distSq >= snap * snap) {
        outCorrectedPos3[0] = serverPos3[0];
        outCorrectedPos3[1] = serverPos3[1];
        outCorrectedPos3[2] = serverPos3[2];
    } else {
        const float a = std::clamp(smoothAlpha, 0.0f, 1.0f);
        outCorrectedPos3[0] = predictedPos3[0] + dx * a;
        outCorrectedPos3[1] = predictedPos3[1] + dy * a;
        outCorrectedPos3[2] = predictedPos3[2] + dz * a;
    }
}

VehicleFlightStatePacket16B PackVehicleFlightState16B(const VehicleFlightStateInput& in) noexcept {
    VehicleFlightStatePacket16B p{};
    auto qSigned = [](float v) -> std::int8_t {
        return static_cast<std::int8_t>(std::clamp(std::round(v * 127.0f), -127.0f, 127.0f));
    };
    auto qUnorm = [](float v) -> std::uint8_t {
        return static_cast<std::uint8_t>(std::clamp(std::round(v * 255.0f), 0.0f, 255.0f));
    };
    p.PitchCtrlQ = qSigned(in.PitchCtrl);
    p.RollCtrlQ = qSigned(in.RollCtrl);
    p.YawCtrlQ = qSigned(in.YawCtrl);
    p.FlapQ = qUnorm(in.FlapNorm);
    p.CollectiveQ = qSigned(in.CollectiveNorm);
    p.CyclicPitchQ = qSigned(in.CyclicPitchNorm);
    p.CyclicRollQ = qSigned(in.CyclicRollNorm);
    p.JetSpoolQ = qUnorm(in.JetSpoolNorm);
    p.RotorRpmQ = static_cast<std::uint16_t>(std::clamp(std::round(in.RotorRpm), 0.0f, 65535.0f));
    p.PropRpmQ = static_cast<std::uint16_t>(std::clamp(std::round(in.PropRpm), 0.0f, 65535.0f));
    p.AfterburnerQ = qUnorm(in.AfterburnerNorm);
    p.FcsModeAndGear = static_cast<std::uint8_t>(
        (in.FcsMode & 0x03u) |
        (in.GearRetracted ? 0x04u : 0u) |
        (in.InVrs ? 0x08u : 0u) |
        (in.InGroundEffect ? 0x10u : 0u));
    p.DamageFlags = static_cast<std::uint8_t>(
        (in.WingLeftSheared ? 0x01u : 0u) |
        (in.WingRightSheared ? 0x02u : 0u) |
        (in.TailRotorSheared ? 0x04u : 0u) |
        (in.MainRotorSheared ? 0x08u : 0u));
    p.TopologyRevLow = static_cast<std::uint8_t>(in.TopologyRevision & 0xFFu);
    return p;
}

VehicleFlightStateInput UnpackVehicleFlightState16B(const VehicleFlightStatePacket16B& p) noexcept {
    VehicleFlightStateInput out{};
    out.PitchCtrl = static_cast<float>(p.PitchCtrlQ) / 127.0f;
    out.RollCtrl = static_cast<float>(p.RollCtrlQ) / 127.0f;
    out.YawCtrl = static_cast<float>(p.YawCtrlQ) / 127.0f;
    out.FlapNorm = static_cast<float>(p.FlapQ) / 255.0f;
    out.CollectiveNorm = static_cast<float>(p.CollectiveQ) / 127.0f;
    out.CyclicPitchNorm = static_cast<float>(p.CyclicPitchQ) / 127.0f;
    out.CyclicRollNorm = static_cast<float>(p.CyclicRollQ) / 127.0f;
    out.JetSpoolNorm = static_cast<float>(p.JetSpoolQ) / 255.0f;
    out.RotorRpm = static_cast<float>(p.RotorRpmQ);
    out.PropRpm = static_cast<float>(p.PropRpmQ);
    out.AfterburnerNorm = static_cast<float>(p.AfterburnerQ) / 255.0f;
    out.FcsMode = static_cast<std::uint8_t>(p.FcsModeAndGear & 0x03u);
    out.GearRetracted = (p.FcsModeAndGear & 0x04u) != 0u;
    out.InVrs = (p.FcsModeAndGear & 0x08u) != 0u;
    out.InGroundEffect = (p.FcsModeAndGear & 0x10u) != 0u;
    out.WingLeftSheared = (p.DamageFlags & 0x01u) != 0u;
    out.WingRightSheared = (p.DamageFlags & 0x02u) != 0u;
    out.TailRotorSheared = (p.DamageFlags & 0x04u) != 0u;
    out.MainRotorSheared = (p.DamageFlags & 0x08u) != 0u;
    out.TopologyRevision = static_cast<std::uint32_t>(p.TopologyRevLow);
    return out;
}

} // namespace KiteVehicle
