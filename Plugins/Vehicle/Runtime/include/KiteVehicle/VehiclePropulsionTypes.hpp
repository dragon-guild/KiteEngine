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

inline constexpr const char* kAeroPropellerModuleTypeId = "kite.vehicle/AeroPropellerModule";
inline constexpr const char* kJetTurbineModuleTypeId = "kite.vehicle/JetTurbineModule";
inline constexpr const char* kFlightControlComputerTypeId = "kite.vehicle/FlightControlComputer";
inline constexpr std::uint32_t kPropulsionSchemaVersion = 1u;
inline constexpr std::int32_t kPropulsionPhaseExecutionOrder = 109;

enum class PropellerPitchMode : std::uint32_t {
    FixedPitch = 0,
    ConstantSpeedGovernor = 1,
    Feather = 2,
    ReverseBeta = 3
};

enum class JetEngineKind : std::uint32_t {
    Turbojet = 0,
    Turbofan = 1,
    AfterburningTurbofan = 2
};

enum class FlightControlMode : std::uint32_t {
    RawMechanical = 0,
    RateDampingSAS = 1,
    AttitudeAndHoverHold = 2
};

enum class AeroFidelityTier : std::uint32_t {
    Full = 0,
    Near = 1,
    Far = 2
};

struct AeroPropellerModuleComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t DriveInputEntity = 0u;
    std::uint32_t PitchMode = static_cast<std::uint32_t>(PropellerPitchMode::ConstantSpeedGovernor);
    std::uint32_t BladeCount = 3u;
    float RadiusMeters = 1.05f;
    float BladePitchDeg = 22.0f;
    float TargetRpm = 2400.0f;
    float CurrentRpm = 0.0f;
    float Efficiency = 0.82f;
    float LocalOffset[3]{};
    float LocalRotation[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
    float LastThrustN = 0.0f;
    float LastPropwashMps = 0.0f;
    float LastShaftLoadTorqueNm = 0.0f;
};
static_assert(std::is_standard_layout_v<AeroPropellerModuleComponent> &&
              std::is_trivially_copyable_v<AeroPropellerModuleComponent>);

struct JetTurbineModuleComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t FuelTankEntity = 0u;
    std::uint32_t Kind = static_cast<std::uint32_t>(JetEngineKind::Turbofan);
    float MaxDryThrustN = 32000.0f;
    float AfterburnerThrustMultiplier = 1.55f;
    float SpoolUpTimeSec = 1.8f;
    float SpoolDownTimeSec = 2.4f;
    float DryFuelBurnRate = 0.65f;
    float AfterburnerFuelMultiplier = 3.2f;
    float MaxGimbalDeg = 15.0f;
    float ThrottleInput = 0.0f;
    float AfterburnerActive = 0.0f;
    float GimbalPitchDeg = 0.0f;
    float GimbalYawDeg = 0.0f;
    float SpoolFraction = 0.0f;          // [0..1]
    float LastThrustN = 0.0f;
    float LastFuelDemand = 0.0f;
    float LocalOffset[3]{};
    float LocalRotation[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
    std::uint8_t IsRunning = 1u;
    std::uint8_t Reserved[3]{};
};
static_assert(std::is_standard_layout_v<JetTurbineModuleComponent> &&
              std::is_trivially_copyable_v<JetTurbineModuleComponent>);

struct FlightControlComputerComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint32_t Mode = static_cast<std::uint32_t>(FlightControlMode::RateDampingSAS);
    std::uint32_t FidelityTier = static_cast<std::uint32_t>(AeroFidelityTier::Full);
    float RateKp = 1.8f;
    float RateKd = 0.12f;
    float AttitudeKp = 2.6f;
    float AltitudeKp = 1.5f;
    float AltitudeKd = 0.8f;
    float TargetPitchRad = 0.0f;
    float TargetRollRad = 0.0f;
    float TargetAltitudeMeters = 0.0f;
    float OutPitchCmd = 0.0f;
    float OutRollCmd = 0.0f;
    float OutYawCmd = 0.0f;
    float OutCollectiveCmd = 0.5f;
};
static_assert(std::is_standard_layout_v<FlightControlComputerComponent> &&
              std::is_trivially_copyable_v<FlightControlComputerComponent>);

} // namespace KiteVehicle
