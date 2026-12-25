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

#include "KiteVehicle/VehicleWheelSolver.hpp"

#include <algorithm>
#include <cmath>

namespace KiteVehicle {
namespace {

constexpr float kTwoPi = 6.28318530718f;

float PacejkaLite(float slip, float peakSlip) noexcept {
    const float sp = std::max(0.02f, peakSlip);
    const float x = slip / sp;
    // Smooth saturation curve peaking at 1.0 when |x| == 1.0 and easing toward ~0.82 at lock.
    const float absX = std::fabs(x);
    if (absX <= 1.0f) {
        return std::sin(x * 1.57079632679f);
    }
    const float excess = absX - 1.0f;
    const float plateau = 0.82f + 0.18f * std::exp(-excess * 1.5f);
    return (x >= 0.0f ? 1.0f : -1.0f) * plateau;
}

float SurfaceTagFrictionScale(std::uint32_t tagId) noexcept {
    // Convention: 0 = default/tarmac, 1 = gravel, 2 = dirt, 3 = mud, 4 = snow/ice.
    switch (tagId) {
        case 1u: return 0.78f;
        case 2u: return 0.72f;
        case 3u: return 0.50f;
        case 4u: return 0.32f;
        default: return 1.00f;
    }
}

} // namespace

float ComputeSurfaceAndWeatherGrip(float baseMu,
                                   std::uint32_t surfaceTagId,
                                   float wetness,
                                   float snowCoverage) noexcept {
    const float safeBase = (std::isfinite(baseMu) && baseMu > 0.0f) ? baseMu : 1.0f;
    const float surf = SurfaceTagFrictionScale(surfaceTagId);
    const float w = std::clamp(std::isfinite(wetness) ? wetness : 0.0f, 0.0f, 1.0f);
    const float s = std::clamp(std::isfinite(snowCoverage) ? snowCoverage : 0.0f, 0.0f, 1.0f);
    const float weatherScale = (1.0f - 0.25f * w) * (1.0f - 0.45f * s);
    return std::clamp(safeBase * surf * weatherScale, 0.15f, 2.0f);
}

float EvaluateSuspensionForce(WheelModuleComponent& wheel,
                              float hitDistance,
                              bool hasHit,
                              float partnerCompressionDelta,
                              float dt) noexcept {
    const float safeDt = (std::isfinite(dt) && dt > 1e-5f) ? dt : (1.0f / 60.0f);
    wheel.PrevLength = wheel.CurrentLength;

    if (!hasHit || !std::isfinite(hitDistance)) {
        wheel.IsOnGround = 0u;
        wheel.CurrentLength = wheel.MaxLength;
        wheel.CompressionVel = 0.0f;
        wheel.NormalForceN = 0.0f;
        return 0.0f;
    }

    const float rawLen = hitDistance - wheel.Radius;
    if (rawLen > wheel.MaxLength) {
        wheel.IsOnGround = 0u;
        wheel.CurrentLength = wheel.MaxLength;
        wheel.CompressionVel = 0.0f;
        wheel.NormalForceN = 0.0f;
        return 0.0f;
    }

    wheel.IsOnGround = 1u;
    wheel.CurrentLength = std::clamp(rawLen, wheel.MinLength, wheel.MaxLength);
    const float compression = std::max(0.0f, wheel.RestLength - wheel.CurrentLength);
    const float compVel = (wheel.PrevLength - wheel.CurrentLength) / safeDt; // > 0 compressing
    wheel.CompressionVel = compVel;

    const float springForce = std::max(0.0f, wheel.SpringStiffness) * compression;
    const float dampCoeff = (compVel >= 0.0f)
        ? std::max(0.0f, wheel.BumpDamping)
        : std::max(0.0f, wheel.ReboundDamping);
    const float dampForce = dampCoeff * compVel;

    float bumpStopForce = 0.0f;
    const float bumpZone = wheel.MinLength + 0.03f;
    if (rawLen < bumpZone) {
        bumpStopForce = std::max(0.0f, wheel.BumpStopStiffness) * (bumpZone - rawLen);
    }

    const float arbForce = std::max(0.0f, wheel.AntiRollStiffness) * partnerCompressionDelta;
    const float total = std::max(0.0f, springForce + dampForce + bumpStopForce + arbForce);
    wheel.NormalForceN = total;
    return total;
}

bool ValidateWheelChassisClearance(const float localMountOffset[3],
                                   const float localSuspAxis[3],
                                   float minLength,
                                   float radius,
                                   const float chassisHalfExtents[3]) noexcept {
    if (!localMountOffset || !localSuspAxis || !chassisHalfExtents) return false;
    const float axLen = std::sqrt(localSuspAxis[0] * localSuspAxis[0] +
                                  localSuspAxis[1] * localSuspAxis[1] +
                                  localSuspAxis[2] * localSuspAxis[2]);
    const float inv = axLen > 1e-6f ? (1.0f / axLen) : 0.0f;
    const float wx = localMountOffset[0] + localSuspAxis[0] * inv * minLength;
    const float wy = localMountOffset[1] + localSuspAxis[1] * inv * minLength;
    const float wz = localMountOffset[2] + localSuspAxis[2] * inv * minLength;

    // Closest point on chassis inner box to wheel center.
    const float cx = std::clamp(wx, -chassisHalfExtents[0], chassisHalfExtents[0]);
    const float cy = std::clamp(wy, -chassisHalfExtents[1], chassisHalfExtents[1]);
    const float cz = std::clamp(wz, -chassisHalfExtents[2], chassisHalfExtents[2]);
    const float dx = wx - cx, dy = wy - cy, dz = wz - cz;
    return (dx * dx + dy * dy + dz * dz) >= (radius * radius * 0.25f);
}

void EvaluateCombinedSlipTire(WheelModuleComponent& wheel,
                              float normalForceN,
                              float contactVelLong,
                              float contactVelLat,
                              float driveTorqueNm,
                              float brakeTorqueNm,
                              float gripMu,
                              float dt,
                              float& outLongForce,
                              float& outLatForce) noexcept {
    outLongForce = 0.0f;
    outLatForce = 0.0f;
    wheel.LongitudinalForceN = 0.0f;
    wheel.LateralForceN = 0.0f;
    wheel.EffectiveGripMu = gripMu;

    const float safeDt = (std::isfinite(dt) && dt > 1e-5f) ? dt : (1.0f / 60.0f);
    const float r = std::max(0.05f, wheel.Radius);
    const float invI = 1.0f / std::max(0.05f, wheel.WheelInertia);

    if (normalForceN <= 1e-3f) {
        wheel.IsOnGround = 0u;
        wheel.LongitudinalSlip = 0.0f;
        wheel.LateralSlip = 0.0f;
        wheel.RelaxedLongSlip *= 0.85f;
        wheel.RelaxedLatSlip *= 0.85f;
        wheel.AngularVelocity += driveTorqueNm * invI * safeDt;
        if (brakeTorqueNm > 0.0f) {
            const float dv = brakeTorqueNm * invI * safeDt;
            if (std::fabs(wheel.AngularVelocity) <= dv) wheel.AngularVelocity = 0.0f;
            else wheel.AngularVelocity -= (wheel.AngularVelocity > 0.0f ? dv : -dv);
        }
        wheel.SpinAngleRad = std::fmod(wheel.SpinAngleRad + wheel.AngularVelocity * safeDt, kTwoPi);
        return;
    }

    const float maxGripForce = std::max(0.0f, gripMu * normalForceN);
    const float speedAbs = std::sqrt(contactVelLong * contactVelLong + contactVelLat * contactVelLat);

    // Static-stiction hill-hold clamp: spring-damper stiction eliminates creep on inclines.
    if (speedAbs < 0.25f && brakeTorqueNm > 1e-2f &&
        std::fabs(driveTorqueNm) <= brakeTorqueNm + 1e-2f) {
        wheel.AngularVelocity = 0.0f;
        wheel.LongitudinalSlip = 0.0f;
        wheel.LateralSlip = 0.0f;
        // Reuse RelaxedLongSlip/RelaxedLatSlip as micro-displacement anchors (meters, clamped).
        wheel.RelaxedLongSlip = std::clamp(wheel.RelaxedLongSlip + contactVelLong * safeDt, -0.02f, 0.02f);
        wheel.RelaxedLatSlip = std::clamp(wheel.RelaxedLatSlip + contactVelLat * safeDt, -0.02f, 0.02f);
        const float kHold = maxGripForce * 80.0f;
        const float cHold = maxGripForce * 4.5f;
        outLongForce = std::clamp(-(wheel.RelaxedLongSlip * kHold + contactVelLong * cHold), -maxGripForce, maxGripForce);
        outLatForce = std::clamp(-(wheel.RelaxedLatSlip * kHold + contactVelLat * cHold), -maxGripForce, maxGripForce);
        // Combined friction circle clamp.
        const float mag = std::sqrt(outLongForce * outLongForce + outLatForce * outLatForce);
        if (mag > maxGripForce && mag > 1e-6f) {
            const float s = maxGripForce / mag;
            outLongForce *= s;
            outLatForce *= s;
        }
        wheel.LongitudinalForceN = outLongForce;
        wheel.LateralForceN = outLatForce;
        return;
    }

    // Update wheel angular velocity from drive torque + rolling resistance.
    const float freeOmega = contactVelLong / r;
    const float vRef = std::max(std::fabs(contactVelLong), 1.0f);
    const float rawLongSlip = (wheel.AngularVelocity * r - contactVelLong) / vRef;
    const float rawLatSlip = std::atan2(contactVelLat, std::max(std::fabs(contactVelLong), 0.5f));
    wheel.LongitudinalSlip = std::clamp(rawLongSlip, -1.0f, 1.0f);
    wheel.LateralSlip = std::clamp(rawLatSlip, -1.57f, 1.57f);

    // First-order relaxation length filter eliminates low-speed slip jitter.
    const float relaxLen = std::max(0.05f, wheel.RelaxationLength);
    const float tau = relaxLen / std::max(std::fabs(contactVelLong), 2.0f);
    const float alpha = std::clamp(safeDt / (tau + safeDt), 0.0f, 1.0f);
    wheel.RelaxedLongSlip += alpha * (wheel.LongitudinalSlip - wheel.RelaxedLongSlip);
    wheel.RelaxedLatSlip += alpha * (wheel.LateralSlip - wheel.RelaxedLatSlip);

    const float fxCap = maxGripForce * std::max(0.1f, wheel.LongitudinalGrip);
    const float fyCap = maxGripForce * std::max(0.1f, wheel.LateralGrip);
    float fx = PacejkaLite(wheel.RelaxedLongSlip, wheel.PeakSlipRatio) * fxCap;
    float fy = -PacejkaLite(wheel.RelaxedLatSlip, wheel.PeakSlipAngleRad) * fyCap;

    // Combined-slip friction ellipse enforcing sqrt(Fx^2 + Fy^2) <= mu * Fz.
    const float ellipseMag = std::sqrt(fx * fx + fy * fy);
    if (ellipseMag > maxGripForce && ellipseMag > 1e-6f) {
        const float scale = maxGripForce / ellipseMag;
        fx *= scale;
        fy *= scale;
    }

    // Rolling resistance opposes longitudinal motion.
    const float rr = wheel.RollingResistance * normalForceN;
    if (std::fabs(contactVelLong) > 0.05f) {
        fx -= (contactVelLong > 0.0f ? rr : -rr);
    }

    // Reaction torque back onto wheel rotational inertia.
    const float netWheelTorque = driveTorqueNm - fx * r;
    wheel.AngularVelocity += netWheelTorque * invI * safeDt;
    if (brakeTorqueNm > 0.0f) {
        const float dv = brakeTorqueNm * invI * safeDt;
        if (std::fabs(wheel.AngularVelocity) <= dv) wheel.AngularVelocity = 0.0f;
        else wheel.AngularVelocity -= (wheel.AngularVelocity > 0.0f ? dv : -dv);
    }
    // Gentle lock blend when brakes are off & drive torque tiny.
    if (brakeTorqueNm <= 0.0f && std::fabs(driveTorqueNm) < 1e-2f) {
        wheel.AngularVelocity += (freeOmega - wheel.AngularVelocity) * std::clamp(safeDt * 4.0f, 0.0f, 1.0f);
    }
    wheel.SpinAngleRad = std::fmod(wheel.SpinAngleRad + wheel.AngularVelocity * safeDt, kTwoPi);

    outLongForce = fx;
    outLatForce = fy;
    wheel.LongitudinalForceN = fx;
    wheel.LateralForceN = fy;
}

float ComputeAckermannSteerAngle(float steerInput,
                                 float maxSteerRad,
                                 float wheelLocalX,
                                 float wheelLocalZ,
                                 float comLocalZ,
                                 float wheelbase,
                                 float trackWidth,
                                 SteeringMode mode) noexcept {
    if (mode == SteeringMode::SkidSteer) return 0.0f;
    const float steer = std::clamp(std::isfinite(steerInput) ? steerInput : 0.0f, -1.0f, 1.0f);
    if (std::fabs(steer) <= 1e-5f || maxSteerRad <= 1e-5f) return 0.0f;

    const float L = std::max(0.5f, std::fabs(wheelbase));
    const float halfTrack = 0.5f * std::max(0.2f, std::fabs(trackWidth));
    const float baseAngle = steer * maxSteerRad;
    const float tanBase = std::tan(baseAngle);

    float leverRatio = 1.0f;
    if (mode == SteeringMode::MultiAxle) {
        const float dz = wheelLocalZ - comLocalZ;
        leverRatio = std::clamp(dz / (0.5f * L), -1.0f, 1.0f);
    }

    // Ackermann turn radius at axle centerline.
    const float absTan = std::max(std::fabs(tanBase), 1e-4f);
    const float R = L / absTan;
    const bool turningRight = (steer > 0.0f);
    const bool isInner = turningRight ? (wheelLocalX > 0.0f) : (wheelLocalX < 0.0f);
    const float effR = std::max(0.25f, isInner ? (R - halfTrack) : (R + halfTrack));
    const float ackMag = std::atan(L / effR);
    return (turningRight ? ackMag : -ackMag) * leverRatio;
}

} // namespace KiteVehicle
