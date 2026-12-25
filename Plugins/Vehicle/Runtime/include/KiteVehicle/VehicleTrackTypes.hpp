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

inline constexpr std::uint32_t kTrackSchemaVersion = 1u;
inline constexpr std::uint32_t kMaxTrackRoadWheels = 12u;
inline constexpr std::uint32_t kMaxTrackShoes = 128u;
inline constexpr std::uint32_t kMinTrackShoes = 32u;

inline constexpr const char* kCrossDriveGearboxTypeId = "kite.vehicle/CrossDriveGearbox";
inline constexpr const char* kTrackBeltModuleTypeId = "kite.vehicle/TrackBeltModule";

struct CrossDriveGearboxComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t InputEntity = 0u;
    std::uint64_t LeftTrackEntity = 0u;
    std::uint64_t RightTrackEntity = 0u;
    float DriveRatio = 4.2f;
    float SteerRatio = 1.6f;
    float Efficiency = 0.92f;
    float MaxSteerAngularVel = 18.0f;
    float RotationalInertia = 0.35f;
    float SteerInput = 0.0f;      // [-1..1]
    std::int32_t CurrentGear = 1; // 0 = Neutral (in-place pivot turn)
    float LeftSprocketOmega = 0.0f;
    float RightSprocketOmega = 0.0f;
    float LeftTorqueNm = 0.0f;
    float RightTorqueNm = 0.0f;
    std::uint8_t IsPivotTurning = 0u;
    std::uint8_t Reserved[3]{};
};

struct TrackBeltModuleComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t DriveInputEntity = 0u;
    std::uint64_t ProceduralBatchId = 0u;
    std::int32_t SideSign = 1;          // -1 = Left, +1 = Right
    std::uint32_t RoadWheelCount = 6u;  // [2..12]
    float LocalTrackX = 1.35f;
    float SprocketLocalY = 0.25f;
    float SprocketLocalZ = -2.2f;
    float SprocketRadius = 0.34f;
    float IdlerLocalY = 0.28f;
    float IdlerLocalZ = 2.2f;
    float IdlerRadius = 0.32f;
    float RoadWheelStartZ = 1.6f;
    float RoadWheelEndZ = -1.6f;
    float RoadWheelMountY = 0.0f;
    float RoadWheelRadius = 0.30f;
    float SuspensionRestLength = 0.35f;
    float SuspensionMaxLength = 0.50f;
    float SpringStiffness = 65000.0f;
    float BumpDamping = 6000.0f;
    float ReboundDamping = 8500.0f;
    float BeltWidthMeters = 0.55f;
    float BeltTotalLength = 11.2f;
    std::uint32_t ShoeCount = 64u;      // [32..128]
    float ShoePitch = 0.175f;
    float BeltTensionStiffness = 45000.0f;
    float GrouserLongitudinalMu = 1.35f;
    float GrouserLateralMu = 0.55f;
    float GroundPressureSoftSinkFactor = 0.25f;
    float DetrackImpulseThreshold = 35000.0f;
    float ReflectedInertia = 6.0f;
    float SprocketOmega = 0.0f;
    float LinearBeltSpeed = 0.0f;
    float ArcPhaseMeters = 0.0f;
    float TotalNormalForceN = 0.0f;
    float AverageGroundPressureKPa = 0.0f;
    float LongitudinalTractionN = 0.0f;
    float LateralForceN = 0.0f;
    float MidSpanDeflectionMax = 0.0f;
    float CurrentBeltTensionN = 0.0f;
    float UpperSagAmplitude = 0.0f;
    float UpperSagVelocity = 0.0f;
    std::uint8_t IsDetracked = 0u;
    std::uint8_t MidSpanContactCount = 0u;
    std::uint8_t GroundedWheelCount = 0u;
    std::uint8_t SimulationLodTier = 0u; // 0 = Full, 1 = Near, 2 = Far
    char ShoeMeshPath[128]{};
    char ShoeMaterialPath[128]{};
};

static_assert(std::is_standard_layout_v<CrossDriveGearboxComponent> && std::is_trivially_copyable_v<CrossDriveGearboxComponent>);
static_assert(std::is_standard_layout_v<TrackBeltModuleComponent> && std::is_trivially_copyable_v<TrackBeltModuleComponent>);

} // namespace KiteVehicle
