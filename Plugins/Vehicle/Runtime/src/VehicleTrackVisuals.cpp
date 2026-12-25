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

#include "KiteVehicle/VehicleTrackVisuals.hpp"

#include <algorithm>
#include <cmath>

namespace KiteVehicle {
namespace {

constexpr float kPi = 3.14159265358979323846f;

void RotateVec(const float q[4], const float v[3], float out[3]) noexcept {
    const float w = q[0], x = q[1], y = q[2], z = q[3];
    const float tx = 2.0f * (y * v[2] - z * v[1]);
    const float ty = 2.0f * (z * v[0] - x * v[2]);
    const float tz = 2.0f * (x * v[1] - y * v[0]);
    out[0] = v[0] + w * tx + (y * tz - z * ty);
    out[1] = v[1] + w * ty + (z * tx - x * tz);
    out[2] = v[2] + w * tz + (x * ty - y * tx);
}

void PushPoint(TrackHull2DResult& out, float y, float z) noexcept {
    if (out.PointCount < kMaxTrackHullPoints) {
        out.Points[out.PointCount++] = { y, z };
    }
}

void AddArc(TrackHull2DResult& out, float cy, float cz, float r, float aStart, float aEnd, int steps) noexcept {
    for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const float a = aStart + (aEnd - aStart) * t;
        PushPoint(out, cy + std::sin(a) * r, cz + std::cos(a) * r);
    }
}

// Samples closed polyline (or open ribbon if !closed) at arc-length distance s.
TrackHullPoint2D SampleHullAtArc(const TrackHull2DResult& hull, float s, bool closed) noexcept {
    if (hull.PointCount == 0u) return {};
    if (hull.PointCount == 1u) return hull.Points[0];

    const std::uint32_t segCount = closed ? hull.PointCount : (hull.PointCount - 1u);
    float target = s;
    if (closed && hull.TightPerimeter > 1e-4f) {
        target = std::fmod(target, hull.TightPerimeter);
        if (target < 0.0f) target += hull.TightPerimeter;
    } else if (target < 0.0f) {
        target = 0.0f;
    }

    float accum = 0.0f;
    for (std::uint32_t i = 0u; i < segCount; ++i) {
        const TrackHullPoint2D& p0 = hull.Points[i];
        const TrackHullPoint2D& p1 = hull.Points[(i + 1u) % hull.PointCount];
        const float dy = p1.Y - p0.Y;
        const float dz = p1.Z - p0.Z;
        const float len = std::sqrt(dy * dy + dz * dz);
        if (len <= 1e-6f) continue;
        if (accum + len >= target) {
            const float t = std::clamp((target - accum) / len, 0.0f, 1.0f);
            return { p0.Y + dy * t, p0.Z + dz * t };
        }
        accum += len;
    }
    return closed ? hull.Points[0] : hull.Points[hull.PointCount - 1u];
}

} // namespace

TrackHull2DResult SolveTrackHull2D(const TrackBeltModuleComponent& track,
                                   const float wheelDeflections[kMaxTrackRoadWheels],
                                   const TrackMidSpanApex midSpanApexes[kMaxTrackRoadWheels]) noexcept {
    TrackHull2DResult hull{};
    const std::uint32_t n = std::clamp<std::uint32_t>(track.RoadWheelCount, 2u, kMaxTrackRoadWheels);

    // Build closed loop counter-clockwise in (Z, Y) viewed from +X:
    // Upper return run (Sprocket top -> Idler top) with optional catenary sag,
    // Front Idler arc (top -> bottom),
    // Bottom contact run (RoadWheel[0] -> mid-span apexes -> RoadWheel[N-1]),
    // Rear Sprocket arc (bottom -> top).
    const float sprTopY = track.SprocketLocalY + track.SprocketRadius;
    const float idlTopY = track.IdlerLocalY + track.IdlerRadius;
    const float sag = std::max(0.0f, track.UpperSagAmplitude);

    // 1. Upper return run sampled with quadratic catenary sag approximation (6 points).
    constexpr int kUpperSamples = 5;
    for (int i = 0; i <= kUpperSamples; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kUpperSamples);
        const float z = track.SprocketLocalZ + (track.IdlerLocalZ - track.SprocketLocalZ) * t;
        const float yLinear = sprTopY + (idlTopY - sprTopY) * t;
        const float catenary = 4.0f * t * (1.0f - t) * sag;
        PushPoint(hull, yLinear - catenary, z);
    }
    hull.UpperReturnLength = std::hypot(track.IdlerLocalZ - track.SprocketLocalZ, idlTopY - sprTopY);

    // 2. Front idler outer semicircle (from top +Y through front +Z to bottom -Y).
    AddArc(hull, track.IdlerLocalY, track.IdlerLocalZ, track.IdlerRadius, kPi * 0.5f, -kPi * 0.5f, 4);

    // 3. Bottom contact run along deflected road wheels + mid-span obstacle apexes.
    // Note: advancing s positively moves bottom shoes rearward (-Z), so forward hull motion +v
    // with belt speed +v keeps grounded shoes pinned in world Z!
    for (std::uint32_t i = 0u; i < n; ++i) {
        const float z = GetTrackRoadWheelLocalZ(track, i);
        const float len = wheelDeflections ? wheelDeflections[i] : track.SuspensionRestLength;
        const float wy = track.RoadWheelMountY - len - track.RoadWheelRadius;
        PushPoint(hull, wy, z);
        if (midSpanApexes && midSpanApexes[i].Active && i + 1u < n) {
            PushPoint(hull, midSpanApexes[i].LocalY, midSpanApexes[i].LocalZ);
        }
    }

    // 4. Rear sprocket outer semicircle (from bottom -Y through rear -Z to top +Y).
    AddArc(hull, track.SprocketLocalY, track.SprocketLocalZ, track.SprocketRadius, -kPi * 0.5f, -kPi * 1.5f, 4);

    // Compute exact tight closed perimeter (excluding sag for slack measurement).
    float perim = 0.0f;
    for (std::uint32_t i = 0u; i < hull.PointCount; ++i) {
        const auto& p0 = hull.Points[i];
        const auto& p1 = hull.Points[(i + 1u) % hull.PointCount];
        perim += std::hypot(p1.Y - p0.Y, p1.Z - p0.Z);
    }
    hull.TightPerimeter = perim;
    return hull;
}

void UpdateTrackCatenarySag(TrackBeltModuleComponent& track,
                            float tightPerimeter,
                            float verticalAccelJerk,
                            float dt) noexcept {
    const float safeDt = (std::isfinite(dt) && dt > 1e-5f) ? dt : (1.0f / 60.0f);
    const float slack = std::max(0.0f, track.BeltTotalLength - tightPerimeter);
    const float targetSag = std::min(0.28f, slack * 0.45f);
    constexpr float kStiff = 60.0f;
    constexpr float kDamp = 9.0f;
    const float acc = kStiff * (targetSag - track.UpperSagAmplitude) - kDamp * track.UpperSagVelocity + verticalAccelJerk * 0.02f;
    track.UpperSagVelocity += acc * safeDt;
    track.UpperSagAmplitude = std::clamp(track.UpperSagAmplitude + track.UpperSagVelocity * safeDt, 0.0f, 0.35f);
}

bool HandleTrackDetrackImpact(TrackBeltModuleComponent& track, float impactImpulse) noexcept {
    if (!std::isfinite(impactImpulse) || impactImpulse < track.DetrackImpulseThreshold) {
        return false;
    }
    track.IsDetracked = 1u;
    track.SprocketOmega = 0.0f;
    track.LinearBeltSpeed = 0.0f;
    track.LongitudinalTractionN = 0.0f;
    track.LateralForceN = 0.0f;
    return true;
}

void RepairTrackBelt(TrackBeltModuleComponent& track) noexcept {
    track.IsDetracked = 0u;
    track.UpperSagVelocity = 0.0f;
}

void GenerateTrackShoeInstances(TrackBeltModuleComponent& track,
                                const TrackHull2DResult& hull,
                                const Kite::SDK::Transform& assemblyWorld,
                                float dt,
                                Kite::SDK::FoliageInstancePOD* outInstances,
                                std::uint32_t maxInstances,
                                std::uint32_t& outInstanceCount) noexcept {
    outInstanceCount = 0u;
    if (!outInstances || maxInstances == 0u || hull.PointCount < 2u) return;

    const std::uint32_t shoeCount = std::min(
        std::clamp<std::uint32_t>(track.ShoeCount, kMinTrackShoes, kMaxTrackShoes),
        maxInstances);
    const float loopLen = (hull.TightPerimeter > 0.1f) ? hull.TightPerimeter : std::max(0.5f, track.BeltTotalLength);
    const float pitch = loopLen / static_cast<float>(shoeCount);
    track.ShoePitch = pitch;

    if (!track.IsDetracked) {
        track.ArcPhaseMeters = std::fmod(track.ArcPhaseMeters + track.LinearBeltSpeed * dt, loopLen);
        if (track.ArcPhaseMeters < 0.0f) track.ArcPhaseMeters += loopLen;
    }

    const float localX = track.LocalTrackX * static_cast<float>(track.SideSign >= 0 ? 1 : -1);
    const bool closed = (track.IsDetracked == 0u);

    for (std::uint32_t i = 0u; i < shoeCount; ++i) {
        TrackHullPoint2D p0{}, p1{};
        if (closed) {
            const float s0 = track.ArcPhaseMeters + static_cast<float>(i) * pitch;
            const float s1 = s0 + pitch;
            p0 = SampleHullAtArc(hull, s0, true);
            p1 = SampleHullAtArc(hull, s1, true);
        } else {
            // Detached open ground-draped ribbon lying beneath the hull.
            const float t0 = static_cast<float>(i) / static_cast<float>(shoeCount);
            const float t1 = static_cast<float>(i + 1u) / static_cast<float>(shoeCount);
            const float zMin = track.SprocketLocalZ - 0.6f;
            const float zMax = track.IdlerLocalZ + 0.6f;
            const float groundY = track.RoadWheelMountY - track.SuspensionMaxLength - track.RoadWheelRadius;
            p0 = { groundY, zMin + (zMax - zMin) * t0 };
            p1 = { groundY, zMin + (zMax - zMin) * t1 };
        }

        const float midY = 0.5f * (p0.Y + p1.Y);
        const float midZ = 0.5f * (p0.Z + p1.Z);
        float ty = p1.Y - p0.Y;
        float tz = p1.Z - p0.Z;
        const float tLen = std::hypot(ty, tz);
        if (tLen > 1e-5f) { ty /= tLen; tz /= tLen; }
        else { ty = 0.0f; tz = -1.0f; }
        // Outward normal in (Y, Z) from tangent (0, ty, tz) x right (1, 0, 0) => (0, -tz, ty).
        const float ny = -tz;
        const float nz = ty;

        const float lPos[3] = { localX, midY, midZ };
        const float lRight[3] = { 1.0f, 0.0f, 0.0f };
        const float lUp[3] = { 0.0f, ny, nz };
        const float lFwd[3] = { 0.0f, ty, tz };

        float wOff[3]{}, wRight[3]{}, wUp[3]{}, wFwd[3]{};
        RotateVec(assemblyWorld.Rotation, lPos, wOff);
        RotateVec(assemblyWorld.Rotation, lRight, wRight);
        RotateVec(assemblyWorld.Rotation, lUp, wUp);
        RotateVec(assemblyWorld.Rotation, lFwd, wFwd);

        const float wx = assemblyWorld.Position[0] + wOff[0];
        const float wy = assemblyWorld.Position[1] + wOff[1];
        const float wz = assemblyWorld.Position[2] + wOff[2];

        Kite::SDK::FoliageInstancePOD inst{};
        inst.TransformRow0[0] = wRight[0]; inst.TransformRow0[1] = wUp[0]; inst.TransformRow0[2] = wFwd[0]; inst.TransformRow0[3] = wx;
        inst.TransformRow1[0] = wRight[1]; inst.TransformRow1[1] = wUp[1]; inst.TransformRow1[2] = wFwd[1]; inst.TransformRow1[3] = wy;
        inst.TransformRow2[0] = wRight[2]; inst.TransformRow2[1] = wUp[2]; inst.TransformRow2[2] = wFwd[2]; inst.TransformRow2[3] = wz;
        inst.Seed = i;
        inst.GroundColorTintRGBA8 = 0xFFFFFFFFu;
        inst.ScaleBias = 1.0f;
        inst.DensityAndMaskFlags = 1u;
        outInstances[i] = inst;
    }
    outInstanceCount = shoeCount;
}

} // namespace KiteVehicle
