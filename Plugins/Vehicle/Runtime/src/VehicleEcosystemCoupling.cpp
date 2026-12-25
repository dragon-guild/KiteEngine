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

#include "KiteVehicle/VehicleEcosystemCoupling.hpp"

#include <algorithm>
#include <cmath>

namespace KiteVehicle {

VehicleAudioVfxParams EvaluateVehicleAudioVfxParams(std::uint64_t rootEntity,
                                                    float engineRpm,
                                                    float redlineRpm,
                                                    float throttle,
                                                    float maxWheelSlip,
                                                    float trackBeltSpeed,
                                                    float trackShoePitch,
                                                    bool isPivotTurning,
                                                    float impactImpulse) noexcept {
    VehicleAudioVfxParams p{};
    p.AssemblyRootEntity = rootEntity;
    const float safeRedline = std::max(1000.0f, std::isfinite(redlineRpm) ? redlineRpm : 7000.0f);
    const float rpmNorm = std::clamp((std::isfinite(engineRpm) ? engineRpm : 0.0f) / safeRedline, 0.0f, 1.2f);
    const float thr = std::clamp(std::isfinite(throttle) ? std::fabs(throttle) : 0.0f, 0.0f, 1.0f);

    p.EnginePitch = 0.5f + 1.5f * rpmNorm;
    p.EngineLoadGain = std::clamp(0.15f + 0.85f * thr, 0.0f, 1.0f);
    p.ExhaustSmokeRate = (rpmNorm * 8.0f + thr * 18.0f);
    p.TireSlipSquealGain = std::clamp((std::fabs(maxWheelSlip) - 0.15f) * 2.0f, 0.0f, 1.0f);
    p.DustMudEmissionRate = std::clamp(std::fabs(maxWheelSlip) * 24.0f + std::fabs(trackBeltSpeed) * 3.0f, 0.0f, 120.0f);

    const float pitch = std::max(0.05f, std::isfinite(trackShoePitch) ? trackShoePitch : 0.175f);
    p.TrackShoeClatterFreqHz = std::fabs(trackBeltSpeed) / pitch;
    p.TrackPivotSquealGain = isPivotTurning ? std::clamp(std::fabs(trackBeltSpeed) * 0.25f, 0.0f, 1.0f) : 0.0f;

    if (impactImpulse > 1500.0f) {
        p.SparkRate = std::clamp((impactImpulse - 1500.0f) * 0.01f, 0.0f, 80.0f);
        if (impactImpulse >= 15000.0f) p.ShearOneShot = 1u;
    }
    return p;
}

PontoonBuoyancyResult EvaluatePontoonBuoyancy(float pontoonWorldY,
                                              float pontoonHalfHeight,
                                              float pontoonVolumeM3,
                                              float waterSurfaceY,
                                              float fluidDensityKgM3,
                                              const float linearVelWorld[3]) noexcept {
    PontoonBuoyancyResult res{};
    const float hh = std::max(0.05f, pontoonHalfHeight);
    const float depth = waterSurfaceY - (pontoonWorldY - hh);
    if (depth <= 0.0f) return res;

    res.IsSubmerged = true;
    res.SubmergedFraction = std::clamp(depth / (2.0f * hh), 0.0f, 1.0f);
    const float rho = (std::isfinite(fluidDensityKgM3) && fluidDensityKgM3 > 0.0f) ? fluidDensityKgM3 : 1000.0f;
    const float vol = std::max(0.0f, pontoonVolumeM3) * res.SubmergedFraction;
    res.BuoyancyForceY = rho * 9.81f * vol;

    if (linearVelWorld) {
        const float dragCoeff = 0.5f * rho * res.SubmergedFraction * 0.45f;
        for (int i = 0; i < 3; ++i) {
            const float v = linearVelWorld[i];
            res.WaterDragForce[i] = -dragCoeff * v * std::fabs(v);
        }
    }
    return res;
}

bool EmitTerrainDeformRut(const Kite::SDK::PluginBusService* bus,
                          std::uint64_t owner,
                          std::uint64_t sceneId,
                          const double worldPosD[3],
                          const double prevWorldPosD[3],
                          float radiusMeters,
                          float normalForceN,
                          float slipRatio,
                          bool isTrackedPivot,
                          bool isMudSurface) noexcept {
    if (!bus || !bus->PublishPluginEvent || !worldPosD || !prevWorldPosD) return false;
    Kite::SDK::Contracts::TerrainDeformEventV1 ev{};
    ev.StructSize = sizeof(ev);
    ev.Version = Kite::SDK::Version;
    ev.SceneId = sceneId;
    ev.WorldPositionD[0] = worldPosD[0]; ev.WorldPositionD[1] = worldPosD[1]; ev.WorldPositionD[2] = worldPosD[2];
    ev.PrevWorldPositionD[0] = prevWorldPosD[0]; ev.PrevWorldPositionD[1] = prevWorldPosD[1]; ev.PrevWorldPositionD[2] = prevWorldPosD[2];
    ev.RadiusMeters = std::max(0.15f, radiusMeters);
    const float loadScale = std::clamp(normalForceN / 20000.0f, 0.05f, 1.5f);
    const float pivotMult = isTrackedPivot ? 2.2f : 1.0f;
    ev.DepthDeltaMeters = -std::clamp((0.02f + 0.06f * std::fabs(slipRatio)) * loadScale * pivotMult, 0.005f, 0.35f);
    ev.RimHeightMeters = std::fabs(ev.DepthDeltaMeters) * 0.35f;
    ev.ScorchOrMudFactor = isMudSurface ? 0.9f : 0.45f;
    ev.Kind = (isMudSurface || isTrackedPivot) ? 2u : 1u; // 1 = WheelTrack, 2 = MudSink
    return bus->PublishPluginEvent(bus->User, owner, sceneId,
                                   Kite::SDK::Contracts::kTerrainDeformEventTopic,
                                   &ev, sizeof(ev)) == Kite::SDK::PluginBusStatus::Ok;
}

bool EmitFoliageCrushStamps(const Kite::SDK::ProceduralGeometryService* procGeo,
                            std::uint64_t owner,
                            std::uint64_t sceneId,
                            const Kite::SDK::FoliageBendStampPOD* stamps,
                            std::uint32_t count) noexcept {
    if (!procGeo || !procGeo->SetFoliageInteractionStamps || !stamps || count == 0u) return false;
    return procGeo->SetFoliageInteractionStamps(procGeo->User, owner, sceneId, stamps, count) ==
           Kite::SDK::ProceduralGeometryStatus::Ok;
}

bool EmitWaterWakeStamps(const Kite::SDK::ProceduralGeometryService* procGeo,
                         std::uint64_t owner,
                         std::uint64_t sceneId,
                         const Kite::SDK::WaterWakeStampPOD* stamps,
                         std::uint32_t count) noexcept {
    if (!procGeo || !procGeo->SetWaterWakeStamps || !stamps || count == 0u) return false;
    return procGeo->SetWaterWakeStamps(procGeo->User, owner, sceneId, stamps, count) ==
           Kite::SDK::ProceduralGeometryStatus::Ok;
}

VehicleFlightAudioVfxParams EvaluateFlightAudioVfxParams(float rotorTipMach,
                                                         float rotorInflowMps,
                                                         float jetSpoolFraction,
                                                         float afterburnerActive,
                                                         float gLoad,
                                                         float airspeedMps,
                                                         float closingSpeedMps,
                                                         bool isStalling,
                                                         float heightAboveGroundMeters) noexcept {
    VehicleFlightAudioVfxParams p{};
    const float tipM = std::clamp(std::isfinite(rotorTipMach) ? rotorTipMach : 0.0f, 0.0f, 1.5f);
    const float inflow = std::max(0.0f, std::isfinite(rotorInflowMps) ? rotorInflowMps : 0.0f);
    const float spool = std::clamp(std::isfinite(jetSpoolFraction) ? jetSpoolFraction : 0.0f, 0.0f, 1.0f);
    const float speed = std::max(0.0f, std::isfinite(airspeedMps) ? airspeedMps : 0.0f);
    const float vClose = std::clamp(std::isfinite(closingSpeedMps) ? closingSpeedMps : 0.0f, -200.0f, 200.0f);

    p.BladeVortexSlapGain = std::clamp(tipM * 0.9f + inflow * 0.03f, 0.0f, 1.0f);
    p.DopplerPitchRatio = std::clamp(340.3f / std::max(100.0f, 340.3f - vClose), 0.5f, 2.0f);
    p.TurbineWhinePitch = 0.6f + 1.8f * spool;
    const float groundProximity = std::clamp(1.0f - (std::max(0.0f, heightAboveGroundMeters) / 25.0f), 0.0f, 1.0f);
    p.DustVortexRingRate = inflow * groundProximity * 4.5f;
    p.WingtipContrailStrength = std::clamp((speed - 35.0f) / 80.0f, 0.0f, 1.0f);
    p.HighGVaporStrength = std::clamp((std::fabs(gLoad) - 4.0f) / 4.0f, 0.0f, 1.0f);
    p.AfterburnerPlumeIntensity = (spool > 0.85f) ? std::clamp(afterburnerActive, 0.0f, 1.0f) : 0.0f;
    p.StallWarningHorn = isStalling ? 1u : 0u;
    return p;
}

bool EmitRotorDownwashCouplings(const Kite::SDK::ProceduralGeometryService* procGeo,
                                std::uint64_t owner,
                                std::uint64_t sceneId,
                                const double hubWorldPosD[3],
                                float rotorRadiusMeters,
                                float inducedInflowMps,
                                bool overWater,
                                std::uint32_t ringSamples) noexcept {
    if (!procGeo || !hubWorldPosD || inducedInflowMps <= 0.1f) return false;
    const std::uint32_t n = std::clamp(ringSamples, 1u, 8u);
    const float ringR = std::max(1.0f, rotorRadiusMeters * 0.85f);
    const float strength = std::clamp(inducedInflowMps / 15.0f, 0.1f, 1.0f);
    constexpr float kTwoPi = 6.28318530718f;

    Kite::SDK::FoliageBendStampPOD foliage[8]{};
    Kite::SDK::WaterWakeStampPOD wakes[8]{};
    for (std::uint32_t i = 0u; i < n; ++i) {
        const float ang = (kTwoPi * static_cast<float>(i)) / static_cast<float>(n);
        const float ox = std::cos(ang) * ringR;
        const float oz = std::sin(ang) * ringR;
        foliage[i].StructSize = sizeof(foliage[i]);
        foliage[i].Version = Kite::SDK::Version;
        foliage[i].Position[0] = static_cast<float>(hubWorldPosD[0]) + ox;
        foliage[i].Position[1] = static_cast<float>(hubWorldPosD[1]);
        foliage[i].Position[2] = static_cast<float>(hubWorldPosD[2]) + oz;
        foliage[i].Radius = std::max(1.0f, rotorRadiusMeters * 0.5f);
        foliage[i].Velocity[0] = std::cos(ang) * inducedInflowMps;
        foliage[i].Velocity[2] = std::sin(ang) * inducedInflowMps;
        foliage[i].Strength = strength;

        wakes[i].StructSize = sizeof(wakes[i]);
        wakes[i].Version = Kite::SDK::Version;
        wakes[i].WorldPositionD[0] = hubWorldPosD[0] + static_cast<double>(ox);
        wakes[i].WorldPositionD[1] = hubWorldPosD[1];
        wakes[i].WorldPositionD[2] = hubWorldPosD[2] + static_cast<double>(oz);
        wakes[i].RadiusMeters = std::max(1.0f, rotorRadiusMeters * 0.55f);
        wakes[i].VelocityXZ[0] = std::cos(ang) * inducedInflowMps;
        wakes[i].VelocityXZ[1] = std::sin(ang) * inducedInflowMps;
        wakes[i].Strength = strength;
        wakes[i].TurbidityDeposit = strength * 0.35f;
    }

    const bool foliageOk = EmitFoliageCrushStamps(procGeo, owner, sceneId, foliage, n);
    if (overWater) {
        return EmitWaterWakeStamps(procGeo, owner, sceneId, wakes, n) || foliageOk;
    }
    return foliageOk;
}

SeaplaneFloatHydroResult EvaluateSeaplaneFloatHydrodynamics(float floatWorldY,
                                                            float floatHalfHeight,
                                                            float floatVolumeM3,
                                                            float floatBeamMeters,
                                                            float stepPlaningSpeedMps,
                                                            float waterSurfaceY,
                                                            float fluidDensityKgM3,
                                                            const float linearVelWorld[3]) noexcept {
    SeaplaneFloatHydroResult out{};
    out.Buoyancy = EvaluatePontoonBuoyancy(floatWorldY, floatHalfHeight, floatVolumeM3,
                                           waterSurfaceY, fluidDensityKgM3, linearVelWorld);
    if (!out.Buoyancy.IsSubmerged || !linearVelWorld) return out;
    const float hSpeed = std::sqrt(linearVelWorld[0] * linearVelWorld[0] + linearVelWorld[2] * linearVelWorld[2]);
    const float stepSpd = std::max(2.0f, stepPlaningSpeedMps);
    out.PlaningFactor = std::clamp((hSpeed - 0.35f * stepSpd) / (0.65f * stepSpd), 0.0f, 1.0f);
    const float rho = (std::isfinite(fluidDensityKgM3) && fluidDensityKgM3 > 0.0f) ? fluidDensityKgM3 : 1000.0f;
    const float beam = std::max(0.2f, floatBeamMeters);
    // Hydrodynamic step-planing lift climbs onto the float step and lowers water drag for takeoff.
    out.PlaningLiftN = 0.5f * rho * hSpeed * hSpeed * (beam * beam * 0.18f) * out.PlaningFactor;
    const float dragRelief = 1.0f - 0.55f * out.PlaningFactor;
    out.Buoyancy.WaterDragForce[0] *= dragRelief;
    out.Buoyancy.WaterDragForce[2] *= dragRelief;
    return out;
}

} // namespace KiteVehicle
