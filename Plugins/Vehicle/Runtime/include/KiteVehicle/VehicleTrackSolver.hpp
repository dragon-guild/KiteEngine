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

#include "KiteVehicle/VehicleTrackTypes.hpp"
#include <Kite/SDK/Physics.hpp>
#include <cstdint>

namespace KiteVehicle {

struct TrackHitSample {
    bool HasHit = false;
    float Distance = 0.0f;
    float LocalPointY = 0.0f;
    float LocalPointZ = 0.0f;
    float NormalY = 1.0f;
    float NormalZ = 0.0f;
    std::uint32_t SurfaceTagId = 0u;
};

struct TrackMidSpanApex {
    bool Active = false;
    float LocalY = 0.0f;
    float LocalZ = 0.0f;
    float Deflection = 0.0f;
};

// Double-differential CrossDriveGearbox mixing:
//   omega_L = omega_drive + omega_steer
//   omega_R = omega_drive - omega_steer
// Neutral gear (CurrentGear == 0) enables true in-place pivot turns (omega_L == -omega_R).
void EvaluateCrossDriveMixing(CrossDriveGearboxComponent& gb,
                              float driveOmega,
                              float steerInput) noexcept;

// Computes road-wheel center Z coordinate along track run (index 0 = front/idler side).
float GetTrackRoadWheelLocalZ(const TrackBeltModuleComponent& track, std::uint32_t index) noexcept;

// Populates caller-provided fixed arrays with road-wheel vertical casts, inter-wheel mid-span sweeps,
// and front/rear approach sweeps (zero heap allocations).
// Layout: [0..N-1] road wheels, [N..2N-2] mid-spans, [2N-1] front approach (idler->wheel[0]), [2N] rear approach.
std::uint32_t BuildTrackCastRequests(const TrackBeltModuleComponent& track,
                                     const Kite::SDK::Transform& assemblyWorld,
                                     Kite::SDK::EntityRef assemblyRef,
                                     Kite::SDK::WheelCastRequestPOD* outRequests,
                                     std::uint32_t maxRequests) noexcept;

// Solves multi-span tracked ground contact: road-wheel suspension, mid-span belt-tension load sharing,
// front approach vertical step climbing, low ground-pressure footprint, and anisotropic grouser traction.
void SolveTrackedGroundContact(TrackBeltModuleComponent& track,
                               const TrackHitSample* roadHits,
                               const TrackHitSample* midSpanHits,
                               const TrackHitSample& frontApproachHit,
                               const float bodyLinVelLocal[3],
                               const float bodyAngVelLocal[3],
                               float driveTorqueNm,
                               float brakeTorqueNm,
                               float gripScale,
                               float dt,
                               float outWheelDeflections[kMaxTrackRoadWheels],
                               TrackMidSpanApex outMidSpanApexes[kMaxTrackRoadWheels],
                               float outTotalForceLocal[3],
                               float outTotalTorqueLocal[3]) noexcept;

} // namespace KiteVehicle
