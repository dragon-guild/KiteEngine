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

#include "KiteVehicle/VehicleWheelTypes.hpp"
#include <cstdint>

namespace KiteVehicle {

// Scales base tire grip from surface tag ID and M62 Weather wetness/snow coverage.
float ComputeSurfaceAndWeatherGrip(float baseMu,
                                   std::uint32_t surfaceTagId,
                                   float wetness,
                                   float snowCoverage) noexcept;

// Evaluates spring + asymmetric bump/rebound damper + bump-stop + anti-roll bar force (>= 0 N).
float EvaluateSuspensionForce(WheelModuleComponent& wheel,
                              float hitDistance,
                              bool hasHit,
                              float partnerCompressionDelta,
                              float dt) noexcept;

// Returns true when wheel at full bump does not intersect the parent chassis inner box.
bool ValidateWheelChassisClearance(const float localMountOffset[3],
                                   const float localSuspAxis[3],
                                   float minLength,
                                   float radius,
                                   const float chassisHalfExtents[3]) noexcept;

// Combined-slip Brush/Pacejka-lite tire friction ellipse with low-speed relaxation length
// and static-stiction hill-hold clamp (zero creep on slopes with brakes applied).
void EvaluateCombinedSlipTire(WheelModuleComponent& wheel,
                              float normalForceN,
                              float contactVelLong,
                              float contactVelLat,
                              float driveTorqueNm,
                              float brakeTorqueNm,
                              float gripMu,
                              float dt,
                              float& outLongForce,
                              float& outLatForce) noexcept;

// CoM-relative Ackermann and multi-axle counter-steering angle calculation (radians).
float ComputeAckermannSteerAngle(float steerInput,
                                 float maxSteerRad,
                                 float wheelLocalX,
                                 float wheelLocalZ,
                                 float comLocalZ,
                                 float wheelbase,
                                 float trackWidth,
                                 SteeringMode mode) noexcept;

} // namespace KiteVehicle
