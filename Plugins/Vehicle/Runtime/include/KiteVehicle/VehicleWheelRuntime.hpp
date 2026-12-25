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

#include <Kite/PluginSDK.hpp>
#include <cstdint>

namespace KiteVehicle {

// Registers WheelModule, ControlSeat, and ResourceTank via M65 POD reflection.
// Optional PluginBusService enables M62 WeatherStateInterfaceV1 wetness/snow grip coupling.
bool RegisterWheelAndBusComponents(const Kite::SDK::RuntimeServices* runtime,
                                   const Kite::SDK::PhysicsService* physics,
                                   const Kite::SDK::PluginBusService* bus,
                                   std::uint64_t owner) noexcept;

void UnregisterWheelAndBusState() noexcept;

Kite::SDK::ComponentTypeHandle GetWheelModuleHandle() noexcept;
Kite::SDK::ComponentTypeHandle GetControlSeatHandle() noexcept;
Kite::SDK::ComponentTypeHandle GetResourceTankHandle() noexcept;

// Zero-alloc direct batch stepper for an array of wheel assemblies (used by benchmarks and unit tests).
void StepWheelAssemblyDirect(struct WheelModuleComponent* wheels,
                             std::uint32_t wheelCount,
                             const float* hitDistances,
                             const std::uint8_t* hasHits,
                             const std::uint32_t* surfaceTags,
                             const float* contactVelLong,
                             const float* contactVelLat,
                             const float* driveTorques,
                             const float* brakeTorques,
                             float wetness,
                             float snowCoverage,
                             float dt,
                             float* outSuspForces,
                             float* outLongForces,
                             float* outLatForces) noexcept;

} // namespace KiteVehicle
