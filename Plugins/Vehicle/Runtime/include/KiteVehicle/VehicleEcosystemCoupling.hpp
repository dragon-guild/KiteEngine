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

#include <Kite/Contracts/WorldPluginContracts.hpp>
#include <Kite/PluginSDK.hpp>
#include <cstdint>

namespace KiteVehicle {

inline constexpr const char* kVehicleAudioVfxTelemetryTopic = "world.vehicle.audio_vfx";

struct VehicleAudioVfxParams {
    std::uint32_t StructSize = sizeof(VehicleAudioVfxParams);
    std::uint32_t Version = Kite::SDK::Version;
    std::uint64_t AssemblyRootEntity = 0u;
    float EnginePitch = 1.0f;
    float EngineLoadGain = 0.0f;
    float ExhaustSmokeRate = 0.0f;
    float DustMudEmissionRate = 0.0f;
    float SparkRate = 0.0f;
    float TireSlipSquealGain = 0.0f;
    float TrackShoeClatterFreqHz = 0.0f; // f_shoe = |v_track| / pitch
    float TrackPivotSquealGain = 0.0f;
    std::uint8_t ShiftOneShot = 0u;
    std::uint8_t ShearOneShot = 0u;
    std::uint8_t Reserved[2]{};
};
static_assert(std::is_standard_layout_v<VehicleAudioVfxParams> && std::is_trivially_copyable_v<VehicleAudioVfxParams>);

struct PontoonBuoyancyResult {
    float SubmergedFraction = 0.0f;
    float BuoyancyForceY = 0.0f;
    float WaterDragForce[3]{};
    bool IsSubmerged = false;
};

// Pure zero-alloc M61 Audio + M39 VFX parameter synthesis.
VehicleAudioVfxParams EvaluateVehicleAudioVfxParams(std::uint64_t rootEntity,
                                                    float engineRpm,
                                                    float redlineRpm,
                                                    float throttle,
                                                    float maxWheelSlip,
                                                    float trackBeltSpeed,
                                                    float trackShoePitch,
                                                    bool isPivotTurning,
                                                    float impactImpulse) noexcept;

// Pure zero-alloc M48 Archimedean pontoon buoyancy + hydrodynamic drag.
PontoonBuoyancyResult EvaluatePontoonBuoyancy(float pontoonWorldY,
                                              float pontoonHalfHeight,
                                              float pontoonVolumeM3,
                                              float waterSurfaceY,
                                              float fluidDensityKgM3,
                                              const float linearVelWorld[3]) noexcept;

// Publishes M49 TerrainDeformEventV1 (WheelTrack / MudSink / pivot trench) on PluginBus.
bool EmitTerrainDeformRut(const Kite::SDK::PluginBusService* bus,
                          std::uint64_t owner,
                          std::uint64_t sceneId,
                          const double worldPosD[3],
                          const double prevWorldPosD[3],
                          float radiusMeters,
                          float normalForceN,
                          float slipRatio,
                          bool isTrackedPivot,
                          bool isMudSurface) noexcept;

// Submits M45 FoliageBendStampPOD footprints via ProceduralGeometryService.
bool EmitFoliageCrushStamps(const Kite::SDK::ProceduralGeometryService* procGeo,
                            std::uint64_t owner,
                            std::uint64_t sceneId,
                            const Kite::SDK::FoliageBendStampPOD* stamps,
                            std::uint32_t count) noexcept;

// Submits M48 WaterWakeStampPOD wake stamps via ProceduralGeometryService.
bool EmitWaterWakeStamps(const Kite::SDK::ProceduralGeometryService* procGeo,
                         std::uint64_t owner,
                         std::uint64_t sceneId,
                         const Kite::SDK::WaterWakeStampPOD* stamps,
                         std::uint32_t count) noexcept;

struct VehicleFlightAudioVfxParams {
    float BladeVortexSlapGain = 0.0f;
    float DopplerPitchRatio = 1.0f;
    float TurbineWhinePitch = 1.0f;
    float DustVortexRingRate = 0.0f;
    float WingtipContrailStrength = 0.0f;
    float HighGVaporStrength = 0.0f;
    float AfterburnerPlumeIntensity = 0.0f;
    std::uint8_t StallWarningHorn = 0u;
    std::uint8_t Reserved[3]{};
};

struct SeaplaneFloatHydroResult {
    PontoonBuoyancyResult Buoyancy{};
    float PlaningLiftN = 0.0f;
    float PlaningFactor = 0.0f; // [0=displacement, 1=fully on step]
};

VehicleFlightAudioVfxParams EvaluateFlightAudioVfxParams(float rotorTipMach,
                                                         float rotorInflowMps,
                                                         float jetSpoolFraction,
                                                         float afterburnerActive,
                                                         float gLoad,
                                                         float airspeedMps,
                                                         float closingSpeedMps,
                                                         bool isStalling,
                                                         float heightAboveGroundMeters) noexcept;

bool EmitRotorDownwashCouplings(const Kite::SDK::ProceduralGeometryService* procGeo,
                                std::uint64_t owner,
                                std::uint64_t sceneId,
                                const double hubWorldPosD[3],
                                float rotorRadiusMeters,
                                float inducedInflowMps,
                                bool overWater,
                                std::uint32_t ringSamples = 4u) noexcept;

SeaplaneFloatHydroResult EvaluateSeaplaneFloatHydrodynamics(float floatWorldY,
                                                            float floatHalfHeight,
                                                            float floatVolumeM3,
                                                            float floatBeamMeters,
                                                            float stepPlaningSpeedMps,
                                                            float waterSurfaceY,
                                                            float fluidDensityKgM3,
                                                            const float linearVelWorld[3]) noexcept;

} // namespace KiteVehicle
