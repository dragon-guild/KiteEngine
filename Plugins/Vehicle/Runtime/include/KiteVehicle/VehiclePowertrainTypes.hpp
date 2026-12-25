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

inline constexpr std::uint32_t kPowertrainSchemaVersion = 1u;

inline constexpr const char* kPowerSourceTypeId = "kite.vehicle/PowerSource";
inline constexpr const char* kClutchTypeId = "kite.vehicle/Clutch";
inline constexpr const char* kGearboxTypeId = "kite.vehicle/Gearbox";
inline constexpr const char* kDifferentialTypeId = "kite.vehicle/Differential";
inline constexpr const char* kDriveshaftTypeId = "kite.vehicle/Driveshaft";
inline constexpr const char* kMechanicalActuatorTypeId = "kite.vehicle/MechanicalActuator";
inline constexpr const char* kFreewheelingClutchTypeId = "kite.vehicle/FreewheelingClutch";

enum class ActuatorKind : std::uint32_t {
    MarinePropeller = 0,
    AirThruster = 1,
    WinchDrum = 2,
    RotaryJointMotor = 3,
    ElectricGenerator = 4
};

struct PowerSourceComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t OutputTargetEntity = 0u;
    std::uint32_t Kind = 0u; // 0=ICE, 1=Electric
    float MaxTorqueNm = 350.0f;
    float PeakTorqueRpm = 4200.0f;
    float RedlineRpm = 7000.0f;
    float IdleRpm = 900.0f;
    float StallRpm = 450.0f;
    float RotationalInertia = 0.25f;
    float EngineBrakingNm = 35.0f;
    float RegenEfficiency = 0.8f;
    float ThrottleInput = 0.0f;
    float CurrentRpm = 0.0f;
    float CurrentTorqueNm = 0.0f;
    float FuelDemandRate = 0.0f;
    float PowerOutputKw = 0.0f;
    float RegenPowerKw = 0.0f;
    std::uint8_t IsStalled = 0u;
    std::uint8_t IsRunning = 1u;
    std::uint8_t Reserved[2]{};
};

struct ClutchComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t InputEntity = 0u;
    std::uint64_t OutputEntity = 0u;
    float MaxTorqueNm = 700.0f;
    float Engagement = 1.0f; // [0..1]
    float RotationalInertia = 0.08f;
    float SlipAngularVel = 0.0f;
    float TransmittedTorqueNm = 0.0f;
    float Reserved = 0.0f;
};

struct GearboxComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t InputEntity = 0u;
    std::uint64_t OutputEntity = 0u;
    std::uint32_t GearCount = 5u;
    std::int32_t CurrentGear = 1; // -1=R, 0=N, 1..6
    std::int32_t TargetGear = 1;
    float FinalDriveRatio = 3.9f;
    float Efficiency = 0.95f;
    float ShiftDurationSec = 0.18f;
    float ShiftTimerSec = 0.0f;
    float ReverseRatio = -3.4f;
    float GearRatio1 = 3.5f;
    float GearRatio2 = 2.2f;
    float GearRatio3 = 1.5f;
    float GearRatio4 = 1.1f;
    float GearRatio5 = 0.85f;
    float GearRatio6 = 0.68f;
    float RotationalInertia = 0.15f;
    float InputRpm = 0.0f;
    float OutputRpm = 0.0f;
    float OutputTorqueNm = 0.0f;
};

struct DifferentialComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t InputEntity = 0u;
    std::uint64_t OutputLeftEntity = 0u;
    std::uint64_t OutputRightEntity = 0u;
    std::uint32_t Kind = 0u; // 0=Open, 1=LimitedSlip, 2=Locked, 3=TransferCase
    float LockFactor = 0.0f;
    float BiasRatio = 2.0f;
    float FrontRearSplit = 0.5f;
    float LowRangeRatio = 2.0f;
    std::uint8_t LowRangeActive = 0u;
    std::uint8_t LockDiff = 0u;
    std::uint8_t Reserved[2]{};
    float RotationalInertia = 0.12f;
    float LeftTorqueNm = 0.0f;
    float RightTorqueNm = 0.0f;
    float Efficiency = 0.96f;
};

struct DriveshaftComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t SourceEntity = 0u;
    std::uint64_t TargetEntity = 0u;
    float SourceLocalOffset[3] = { 0.0f, 0.0f, 0.0f };
    float TargetLocalOffset[3] = { 0.0f, 0.0f, 0.0f };
    float SourceLocalAxis[3] = { 0.0f, 0.0f, 1.0f };
    float TargetLocalAxis[3] = { 0.0f, 0.0f, 1.0f };
    float MinLength = 0.2f;
    float MaxLength = 2.5f;
    float MaxShaftAngleDeg = 35.0f;
    float MaxTorqueNm = 4000.0f;
    float TorsionalStiffness = 12000.0f;
    float TorsionalDamping = 250.0f;
    float RotationalInertia = 0.06f;
    float CurrentLength = 1.0f;
    float CurrentGimbalAngleDeg = 0.0f;
    float CurrentTorqueNm = 0.0f;
    std::uint8_t IsSheared = 0u;
    std::uint8_t Reserved[3]{};
};

struct MechanicalActuatorComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t InputEntity = 0u;
    std::uint32_t Kind = 0u; // ActuatorKind
    float ThrustAxisLocal[3] = { 0.0f, 0.0f, 1.0f };
    float Efficiency = 0.85f;
    float MaxForceOrTorque = 5000.0f;
    float DragCoeff = 0.25f;
    float RotationalInertia = 0.2f;
    float CurrentRpm = 0.0f;
    float CurrentOutputForce = 0.0f;
    float GeneratedPowerKw = 0.0f;
    float CableLengthMeters = 0.0f;
    float WinchDirection = 0.0f;
};

struct FreewheelingClutchComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t InputEntity = 0u;
    std::uint64_t OutputEntity = 0u;
    float MaxTorqueNm = 8000.0f;
    float RotationalInertia = 0.25f;
    float OverrunSlipOmega = 0.0f;
    float TransmittedTorqueNm = 0.0f;
    std::uint8_t IsOverrunning = 0u;
    std::uint8_t Reserved[3]{};
};

static_assert(std::is_standard_layout_v<PowerSourceComponent> && std::is_trivially_copyable_v<PowerSourceComponent>);
static_assert(std::is_standard_layout_v<ClutchComponent> && std::is_trivially_copyable_v<ClutchComponent>);
static_assert(std::is_standard_layout_v<GearboxComponent> && std::is_trivially_copyable_v<GearboxComponent>);
static_assert(std::is_standard_layout_v<DifferentialComponent> && std::is_trivially_copyable_v<DifferentialComponent>);
static_assert(std::is_standard_layout_v<DriveshaftComponent> && std::is_trivially_copyable_v<DriveshaftComponent>);
static_assert(std::is_standard_layout_v<MechanicalActuatorComponent> && std::is_trivially_copyable_v<MechanicalActuatorComponent>);
static_assert(std::is_standard_layout_v<FreewheelingClutchComponent> && std::is_trivially_copyable_v<FreewheelingClutchComponent>);

} // namespace KiteVehicle
