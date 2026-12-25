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

inline constexpr const char* kRotorDiskModuleTypeId = "kite.vehicle/RotorDiskModule";
inline constexpr std::uint32_t kRotorSchemaVersion = 1u;
inline constexpr std::int32_t kRotorPhaseExecutionOrder = 108;

enum class RotorKind : std::uint32_t {
    MainRotor = 0,
    TailRotor = 1,
    Coaxial = 2,
    Tiltrotor = 3,
    Multirotor = 4
};

struct RotorDiskModuleComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t DriveInputEntity = 0u;
    std::uint32_t Kind = static_cast<std::uint32_t>(RotorKind::MainRotor);
    std::uint32_t BladeCount = 4u;
    std::uint32_t AzimuthSectors = 8u;       // [4..12]
    std::uint32_t RadialStations = 4u;       // [2..4]
    float RadiusMeters = 5.2f;
    float ChordMeters = 0.36f;
    float BladeTwistDeg = -8.0f;             // Root-to-tip washout
    float RotorInertiaKgM2 = 1200.0f;
    float SpinSign = 1.0f;                   // +1 CCW, -1 CW
    float AngularVelRadSec = 32.0f;          // ~305 RPM
    float CollectivePitchDeg = 6.0f;
    float CyclicPitchDeg = 0.0f;
    float CyclicRollDeg = 0.0f;
    float LocalOffset[3]{};
    float LocalRotation[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
    float HeightAboveGroundMeters = 50.0f;
    float ConingAngleDeg = 0.0f;
    float FlappingPitchDeg = 0.0f;
    float FlappingRollDeg = 0.0f;
    float InducedInflowMps = 0.0f;
    float LastThrustN = 0.0f;
    float LastReactionTorqueNm = 0.0f;
    float LastAerodynamicTorqueNm = 0.0f;
    float BlurredDiskBlend = 1.0f;           // 0 = 3D blades (<150 RPM), 1 = blurred disk (>=250 RPM)
    std::uint64_t DiskProxyBatchId = 0u;
    std::uint8_t InVortexRingState = 0u;
    std::uint8_t InGroundEffect = 0u;
    std::uint8_t IsSheared = 0u;
    std::uint8_t Reserved = 0u;
    char BladeDiskMeshPath[128]{};
    char BladeDiskMaterialPath[128]{};
};
static_assert(std::is_standard_layout_v<RotorDiskModuleComponent> &&
              std::is_trivially_copyable_v<RotorDiskModuleComponent>);

} // namespace KiteVehicle
