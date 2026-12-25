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

#include "KiteVehicle/VehicleRotorBEMT.hpp"
#include "KiteVehicle/VehicleAeroWing.hpp"

#include <algorithm>
#include <cmath>

namespace KiteVehicle {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;
constexpr float kRadPerSecToRpm = 60.0f / (2.0f * kPi);

const Kite::SDK::RuntimeServices* s_Runtime = nullptr;
const Kite::SDK::PhysicsService* s_Physics = nullptr;
const Kite::SDK::EnvironmentService* s_Env = nullptr;
const Kite::SDK::ProceduralGeometryService* s_ProcGeo = nullptr;
std::uint64_t s_Owner = 0u;
Kite::SDK::ComponentTypeHandle s_RotorHandle = Kite::SDK::kInvalidComponentTypeHandle;

struct Vec3 { float x, y, z; };
inline Vec3 operator+(Vec3 a, Vec3 b) noexcept { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline Vec3 operator-(Vec3 a, Vec3 b) noexcept { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline Vec3 operator*(Vec3 a, float s) noexcept { return { a.x * s, a.y * s, a.z * s }; }
inline float Dot(Vec3 a, Vec3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(Vec3 a, Vec3 b) noexcept {
    return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
inline Vec3 RotateQuat(const float q[4], Vec3 v) noexcept {
    const Vec3 u{ q[1], q[2], q[3] };
    const float w = q[0];
    const Vec3 t = Cross(u, v) * 2.0f;
    return v + t * w + Cross(u, t);
}
inline void MulQuat(const float a[4], const float b[4], float out[4]) noexcept {
    out[0] = a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3];
    out[1] = a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2];
    out[2] = a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1];
    out[3] = a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0];
}

template <typename T>
void* CreatePod(void*, Kite::SDK::EntityRef, const char*, std::uint32_t) noexcept {
    return new T{};
}
template <typename T>
void DestroyPod(void*, void* ptr) noexcept {
    delete static_cast<T*>(ptr);
}

constexpr std::uint32_t kEntityRefFlags = Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::EntityRef;
constexpr std::uint32_t kAssetRefFlags = Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::AssetRef;

const Kite::SDK::PropertyFieldDescPOD kRotorFields[] = {
    KITE_SDK_FIELD(RotorDiskModuleComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(RotorDiskModuleComponent, DriveInputEntity, "DriveInputEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD_EX(RotorDiskModuleComponent, Kind, "Kind", "Rotor Kind", "Rotor", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 0.0f, 4.0f, 1.0f, true),
    KITE_SDK_FIELD_EX(RotorDiskModuleComponent, BladeCount, "BladeCount", "Blade Count", "Rotor", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 1.0f, 12.0f, 1.0f, true),
    KITE_SDK_FIELD_EX(RotorDiskModuleComponent, AzimuthSectors, "AzimuthSectors", "Azimuth Sectors", "BEMT", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 4.0f, 12.0f, 1.0f, true),
    KITE_SDK_FIELD_EX(RotorDiskModuleComponent, RadialStations, "RadialStations", "Radial Stations", "BEMT", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 2.0f, 4.0f, 1.0f, true),
    KITE_SDK_FIELD(RotorDiskModuleComponent, RadiusMeters, "RadiusMeters", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(RotorDiskModuleComponent, ChordMeters, "ChordMeters", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(RotorDiskModuleComponent, BladeTwistDeg, "BladeTwistDeg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(RotorDiskModuleComponent, RotorInertiaKgM2, "RotorInertiaKgM2", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(RotorDiskModuleComponent, SpinSign, "SpinSign", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(RotorDiskModuleComponent, AngularVelRadSec, "AngularVelRadSec", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Replicated),
    KITE_SDK_FIELD(RotorDiskModuleComponent, CollectivePitchDeg, "CollectivePitchDeg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(RotorDiskModuleComponent, CyclicPitchDeg, "CyclicPitchDeg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(RotorDiskModuleComponent, CyclicRollDeg, "CyclicRollDeg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(RotorDiskModuleComponent, LocalOffset, "LocalOffset", Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(RotorDiskModuleComponent, LocalRotation, "LocalRotation", Kite::SDK::PropertyKind::QuatWxyz, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(RotorDiskModuleComponent, HeightAboveGroundMeters, "HeightAboveGroundMeters", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(RotorDiskModuleComponent, ConingAngleDeg, "ConingAngleDeg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(RotorDiskModuleComponent, FlappingPitchDeg, "FlappingPitchDeg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(RotorDiskModuleComponent, FlappingRollDeg, "FlappingRollDeg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(RotorDiskModuleComponent, InducedInflowMps, "InducedInflowMps", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(RotorDiskModuleComponent, LastThrustN, "LastThrustN", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(RotorDiskModuleComponent, LastReactionTorqueNm, "LastReactionTorqueNm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(RotorDiskModuleComponent, BlurredDiskBlend, "BlurredDiskBlend", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(RotorDiskModuleComponent, InVortexRingState, "InVortexRingState", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(RotorDiskModuleComponent, InGroundEffect, "InGroundEffect", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(RotorDiskModuleComponent, IsSheared, "IsSheared", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Replicated),
    KITE_SDK_FIELD(RotorDiskModuleComponent, BladeDiskMeshPath, "BladeDiskMeshPath", Kite::SDK::PropertyKind::AssetPath, kAssetRefFlags),
    KITE_SDK_FIELD(RotorDiskModuleComponent, BladeDiskMaterialPath, "BladeDiskMaterialPath", Kite::SDK::PropertyKind::AssetPath, kAssetRefFlags),
};
const Kite::SDK::ComponentSchemaDescPOD kRotorSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kRotorSchemaVersion,
    static_cast<std::uint32_t>(sizeof(RotorDiskModuleComponent)),
    static_cast<std::uint32_t>(sizeof(kRotorFields) / sizeof(kRotorFields[0])), kRotorFields
};

void UpdateRotorsBatch(void*, void* const* instances, const Kite::SDK::EntityRef* entities,
                       std::uint32_t count, Kite::SDK::Phase phase, float dt) noexcept {
    if (phase != Kite::SDK::Phase::FixedControls || !instances || !entities || count == 0u ||
        !s_Runtime || !s_Runtime->GetTransform || !s_Physics || !s_Physics->AddForceAtPosition ||
        !s_Physics->GetLinearVelocity || !s_Physics->GetAngularVelocity) {
        return;
    }
    const std::uint64_t sceneId = entities[0].Scene;
    for (std::uint32_t i = 0u; i < count; ++i) {
        auto* rotor = static_cast<RotorDiskModuleComponent*>(instances[i]);
        if (!rotor || rotor->IsSheared || rotor->AssemblyRootEntity == 0u) continue;
        const Kite::SDK::EntityRef rootRef{ sceneId, rotor->AssemblyRootEntity };
        Kite::SDK::Transform xform{};
        if (!s_Runtime->GetTransform(s_Runtime->User, s_Owner, rootRef, &xform)) continue;
        float linVel[3]{}, angVel[3]{};
        if (s_Physics->GetLinearVelocity(s_Physics->User, s_Owner, rootRef, linVel) != Kite::SDK::PhysicsStatus::Ok) continue;
        s_Physics->GetAngularVelocity(s_Physics->User, s_Owner, rootRef, angVel);
        const float pos[3] = { static_cast<float>(xform.Position[0]), static_cast<float>(xform.Position[1]), static_cast<float>(xform.Position[2]) };
        const RotorBemtEvalResult res = EvaluateRotorBemt(
            *rotor, pos, xform.Rotation, linVel, angVel, pos[1], s_Env, s_Owner, sceneId);
        rotor->InducedInflowMps = res.InducedInflowMps;
        rotor->ConingAngleDeg = res.ConingAngleDeg;
        rotor->FlappingPitchDeg = res.FlappingPitchDeg;
        rotor->FlappingRollDeg = res.FlappingRollDeg;
        rotor->LastThrustN = res.ThrustN;
        rotor->LastReactionTorqueNm = res.ReactionTorqueNm;
        rotor->LastAerodynamicTorqueNm = res.AerodynamicTorqueNm;
        rotor->BlurredDiskBlend = res.BlurredDiskBlend;
        rotor->InVortexRingState = res.InVortexRingState;
        rotor->InGroundEffect = res.InGroundEffect;

        s_Physics->AddForceAtPosition(s_Physics->User, s_Owner, rootRef, res.WorldForce, res.WorldHubPos);
        if (s_Physics->AddTorque) {
            s_Physics->AddTorque(s_Physics->User, s_Owner, rootRef, res.HubMomentWorld);
        }
        (void)SubmitRotorDiskProxyBatch(s_ProcGeo, s_Owner, sceneId, *rotor, xform);
        (void)dt;
    }
}

} // namespace

float ComputeRotorVisualBlend(float rpm) noexcept {
    const float absRpm = std::fabs(std::isfinite(rpm) ? rpm : 0.0f);
    return std::clamp((absRpm - 150.0f) / 100.0f, 0.0f, 1.0f);
}

RotorBemtEvalResult EvaluateRotorBemt(const RotorDiskModuleComponent& rotor,
                                      const float bodyWorldPos[3],
                                      const float bodyWorldRotWxyz[4],
                                      const float bodyLinearVelWorld[3],
                                      const float bodyAngularVelWorld[3],
                                      float altitudeMeters,
                                      const Kite::SDK::EnvironmentService* envSvc,
                                      std::uint64_t owner,
                                      std::uint64_t sceneId) noexcept {
    RotorBemtEvalResult out{};
    if (rotor.IsSheared) return out;
    const std::uint32_t azCount = std::clamp(rotor.AzimuthSectors, 4u, 12u);
    const std::uint32_t radCount = std::clamp(rotor.RadialStations, 2u, 4u);
    const float radius = std::max(0.25f, rotor.RadiusMeters);
    const float chord = std::max(0.05f, rotor.ChordMeters);
    const float blades = static_cast<float>(std::max(1u, rotor.BladeCount));
    const float spin = (rotor.SpinSign >= 0.0f) ? 1.0f : -1.0f;
    const float omega = std::max(0.0f, std::fabs(rotor.AngularVelRadSec));
    const float diskArea = kPi * radius * radius;
    const IsaAtmosphereState isa = EvaluateIsaAtmosphere(altitudeMeters);

    float hubRot[4]{ 1.0f, 0.0f, 0.0f, 0.0f };
    MulQuat(bodyWorldRotWxyz, rotor.LocalRotation, hubRot);
    const Vec3 right = RotateQuat(hubRot, { 1.0f, 0.0f, 0.0f });
    const Vec3 up = RotateQuat(hubRot, { 0.0f, 1.0f, 0.0f });
    const Vec3 fwd = RotateQuat(hubRot, { 0.0f, 0.0f, 1.0f });
    const Vec3 hubPos = Vec3{ bodyWorldPos[0], bodyWorldPos[1], bodyWorldPos[2] } +
                        RotateQuat(bodyWorldRotWxyz, { rotor.LocalOffset[0], rotor.LocalOffset[1], rotor.LocalOffset[2] });
    out.WorldHubPos[0] = hubPos.x; out.WorldHubPos[1] = hubPos.y; out.WorldHubPos[2] = hubPos.z;

    float windFlat[3]{};
    if (envSvc && envSvc->BatchSampleWind && sceneId != 0u) {
        envSvc->BatchSampleWind(envSvc->User, owner, sceneId, out.WorldHubPos, windFlat, 1u, 0xFFFFFFFFu);
    }
    const Vec3 vAir = Vec3{ bodyLinearVelWorld[0], bodyLinearVelWorld[1], bodyLinearVelWorld[2] } -
                      Vec3{ windFlat[0], windFlat[1], windFlat[2] };
    const float vAxial = Dot(vAir, up); // Positive climbing, negative descending
    const float vEdgeFwd = Dot(vAir, fwd);
    const float vEdgeRight = Dot(vAir, right);
    const float vEdge = std::sqrt(vEdgeFwd * vEdgeFwd + vEdgeRight * vEdgeRight);

    // Glauert momentum inflow estimate + ETL (induced inflow drops with edgewise airspeed).
    const float prevVi = std::max(0.5f, rotor.InducedInflowMps > 0.0f ? rotor.InducedInflowMps : 5.5f);
    const float vHoverEst = std::sqrt(std::max(1.0f, std::fabs(rotor.LastThrustN)) / (2.0f * isa.DensityKgM3 * diskArea));
    const float vhRef = std::max(3.0f, vHoverEst);
    const float denom = std::sqrt(vEdge * vEdge + (vAxial + prevVi) * (vAxial + prevVi));
    const float viGlauert = (denom > 0.25f) ? ((vhRef * vhRef) / denom) : vhRef;
    const float inducedVi = std::clamp(viGlauert, 0.2f, 35.0f);
    out.InducedInflowMps = inducedVi;

    // Vortex Ring State (VRS): rapid vertical descent into own downwash at low forward speed.
    float vrsFactor = 1.0f;
    if (vEdge < 1.2f * vhRef && vAxial < -0.5f * vhRef && vAxial > -1.6f * vhRef) {
        out.InVortexRingState = 1u;
        const float center = -1.0f * vhRef;
        const float bell = 1.0f - std::clamp(std::fabs(vAxial - center) / (0.6f * vhRef), 0.0f, 1.0f);
        vrsFactor = 1.0f - 0.35f * bell;
    }

    // Ground Effect cushion when h_agl < 1.5 * diameter (3.0 * radius).
    float igeFactor = 1.0f;
    const float diameter = 2.0f * radius;
    if (rotor.HeightAboveGroundMeters < 1.5f * diameter) {
        out.InGroundEffect = 1u;
        const float hr = std::max(0.2f, rotor.HeightAboveGroundMeters / radius);
        igeFactor = 1.0f + std::clamp(0.28f / (hr * hr + 0.55f), 0.0f, 0.32f);
    }

    const float dr = radius / static_cast<float>(radCount);
    const float weight = blades / static_cast<float>(azCount);
    float totalThrust = 0.0f;
    float totalAeroTorque = 0.0f;
    float rollMoment = 0.0f;
    float pitchMoment = 0.0f;
    float stallCount = 0.0f;

    for (std::uint32_t m = 0u; m < azCount; ++m) {
        const float psi = (2.0f * kPi * static_cast<float>(m)) / static_cast<float>(azCount);
        const float sinP = std::sin(psi);
        const float cosP = std::cos(psi);
        for (std::uint32_t j = 0u; j < radCount; ++j) {
            const float rNorm = (static_cast<float>(j) + 0.5f) / static_cast<float>(radCount);
            const float r = rNorm * radius;
            const float thetaDeg = rotor.CollectivePitchDeg + rotor.BladeTwistDeg * rNorm +
                                   rotor.CyclicPitchDeg * sinP + rotor.CyclicRollDeg * cosP;
            // Tangential velocity (blade advancing on psi=+pi/2 when moving +fwd).
            const float uT = omega * r + spin * (vEdgeFwd * sinP + vEdgeRight * cosP);
            const float uP = vAxial + inducedVi; // Positive flow downwards through disk
            const float vLocalSq = uT * uT + uP * uP;
            if (vLocalSq < 1e-2f) continue;

            const float phiRad = std::atan2(uP, std::max(0.1f, uT));
            const float alphaDeg = thetaDeg - phiRad * kRadToDeg;
            const float mach = std::sqrt(vLocalSq) / std::max(100.0f, isa.SpeedOfSoundMps);
            float cl = 0.0f, cd = 0.0f, cm = 0.0f;
            SampleAirfoilPolarPreset(AirfoilPresetKind::Rotor_NACA_23012, alphaDeg, mach, 0.0f, cl, cd, cm);
            if (uT < omega * r && std::fabs(alphaDeg) > 15.0f) {
                stallCount += 1.0f;
            }
            const float qArea = 0.5f * isa.DensityKgM3 * vLocalSq * chord * dr * weight;
            const float dL = qArea * cl * vrsFactor * igeFactor;
            const float dD = qArea * cd;
            const float cosPhi = std::cos(phiRad);
            const float sinPhi = std::sin(phiRad);
            const float dT = dL * cosPhi - dD * sinPhi;
            // In-plane force opposing rotation: positive when powered climb, negative when autorotating.
            const float dFx = dL * sinPhi + dD * cosPhi;
            totalThrust += dT;
            totalAeroTorque += dFx * r;
            pitchMoment += dT * r * cosP;
            rollMoment += dT * r * sinP;
        }
    }

    // Equal-and-opposite hub anti-torque reaction applied to fuselage.
    const float reactionTorqueY = -spin * totalAeroTorque;
    const Vec3 forceWorld = up * totalThrust;
    const Vec3 hubMoment = up * reactionTorqueY + right * pitchMoment + fwd * rollMoment;

    out.WorldForce[0] = forceWorld.x; out.WorldForce[1] = forceWorld.y; out.WorldForce[2] = forceWorld.z;
    out.HubMomentWorld[0] = hubMoment.x; out.HubMomentWorld[1] = hubMoment.y; out.HubMomentWorld[2] = hubMoment.z;
    out.ThrustN = totalThrust;
    out.AerodynamicTorqueNm = totalAeroTorque;
    out.ReactionTorqueNm = reactionTorqueY;
    out.RetreatingBladeStall = (stallCount > 0.0f) ? 1u : 0u;
    out.ConingAngleDeg = std::clamp(totalThrust / std::max(1000.0f, rotor.RotorInertiaKgM2 * 3.5f), 0.0f, 12.0f);
    out.FlappingPitchDeg = std::clamp(rotor.CyclicPitchDeg * 0.65f, -15.0f, 15.0f);
    out.FlappingRollDeg = std::clamp(rotor.CyclicRollDeg * 0.65f, -15.0f, 15.0f);
    out.BlurredDiskBlend = ComputeRotorVisualBlend(omega * kRadPerSecToRpm);
    (void)bodyAngularVelWorld;
    return out;
}

void StepRotorDynamics(RotorDiskModuleComponent& rotor,
                       float shaftDriveTorqueNm,
                       bool freewheelEngaged,
                       float dt,
                       const RotorBemtEvalResult& bemt) noexcept {
    if (rotor.IsSheared || dt <= 0.0f) return;
    const float inertia = std::max(0.5f, rotor.RotorInertiaKgM2);
    const float netTorque = (freewheelEngaged ? shaftDriveTorqueNm : 0.0f) - bemt.AerodynamicTorqueNm;
    rotor.AngularVelRadSec = std::clamp(rotor.AngularVelRadSec + (netTorque / inertia) * dt, 0.0f, 120.0f);
    rotor.BlurredDiskBlend = ComputeRotorVisualBlend(rotor.AngularVelRadSec * kRadPerSecToRpm);
}

bool SubmitRotorDiskProxyBatch(const Kite::SDK::ProceduralGeometryService* procGeo,
                               std::uint64_t owner,
                               std::uint64_t sceneId,
                               RotorDiskModuleComponent& rotor,
                               const Kite::SDK::Transform& bodyTransform) noexcept {
    if (!procGeo || !procGeo->UpsertInstancedBatch || rotor.BlurredDiskBlend <= 0.01f) return false;
    Kite::SDK::FoliageInstancePOD inst{};
    const Vec3 hubPos = Vec3{
        static_cast<float>(bodyTransform.Position[0]),
        static_cast<float>(bodyTransform.Position[1]),
        static_cast<float>(bodyTransform.Position[2])
    } + RotateQuat(bodyTransform.Rotation, { rotor.LocalOffset[0], rotor.LocalOffset[1], rotor.LocalOffset[2] });
    const float rScale = std::max(0.5f, rotor.RadiusMeters);
    const Vec3 rx = RotateQuat(bodyTransform.Rotation, { rScale, 0.0f, 0.0f });
    const Vec3 ry = RotateQuat(bodyTransform.Rotation, { 0.0f, 1.0f, 0.0f });
    const Vec3 rz = RotateQuat(bodyTransform.Rotation, { 0.0f, 0.0f, rScale });
    inst.TransformRow0[0] = rx.x; inst.TransformRow0[1] = ry.x; inst.TransformRow0[2] = rz.x; inst.TransformRow0[3] = hubPos.x;
    inst.TransformRow1[0] = rx.y; inst.TransformRow1[1] = ry.y; inst.TransformRow1[2] = rz.y; inst.TransformRow1[3] = hubPos.y;
    inst.TransformRow2[0] = rx.z; inst.TransformRow2[1] = ry.z; inst.TransformRow2[2] = rz.z; inst.TransformRow2[3] = hubPos.z;
    inst.ScaleBias = 1.0f;

    const char* meshPaths[1] = { rotor.BladeDiskMeshPath[0] ? rotor.BladeDiskMeshPath : "" };
    const float lodDists[1] = { 400.0f };
    Kite::SDK::InstancedBatchDescPOD desc{};
    desc.StructSize = sizeof(desc);
    desc.Version = Kite::SDK::Version;
    desc.SpeciesId = "kite.vehicle/RotorDiskProxy";
    desc.MaterialPath = rotor.BladeDiskMaterialPath[0] ? rotor.BladeDiskMaterialPath : nullptr;
    desc.MeshPaths = meshPaths;
    desc.LODDistances = lodDists;
    desc.LODCount = 1u;
    desc.Visible = 1u;
    desc.RenderFlags = Kite::SDK::kInstancedBatchFlagDisableNanite;
    desc.BoundsMin[0] = hubPos.x - rotor.RadiusMeters; desc.BoundsMin[1] = hubPos.y - 1.0f; desc.BoundsMin[2] = hubPos.z - rotor.RadiusMeters;
    desc.BoundsMax[0] = hubPos.x + rotor.RadiusMeters; desc.BoundsMax[1] = hubPos.y + 1.0f; desc.BoundsMax[2] = hubPos.z + rotor.RadiusMeters;
    desc.CullDistance = 600.0f;
    desc.Instances = &inst;
    desc.InstanceCount = 1u;
    return procGeo->UpsertInstancedBatch(procGeo->User, owner, sceneId, rotor.DiskProxyBatchId, &desc, &rotor.DiskProxyBatchId) ==
           Kite::SDK::ProceduralGeometryStatus::Ok;
}

bool RegisterRotorComponents(const Kite::SDK::RuntimeServices* runtime,
                             const Kite::SDK::PhysicsService* physics,
                             const Kite::SDK::EnvironmentService* envSvc,
                             const Kite::SDK::ProceduralGeometryService* procGeo,
                             std::uint64_t owner) noexcept {
    if (!runtime || !runtime->RegisterComponentEx) return false;
    s_Runtime = runtime;
    s_Physics = physics;
    s_Env = envSvc;
    s_ProcGeo = procGeo;
    s_Owner = owner;
    Kite::SDK::ComponentType desc{};
    desc.StructSize = Kite::SDK::kComponentTypeV2Size;
    desc.TypeId = kRotorDiskModuleTypeId;
    desc.Schema = kRotorSchemaVersion;
    desc.Required = false;
    desc.ContainsEntityReferences = true;
    desc.Create = &CreatePod<RotorDiskModuleComponent>;
    desc.Destroy = &DestroyPod<RotorDiskModuleComponent>;
    desc.UpdateBatch = &UpdateRotorsBatch;
    desc.PropertySchema = &kRotorSchema;
    desc.ExecutionOrder = kRotorPhaseExecutionOrder;
    return runtime->RegisterComponentEx(runtime->User, owner, &desc, &s_RotorHandle);
}

void UnregisterRotorState() noexcept {
    s_RotorHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_ProcGeo = nullptr;
    s_Env = nullptr;
    s_Physics = nullptr;
    s_Runtime = nullptr;
    s_Owner = 0u;
}

Kite::SDK::ComponentTypeHandle GetRotorDiskModuleHandle() noexcept { return s_RotorHandle; }

} // namespace KiteVehicle
