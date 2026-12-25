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

// Registers PowerSource, Clutch, Gearbox, Differential, Driveshaft, and MechanicalActuator
// via M65 ComponentSchemaDescPOD reflection and cached ComponentTypeHandle lookups.
bool RegisterPowertrainComponents(const Kite::SDK::RuntimeServices* runtime,
                                  const Kite::SDK::PhysicsService* physics,
                                  std::uint64_t owner) noexcept;

void UnregisterPowertrainState() noexcept;

Kite::SDK::ComponentTypeHandle GetPowerSourceHandle() noexcept;
Kite::SDK::ComponentTypeHandle GetClutchHandle() noexcept;
Kite::SDK::ComponentTypeHandle GetGearboxHandle() noexcept;
Kite::SDK::ComponentTypeHandle GetDifferentialHandle() noexcept;
Kite::SDK::ComponentTypeHandle GetDriveshaftHandle() noexcept;
Kite::SDK::ComponentTypeHandle GetMechanicalActuatorHandle() noexcept;
Kite::SDK::ComponentTypeHandle GetFreewheelingClutchHandle() noexcept;

// Newtonian equal-and-opposite hub anti-torque reaction applied to fuselage.
float ComputeRotorAntiTorqueReactionNm(float rotorAeroTorqueNm, float spinSign) noexcept;

// Evaluates actuator reaction drag torque and world output force/kW from shaft angular speed.
void EvaluateMechanicalActuator(const struct MechanicalActuatorComponent& act,
                                float shaftOmega,
                                float& outDragTorqueNm,
                                float& outThrustOrForce,
                                float& outGeneratedKw) noexcept;

} // namespace KiteVehicle
