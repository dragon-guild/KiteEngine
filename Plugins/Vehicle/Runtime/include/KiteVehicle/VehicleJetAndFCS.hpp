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

#include "KiteVehicle/VehiclePropulsionTypes.hpp"
#include <Kite/PluginSDK.hpp>
#include <cstdint>

namespace KiteVehicle {

struct PropellerEvalResult {
    float ThrustN = 0.0f;
    float PropwashMps = 0.0f;
    float ShaftLoadTorqueNm = 0.0f;
    float UpdatedPitchDeg = 0.0f;
};

struct JetEvalResult {
    float ThrustN = 0.0f;
    float WorldForce[3]{};
    float FuelDemand = 0.0f;
    float UpdatedSpool = 0.0f;
};

struct MultirotorMixerInput {
    float RotorPosLocal[3]{};
    float SpinSign = 1.0f; // +1 CCW, -1 CW
};

// Pure zero-alloc variable-pitch / constant-speed propeller evaluation.
PropellerEvalResult EvaluateAeroPropeller(AeroPropellerModuleComponent& prop,
                                          float forwardAirspeedMps,
                                          float altitudeMeters,
                                          float dt) noexcept;

// Pure zero-alloc spool-lag jet turbine evaluation with ISA/Mach lapse & thrust vectoring.
JetEvalResult EvaluateJetTurbine(JetTurbineModuleComponent& jet,
                                 const float bodyWorldRotWxyz[4],
                                 float forwardAirspeedMps,
                                 float altitudeMeters,
                                 float dt) noexcept;

// Computes SAS / AttitudeAndHoverHold control commands.
void StepFlightControlComputer(FlightControlComputerComponent& fcs,
                               float pitchRad,
                               float rollRad,
                               float altitudeMeters,
                               const float angularVelLocal[3],
                               float verticalVelMps,
                               float pilotPitch,
                               float pilotRoll,
                               float pilotYaw,
                               float pilotCollective) noexcept;

// CoM-aware N-rotor mixer (up to 16 rotors, zero heap allocations).
// Solves per-rotor throttle commands [0..1] compensating arbitrary CoM offsets.
void ComputeMultirotorMixer(const MultirotorMixerInput* rotors,
                            std::uint32_t rotorCount,
                            const float comLocal[3],
                            float baseCollective,
                            float pitchCmd,
                            float rollCmd,
                            float yawCmd,
                            float* outThrottles) noexcept;

// Resolves effective strip count for wing aero based on M22 AeroFidelityTier LOD.
std::uint32_t ResolveAeroStripCountForTier(std::uint32_t requested, AeroFidelityTier tier) noexcept;

bool RegisterPropulsionAndFcsComponents(const Kite::SDK::RuntimeServices* runtime,
                                        const Kite::SDK::PhysicsService* physics,
                                        std::uint64_t owner) noexcept;

void UnregisterPropulsionAndFcsState() noexcept;

Kite::SDK::ComponentTypeHandle GetAeroPropellerModuleHandle() noexcept;
Kite::SDK::ComponentTypeHandle GetJetTurbineModuleHandle() noexcept;
Kite::SDK::ComponentTypeHandle GetFlightControlComputerHandle() noexcept;

} // namespace KiteVehicle
