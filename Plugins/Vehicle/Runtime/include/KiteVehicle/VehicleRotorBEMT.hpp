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

#include "KiteVehicle/VehicleRotorTypes.hpp"
#include <Kite/PluginSDK.hpp>
#include <cstdint>

namespace KiteVehicle {

struct RotorBemtEvalResult {
    float WorldForce[3]{};
    float WorldHubPos[3]{};
    float HubMomentWorld[3]{};        // Cyclic flapping/control moment + anti-torque reaction
    float ThrustN = 0.0f;
    float AerodynamicTorqueNm = 0.0f; // Positive resists rotor spin; negative = autorotative windmilling
    float ReactionTorqueNm = 0.0f;    // Equal-and-opposite shaft reaction on hull
    float InducedInflowMps = 0.0f;
    float ConingAngleDeg = 0.0f;
    float FlappingPitchDeg = 0.0f;
    float FlappingRollDeg = 0.0f;
    float BlurredDiskBlend = 0.0f;
    std::uint8_t InVortexRingState = 0u;
    std::uint8_t InGroundEffect = 0u;
    std::uint8_t RetreatingBladeStall = 0u;
    std::uint8_t Reserved = 0u;
};

// Crossfade blend [0=articulated 3D blades, 1=motion-blurred rotor disk proxy] around 150-250 RPM.
float ComputeRotorVisualBlend(float rpm) noexcept;

// Pure zero-alloc azimuthal x radial BEMT solver with Glauert inflow, ETL, VRS,
// retreating blade stall, ground cushion, tip-path-plane flapping/coning, and autorotation.
RotorBemtEvalResult EvaluateRotorBemt(const RotorDiskModuleComponent& rotor,
                                      const float bodyWorldPos[3],
                                      const float bodyWorldRotWxyz[4],
                                      const float bodyLinearVelWorld[3],
                                      const float bodyAngularVelWorld[3],
                                      float altitudeMeters,
                                      const Kite::SDK::EnvironmentService* envSvc,
                                      std::uint64_t owner,
                                      std::uint64_t sceneId) noexcept;

// Steps rotor rotational speed with optional freewheeling aerodynamic torque integration.
void StepRotorDynamics(RotorDiskModuleComponent& rotor,
                       float shaftDriveTorqueNm,
                       bool freewheelEngaged,
                       float dt,
                       const RotorBemtEvalResult& bemt) noexcept;

// Submits the motion-blurred rotor disk proxy via ProceduralGeometryService.
bool SubmitRotorDiskProxyBatch(const Kite::SDK::ProceduralGeometryService* procGeo,
                               std::uint64_t owner,
                               std::uint64_t sceneId,
                               RotorDiskModuleComponent& rotor,
                               const Kite::SDK::Transform& bodyTransform) noexcept;

bool RegisterRotorComponents(const Kite::SDK::RuntimeServices* runtime,
                             const Kite::SDK::PhysicsService* physics,
                             const Kite::SDK::EnvironmentService* envSvc,
                             const Kite::SDK::ProceduralGeometryService* procGeo,
                             std::uint64_t owner) noexcept;

void UnregisterRotorState() noexcept;

Kite::SDK::ComponentTypeHandle GetRotorDiskModuleHandle() noexcept;

} // namespace KiteVehicle
