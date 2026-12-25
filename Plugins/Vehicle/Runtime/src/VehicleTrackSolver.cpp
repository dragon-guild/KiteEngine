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

#include "KiteVehicle/VehicleTrackSolver.hpp"

#include <algorithm>
#include <cmath>

namespace KiteVehicle {
namespace {

void RotateVec(const float q[4], const float v[3], float out[3]) noexcept {
    const float w = q[0], x = q[1], y = q[2], z = q[3];
    const float tx = 2.0f * (y * v[2] - z * v[1]);
    const float ty = 2.0f * (z * v[0] - x * v[2]);
    const float tz = 2.0f * (x * v[1] - y * v[0]);
    out[0] = v[0] + w * tx + (y * tz - z * ty);
    out[1] = v[1] + w * ty + (z * tx - x * tz);
    out[2] = v[2] + w * tz + (x * ty - y * tx);
}

Kite::SDK::WheelCastRequestPOD MakeCast(const Kite::SDK::Transform& world,
                                        Kite::SDK::EntityRef ignoreRef,
                                        const float localStart[3],
                                        const float localEnd[3],
                                        float radius,
                                        bool sphere) noexcept {
    const float dx = localEnd[0] - localStart[0];
    const float dy = localEnd[1] - localStart[1];
    const float dz = localEnd[2] - localStart[2];
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    const float invD = dist > 1e-5f ? (1.0f / dist) : 0.0f;
    const float localDir[3] = { dx * invD, dy * invD, dz * invD };

    float wStartOff[3]{}, wDir[3]{};
    RotateVec(world.Rotation, localStart, wStartOff);
    RotateVec(world.Rotation, localDir, wDir);

    Kite::SDK::WheelCastRequestPOD req{};
    req.StructSize = sizeof(req);
    req.Version = Kite::SDK::Version;
    req.Origin[0] = world.Position[0] + wStartOff[0];
    req.Origin[1] = world.Position[1] + wStartOff[1];
    req.Origin[2] = world.Position[2] + wStartOff[2];
    req.Direction[0] = wDir[0];
    req.Direction[1] = wDir[1];
    req.Direction[2] = wDir[2];
    req.MaxDistance = std::max(0.05f, dist);
    req.Radius = radius;
    req.UseSphereCast = sphere ? 1u : 0u;
    req.IgnoreTriggers = 1u;
    req.LayerMask = 0xFFFFFFFFu;
    req.IgnoreEntity = ignoreRef;
    return req;
}

} // namespace

void EvaluateCrossDriveMixing(CrossDriveGearboxComponent& gb,
                              float driveOmega,
                              float steerInput) noexcept {
    const float steer = std::clamp(std::isfinite(steerInput) ? steerInput : 0.0f, -1.0f, 1.0f);
    gb.SteerInput = steer;
    const float ratio = (std::fabs(gb.DriveRatio) > 1e-4f) ? gb.DriveRatio : 1.0f;
    const float wDrive = (gb.CurrentGear == 0) ? 0.0f : (driveOmega / ratio);
    const float wSteer = steer * gb.MaxSteerAngularVel * std::max(0.1f, gb.SteerRatio) * 0.5f;
    gb.LeftSprocketOmega = wDrive + wSteer;
    gb.RightSprocketOmega = wDrive - wSteer;
    gb.IsPivotTurning = (gb.CurrentGear == 0 && std::fabs(steer) > 1e-3f) ? 1u : 0u;
}

float GetTrackRoadWheelLocalZ(const TrackBeltModuleComponent& track, std::uint32_t index) noexcept {
    const std::uint32_t n = std::clamp<std::uint32_t>(track.RoadWheelCount, 2u, kMaxTrackRoadWheels);
    const std::uint32_t clamped = std::min(index, n - 1u);
    const float t = static_cast<float>(clamped) / static_cast<float>(n - 1u);
    return track.RoadWheelStartZ + (track.RoadWheelEndZ - track.RoadWheelStartZ) * t;
}

std::uint32_t BuildTrackCastRequests(const TrackBeltModuleComponent& track,
                                     const Kite::SDK::Transform& assemblyWorld,
                                     Kite::SDK::EntityRef assemblyRef,
                                     Kite::SDK::WheelCastRequestPOD* outRequests,
                                     std::uint32_t maxRequests) noexcept {
    if (!outRequests || maxRequests == 0u) return 0u;
    const std::uint32_t n = std::clamp<std::uint32_t>(track.RoadWheelCount, 2u, kMaxTrackRoadWheels);
    const float x = track.LocalTrackX * static_cast<float>(track.SideSign >= 0 ? 1 : -1);
    std::uint32_t written = 0u;

    // 1. Vertical road-wheel suspension casts.
    for (std::uint32_t i = 0u; i < n && written < maxRequests; ++i) {
        const float z = GetTrackRoadWheelLocalZ(track, i);
        const float start[3] = { x, track.RoadWheelMountY, z };
        const float end[3] = { x, track.RoadWheelMountY - (track.SuspensionMaxLength + track.RoadWheelRadius), z };
        outRequests[written++] = MakeCast(assemblyWorld, assemblyRef, start, end, track.RoadWheelRadius, true);
    }

    if (track.SimulationLodTier >= 1u) return written; // Near/Far LOD omits mid-span & approach sweeps.

    // 2. Inter-wheel mid-span sweeps (detects ridges/obstacles protruding between road wheels).
    for (std::uint32_t i = 0u; i + 1u < n && written < maxRequests; ++i) {
        const float z0 = GetTrackRoadWheelLocalZ(track, i);
        const float z1 = GetTrackRoadWheelLocalZ(track, i + 1u);
        const float bottomY = track.RoadWheelMountY - track.SuspensionRestLength - track.RoadWheelRadius;
        const float start[3] = { x, bottomY, z0 };
        const float end[3] = { x, bottomY, z1 };
        outRequests[written++] = MakeCast(assemblyWorld, assemblyRef, start, end, 0.06f, false);
    }

    // 3. Front approach span (Idler -> RoadWheel[0]) for vertical step climbing.
    if (written < maxRequests) {
        const float z0 = GetTrackRoadWheelLocalZ(track, 0u);
        const float start[3] = { x, track.IdlerLocalY - track.IdlerRadius * 0.5f, track.IdlerLocalZ };
        const float end[3] = { x, track.RoadWheelMountY - track.SuspensionRestLength - track.RoadWheelRadius, z0 };
        outRequests[written++] = MakeCast(assemblyWorld, assemblyRef, start, end, 0.08f, true);
    }

    // 4. Rear departure span (RoadWheel[N-1] -> Sprocket).
    if (written < maxRequests) {
        const float zLast = GetTrackRoadWheelLocalZ(track, n - 1u);
        const float start[3] = { x, track.RoadWheelMountY - track.SuspensionRestLength - track.RoadWheelRadius, zLast };
        const float end[3] = { x, track.SprocketLocalY - track.SprocketRadius * 0.5f, track.SprocketLocalZ };
        outRequests[written++] = MakeCast(assemblyWorld, assemblyRef, start, end, 0.08f, true);
    }
    return written;
}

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
                               float outTotalTorqueLocal[3]) noexcept {
    outTotalForceLocal[0] = outTotalForceLocal[1] = outTotalForceLocal[2] = 0.0f;
    outTotalTorqueLocal[0] = outTotalTorqueLocal[1] = outTotalTorqueLocal[2] = 0.0f;
    for (std::uint32_t i = 0u; i < kMaxTrackRoadWheels; ++i) {
        if (outWheelDeflections) outWheelDeflections[i] = track.SuspensionRestLength;
        if (outMidSpanApexes) outMidSpanApexes[i] = {};
    }

    const float safeDt = (std::isfinite(dt) && dt > 1e-5f) ? dt : (1.0f / 60.0f);
    const std::uint32_t n = std::clamp<std::uint32_t>(track.RoadWheelCount, 2u, kMaxTrackRoadWheels);
    const float sprocketR = std::max(0.05f, track.SprocketRadius);
    const float x = track.LocalTrackX * static_cast<float>(track.SideSign >= 0 ? 1 : -1);

    float totalNormal = 0.0f;
    std::uint8_t grounded = 0u;
    std::uint8_t midContacts = 0u;
    float maxDeflect = 0.0f;
    float beltTension = 0.0f;

    // 1. Road-wheel vertical suspension.
    for (std::uint32_t i = 0u; i < n; ++i) {
        const float z = GetTrackRoadWheelLocalZ(track, i);
        if (roadHits && roadHits[i].HasHit) {
            const float rawLen = std::clamp(roadHits[i].Distance - track.RoadWheelRadius, 0.0f, track.SuspensionMaxLength);
            if (outWheelDeflections) outWheelDeflections[i] = rawLen;
            const float comp = std::max(0.0f, track.SuspensionRestLength - rawLen);
            const float fWheel = std::max(0.0f, comp * track.SpringStiffness - bodyLinVelLocal[1] * track.BumpDamping * 0.25f);
            totalNormal += fWheel;
            ++grounded;
            outTotalForceLocal[1] += fWheel;
            outTotalTorqueLocal[0] += z * fWheel;   // Pitch moment
            outTotalTorqueLocal[2] -= x * fWheel;   // Roll moment
        } else {
            if (outWheelDeflections) outWheelDeflections[i] = track.SuspensionMaxLength;
        }
    }

    // 2. Inter-wheel mid-span belt-tension load sharing (prevents ridge poke-through).
    if (midSpanHits) {
        const float nominalBottomY = track.RoadWheelMountY - track.SuspensionRestLength - track.RoadWheelRadius;
        for (std::uint32_t i = 0u; i + 1u < n; ++i) {
            if (!midSpanHits[i].HasHit) continue;
            const float z0 = GetTrackRoadWheelLocalZ(track, i);
            const float z1 = GetTrackRoadWheelLocalZ(track, i + 1u);
            const float spanLen = std::max(0.1f, std::fabs(z1 - z0));
            const float deflect = std::max(0.0f, midSpanHits[i].LocalPointY - nominalBottomY);
            if (deflect > 1e-4f) {
                ++midContacts;
                maxDeflect = std::max(maxDeflect, deflect);
                const float tension = track.BeltTensionStiffness * deflect;
                beltTension = std::max(beltTension, tension);
                // Vertical lifting force shared equally by the two bounding road axles.
                const float slopeFactor = std::clamp((2.0f * deflect) / spanLen, 0.05f, 1.5f);
                const float fLift = tension * slopeFactor;
                totalNormal += fLift;
                outTotalForceLocal[1] += fLift;
                outTotalTorqueLocal[0] += 0.5f * (z0 + z1) * fLift;
                outTotalTorqueLocal[2] -= x * fLift;
                if (outMidSpanApexes) {
                    outMidSpanApexes[i] = { true, midSpanHits[i].LocalPointY, midSpanHits[i].LocalPointZ, deflect };
                }
            }
        }
    }

    track.TotalNormalForceN = totalNormal;
    track.GroundedWheelCount = grounded;
    track.MidSpanContactCount = midContacts;
    track.MidSpanDeflectionMax = maxDeflect;
    track.CurrentBeltTensionN = beltTension;

    // 3. Low ground-pressure footprint (kPa).
    const float contactLength = std::max(0.5f, std::fabs(track.RoadWheelStartZ - track.RoadWheelEndZ));
    const float contactArea = std::max(0.1f, contactLength * std::max(0.1f, track.BeltWidthMeters));
    track.AverageGroundPressureKPa = (totalNormal * 0.001f) / contactArea;

    // 4. Advance belt linear speed from sprocket angular velocity + detrack cutoff.
    if (track.IsDetracked) {
        track.LongitudinalTractionN = 0.0f;
        track.LateralForceN = 0.0f;
        track.SprocketOmega = 0.0f;
        track.LinearBeltSpeed = 0.0f;
        return;
    }

    const float effDriveTq = driveTorqueNm;
    const float invI = 1.0f / std::max(0.2f, track.ReflectedInertia);
    track.SprocketOmega += effDriveTq * invI * safeDt;
    if (brakeTorqueNm > 0.0f) {
        const float dv = brakeTorqueNm * invI * safeDt;
        if (std::fabs(track.SprocketOmega) <= dv) track.SprocketOmega = 0.0f;
        else track.SprocketOmega -= (track.SprocketOmega > 0.0f ? dv : -dv);
    }
    track.LinearBeltSpeed = track.SprocketOmega * sprocketR;

    // 5. Anisotropic grouser traction + pivot turn yaw moment.
    const float safeGrip = std::clamp(gripScale, 0.1f, 2.0f);
    const float longMu = std::max(0.1f, track.GrouserLongitudinalMu) * safeGrip;
    const float latMu = std::max(0.05f, track.GrouserLateralMu) * safeGrip;

    const float vTrackLong = bodyLinVelLocal[2] + bodyAngVelLocal[1] * x;
    const float slipLong = track.LinearBeltSpeed - vTrackLong;
    const float fLongMax = totalNormal * longMu;
    float fLong = std::clamp(slipLong * fLongMax * 0.6f + (effDriveTq / sprocketR), -fLongMax, fLongMax);

    const float fLatMax = totalNormal * latMu;
    float fLat = std::clamp(-bodyLinVelLocal[0] * fLatMax * 1.2f, -fLatMax, fLatMax);

    // 6. Front approach span vertical step climbing (converts belt thrust into upward + forward climb).
    if (frontApproachHit.HasHit && (effDriveTq > 1e-2f || track.LinearBeltSpeed > 0.05f)) {
        const float climbThrust = std::max(fLong, std::fabs(effDriveTq / sprocketR) * 0.7f);
        const float climbUp = std::clamp(climbThrust * 0.55f, 0.0f, std::max(5000.0f, totalNormal * 0.8f));
        outTotalForceLocal[1] += climbUp;
        fLong += climbThrust * 0.35f;
        outTotalTorqueLocal[0] += track.IdlerLocalZ * climbUp * 0.5f;
    }

    track.LongitudinalTractionN = fLong;
    track.LateralForceN = fLat;
    outTotalForceLocal[0] += fLat;
    outTotalForceLocal[2] += fLong;
    outTotalTorqueLocal[1] += x * fLong; // Steering yaw moment from asymmetric track traction
}

} // namespace KiteVehicle
