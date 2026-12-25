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
#include "KiteVehicle/VehicleTrackSolver.hpp"
#include <Kite/SDK/ProceduralGeometry.hpp>
#include <cstdint>

namespace KiteVehicle {

inline constexpr std::uint32_t kMaxTrackHullPoints = 64u;

struct TrackHullPoint2D {
    float Y = 0.0f;
    float Z = 0.0f;
};

struct TrackHull2DResult {
    std::uint32_t PointCount = 0u;
    float TightPerimeter = 0.0f;
    float UpperReturnLength = 0.0f;
    TrackHullPoint2D Points[kMaxTrackHullPoints]{};
};

// Zero-alloc O(N) 2D outer circle-to-circle bitangent + mid-span obstacle apex closed hull
// in the local track plane (Y, Z).
TrackHull2DResult SolveTrackHull2D(const TrackBeltModuleComponent& track,
                                   const float wheelDeflections[kMaxTrackRoadWheels],
                                   const TrackMidSpanApex midSpanApexes[kMaxTrackRoadWheels]) noexcept;

// Computes belt slack deltaL = max(0, BeltTotalLength - tightPerimeter) and advances the
// damped vertical-jerk spring oscillator for realistic upper-run catenary sag.
void UpdateTrackCatenarySag(TrackBeltModuleComponent& track,
                            float tightPerimeter,
                            float verticalAccelJerk,
                            float dt) noexcept;

// Opens track hull into a ground-draped ribbon and zeroes traction on high-impulse impact.
bool HandleTrackDetrackImpact(TrackBeltModuleComponent& track, float impactImpulse) noexcept;
void RepairTrackBelt(TrackBeltModuleComponent& track) noexcept;

// Advances arc-length phase s(t) and outputs 32..128 chord-oriented 64-byte FoliageInstancePOD
// transforms ready for ProceduralGeometryService::UpsertInstancedBatch (zero heap allocs).
void GenerateTrackShoeInstances(TrackBeltModuleComponent& track,
                                const TrackHull2DResult& hull,
                                const Kite::SDK::Transform& assemblyWorld,
                                float dt,
                                Kite::SDK::FoliageInstancePOD* outInstances,
                                std::uint32_t maxInstances,
                                std::uint32_t& outInstanceCount) noexcept;

} // namespace KiteVehicle
