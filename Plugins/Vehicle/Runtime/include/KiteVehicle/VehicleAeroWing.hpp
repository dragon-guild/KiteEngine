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

#include "KiteVehicle/VehicleAeroTypes.hpp"
#include <Kite/PluginSDK.hpp>
#include <cstdint>

namespace KiteVehicle {

inline constexpr std::uint32_t kMaxWingStrips = 8u;

struct WingStripForceResult {
    float WorldForce[3]{};
    float WorldPosition[3]{};
    float AlphaDeg = 0.0f;
    float LiftN = 0.0f;
    float DragN = 0.0f;
    float MomentNm = 0.0f;
    std::uint8_t IsStalling = 0u;
    std::uint8_t Reserved[3]{};
};

struct WingPanelEvalResult {
    std::uint32_t StripCount = 0u;
    WingStripForceResult Strips[kMaxWingStrips]{};
    float TotalForce[3]{};
    float TotalTorqueAboutCoM[3]{};
    float TotalLiftN = 0.0f;
    float TotalDragN = 0.0f;
    float MaxAoADeg = 0.0f;
    float BendingForceN = 0.0f;
    std::uint8_t IsStalling = 0u;
    std::uint8_t ExceededBreakLoad = 0u;
    std::uint8_t Reserved[2]{};
};

// Pure zero-alloc ISA atmosphere evaluation (troposphere + stratosphere).
IsaAtmosphereState EvaluateIsaAtmosphere(float altitudeMeters) noexcept;

// Pure zero-alloc 360-deg polar evaluation for the 5 canonical airfoils.
void SampleAirfoilPolarPreset(AirfoilPresetKind preset,
                              float alphaDeg,
                              float mach,
                              float flapRad,
                              float& outCl,
                              float& outCd,
                              float& outCm) noexcept;

// Computes finite-span strip forces using quarter-chord CoP, rotational damping (omega x r),
// batched wind sampling (optional), induced drag, Ground Effect, Propwash, and G-load rip check.
WingPanelEvalResult EvaluateWingStrips(const AeroWingModuleComponent& wing,
                                       const float bodyWorldPos[3],
                                       const float bodyWorldRotWxyz[4],
                                       const float bodyLinearVelWorld[3],
                                       const float bodyAngularVelWorld[3],
                                       const float comLocalOffset[3],
                                       float altitudeMeters,
                                       const Kite::SDK::EnvironmentService* envSvc,
                                       std::uint64_t owner,
                                       std::uint64_t sceneId) noexcept;

// Registers AeroWingModule, ControlSurfaceModule, and LandingGearModule with M65 reflection.
bool RegisterAeroWingComponents(const Kite::SDK::RuntimeServices* runtime,
                                const Kite::SDK::PhysicsService* physics,
                                const Kite::SDK::EnvironmentService* envSvc,
                                std::uint64_t owner) noexcept;

void UnregisterAeroWingState() noexcept;

Kite::SDK::ComponentTypeHandle GetAeroWingModuleHandle() noexcept;
Kite::SDK::ComponentTypeHandle GetControlSurfaceModuleHandle() noexcept;
Kite::SDK::ComponentTypeHandle GetLandingGearModuleHandle() noexcept;

} // namespace KiteVehicle
