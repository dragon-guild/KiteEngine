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

inline constexpr std::uint32_t kWheelBusSchemaVersion = 1u;
inline constexpr std::uint32_t kMaxWheelsPerAssembly = 32u;

inline constexpr const char* kWheelModuleTypeId = "kite.vehicle/WheelModule";
inline constexpr const char* kControlSeatTypeId = "kite.vehicle/ControlSeat";
inline constexpr const char* kResourceTankTypeId = "kite.vehicle/ResourceTank";

enum class SteeringMode : std::uint32_t {
    Ackermann = 0,
    MultiAxle = 1,
    SkidSteer = 2
};

enum class ResourceKind : std::uint32_t {
    Fuel = 0,
    ElectricCharge = 1
};

struct WheelModuleComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t DriveInputEntity = 0u;
    std::uint64_t AntiRollPartnerEntity = 0u;
    std::uint32_t AxleIndex = 0u;
    float LocalMountOffset[3] = { 0.85f, 0.0f, 1.4f };
    float LocalSuspensionAxis[3] = { 0.0f, -1.0f, 0.0f };
    float LocalWheelRightAxis[3] = { 1.0f, 0.0f, 0.0f };
    float Radius = 0.35f;
    float Width = 0.25f;
    float RestLength = 0.35f;
    float MinLength = 0.10f;
    float MaxLength = 0.45f;
    float SpringStiffness = 35000.0f;
    float BumpDamping = 3200.0f;
    float ReboundDamping = 4800.0f;
    float BumpStopStiffness = 120000.0f;
    float AntiRollStiffness = 6000.0f;
    float LongitudinalGrip = 1.05f;
    float LateralGrip = 1.0f;
    float RelaxationLength = 0.25f;
    float PeakSlipRatio = 0.12f;
    float PeakSlipAngleRad = 0.14f;
    float RollingResistance = 0.015f;
    float WheelInertia = 1.2f;
    float MaxBrakeTorque = 2500.0f;
    float HandbrakeTorque = 4000.0f;
    float MaxSteerAngleDeg = 35.0f;
    float SteerScale = 1.0f;
    float CurrentLength = 0.35f;
    float PrevLength = 0.35f;
    float CompressionVel = 0.0f;
    float NormalForceN = 0.0f;
    float SteerAngleRad = 0.0f;
    float AngularVelocity = 0.0f;
    float SpinAngleRad = 0.0f;
    float LongitudinalSlip = 0.0f;
    float LateralSlip = 0.0f;
    float RelaxedLongSlip = 0.0f;
    float RelaxedLatSlip = 0.0f;
    float LongitudinalForceN = 0.0f;
    float LateralForceN = 0.0f;
    float EffectiveGripMu = 1.0f;
    std::uint32_t HitSurfaceTagId = 0u;
    std::uint8_t UseSphereCast = 1u;
    std::uint8_t CanSteer = 0u;
    std::uint8_t IsDriven = 1u;
    std::uint8_t IsOnGround = 0u;
};

struct ControlSeatComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t DriverEntity = 0u;
    std::uint32_t SteeringMode = 0u; // SteeringMode
    float WheelbaseMeters = 2.8f;
    float TrackWidthMeters = 1.7f;
    float MaxSteerAngleDeg = 35.0f;
    float Throttle = 0.0f;
    float Brake = 0.0f;
    float Steer = 0.0f;
    float Handbrake = 0.0f;
    float Clutch = 1.0f;
    std::int32_t RequestedGear = 1;
    float Aux0 = 0.0f;
    float Aux1 = 0.0f;
    float Aux2 = 0.0f;
    float Aux3 = 0.0f;
    float Aux4 = 0.0f;
    float Aux5 = 0.0f;
    float Aux6 = 0.0f;
    float Aux7 = 0.0f;
    std::uint8_t IsOccupied = 0u;
    std::uint8_t Reserved[3]{};
};

struct ResourceTankComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint32_t ResourceKind = 0u; // ResourceKind
    float Capacity = 60.0f;
    float CurrentAmount = 60.0f;
    float MaxFlowRate = 20.0f;
    float MassPerUnitKg = 0.75f;
    std::uint8_t IsEmpty = 0u;
    std::uint8_t Reserved[3]{};
};

static_assert(std::is_standard_layout_v<WheelModuleComponent> && std::is_trivially_copyable_v<WheelModuleComponent>);
static_assert(std::is_standard_layout_v<ControlSeatComponent> && std::is_trivially_copyable_v<ControlSeatComponent>);
static_assert(std::is_standard_layout_v<ResourceTankComponent> && std::is_trivially_copyable_v<ResourceTankComponent>);

} // namespace KiteVehicle
