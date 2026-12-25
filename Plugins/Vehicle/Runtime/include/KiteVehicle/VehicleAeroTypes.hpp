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

inline constexpr const char* kAeroWingModuleTypeId = "kite.vehicle/AeroWingModule";
inline constexpr const char* kControlSurfaceModuleTypeId = "kite.vehicle/ControlSurfaceModule";
inline constexpr const char* kLandingGearModuleTypeId = "kite.vehicle/LandingGearModule";
inline constexpr std::uint32_t kAeroSchemaVersion = 1u;
inline constexpr std::int32_t kAeroPhaseExecutionOrder = 105;

enum class AirfoilPresetKind : std::uint32_t {
    NACA_0012 = 0,
    NACA_2412 = 1,
    Clark_Y = 2,
    Delta_Supersonic = 3,
    Rotor_NACA_23012 = 4
};

enum class ControlSurfaceKind : std::uint32_t {
    Aileron = 0,
    Elevator = 1,
    Rudder = 2,
    Flap = 3,
    Spoiler = 4,
    Elevon = 5,
    VTail = 6
};

enum class LandingGearKind : std::uint32_t {
    Wheeled = 0,
    Skid = 1,
    SeaplaneFloat = 2
};

struct IsaAtmosphereState {
    float DensityKgM3 = 1.225f;
    float SpeedOfSoundMps = 340.294f;
    float TemperatureK = 288.15f;
    float PressurePa = 101325.0f;
};

struct AeroWingModuleComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint32_t AirfoilPreset = static_cast<std::uint32_t>(AirfoilPresetKind::NACA_2412);
    std::uint32_t StripCount = 4u;        // [2..8] spanwise strips
    float SpanMeters = 5.0f;              // Panel span along local X
    float RootChordMeters = 1.6f;
    float TipChordMeters = 1.1f;
    float IncidenceDeg = 2.0f;
    float DihedralDeg = 0.0f;
    float OswaldEfficiency = 0.80f;
    float BreakImpulseThreshold = 45000.0f; // Max bending force (N) before G-load wing rip
    float LocalOffset[3]{};               // Panel center offset from assembly root
    float LocalRotation[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
    float ControlDeflectionRad = 0.0f;    // Active flap/aileron/elevator deflection
    float PropwashVelocityMps = 0.0f;     // Axial slipstream boost from upstream propeller
    float HeightAboveGroundMeters = 100.0f;
    float LastLiftN = 0.0f;
    float LastDragN = 0.0f;
    float LastMaxAoADeg = 0.0f;
    std::uint8_t IsStalling = 0u;
    std::uint8_t IsSheared = 0u;
    std::uint8_t EnableGroundEffect = 1u;
    std::uint8_t Reserved = 0u;
    char AirfoilAssetPath[128]{};
};
static_assert(std::is_standard_layout_v<AeroWingModuleComponent> &&
              std::is_trivially_copyable_v<AeroWingModuleComponent>);

struct ControlSurfaceModuleComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t TargetWingEntity = 0u;
    std::uint32_t Kind = static_cast<std::uint32_t>(ControlSurfaceKind::Aileron);
    float MaxDeflectionDeg = 25.0f;
    float AuthoritySign = 1.0f;
    float TrimOffset = 0.0f;
    float CurrentDeflectionRad = 0.0f;
    std::uint8_t InvertInput = 0u;
    std::uint8_t Reserved[3]{};
};
static_assert(std::is_standard_layout_v<ControlSurfaceModuleComponent> &&
              std::is_trivially_copyable_v<ControlSurfaceModuleComponent>);

struct LandingGearModuleComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint32_t Kind = static_cast<std::uint32_t>(LandingGearKind::Wheeled);
    std::uint8_t Retractable = 0u;
    std::uint8_t IsRetracted = 0u;
    std::uint8_t OnSurface = 0u;
    std::uint8_t Reserved = 0u;
    float FloatVolumeM3 = 1.2f;
    float FloatHalfHeight = 0.35f;
    float FloatBeamMeters = 0.65f;
    float StepPlaningSpeedMps = 8.0f;
    float DeployedDragCoeff = 0.045f;
    float LocalOffset[3]{};
};
static_assert(std::is_standard_layout_v<LandingGearModuleComponent> &&
              std::is_trivially_copyable_v<LandingGearModuleComponent>);

} // namespace KiteVehicle
