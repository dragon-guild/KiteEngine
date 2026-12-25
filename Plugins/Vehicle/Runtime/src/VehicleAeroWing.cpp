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

#include "KiteVehicle/VehicleAeroWing.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace KiteVehicle {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

const Kite::SDK::RuntimeServices* s_Runtime = nullptr;
const Kite::SDK::PhysicsService* s_Physics = nullptr;
const Kite::SDK::EnvironmentService* s_Env = nullptr;
std::uint64_t s_Owner = 0u;
Kite::SDK::ComponentTypeHandle s_WingHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_SurfaceHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_GearHandle = Kite::SDK::kInvalidComponentTypeHandle;

struct Vec3 { float x, y, z; };
inline Vec3 operator+(Vec3 a, Vec3 b) noexcept { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline Vec3 operator-(Vec3 a, Vec3 b) noexcept { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline Vec3 operator*(Vec3 a, float s) noexcept { return { a.x * s, a.y * s, a.z * s }; }
inline float Dot(Vec3 a, Vec3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(Vec3 a, Vec3 b) noexcept {
    return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
inline float LenSq(Vec3 a) noexcept { return Dot(a, a); }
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
inline float WrapAngleDeg180(float deg) noexcept {
    if (!std::isfinite(deg)) return 0.0f;
    float w = std::fmod(deg + 180.0f, 360.0f);
    if (w < 0.0f) w += 360.0f;
    return w - 180.0f;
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

const Kite::SDK::PropertyFieldDescPOD kWingFields[] = {
    KITE_SDK_FIELD(AeroWingModuleComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD_EX(AeroWingModuleComponent, AirfoilPreset, "AirfoilPreset", "Airfoil Preset", "Aero", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 0.0f, 4.0f, 1.0f, true),
    KITE_SDK_FIELD_EX(AeroWingModuleComponent, StripCount, "StripCount", "Strip Count", "Aero", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 2.0f, 8.0f, 1.0f, true),
    KITE_SDK_FIELD(AeroWingModuleComponent, SpanMeters, "SpanMeters", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroWingModuleComponent, RootChordMeters, "RootChordMeters", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroWingModuleComponent, TipChordMeters, "TipChordMeters", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroWingModuleComponent, IncidenceDeg, "IncidenceDeg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroWingModuleComponent, DihedralDeg, "DihedralDeg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroWingModuleComponent, OswaldEfficiency, "OswaldEfficiency", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroWingModuleComponent, BreakImpulseThreshold, "BreakImpulseThreshold", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroWingModuleComponent, LocalOffset, "LocalOffset", Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroWingModuleComponent, LocalRotation, "LocalRotation", Kite::SDK::PropertyKind::QuatWxyz, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroWingModuleComponent, ControlDeflectionRad, "ControlDeflectionRad", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroWingModuleComponent, PropwashVelocityMps, "PropwashVelocityMps", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroWingModuleComponent, HeightAboveGroundMeters, "HeightAboveGroundMeters", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroWingModuleComponent, LastLiftN, "LastLiftN", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(AeroWingModuleComponent, LastDragN, "LastDragN", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(AeroWingModuleComponent, LastMaxAoADeg, "LastMaxAoADeg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(AeroWingModuleComponent, IsStalling, "IsStalling", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(AeroWingModuleComponent, IsSheared, "IsSheared", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Replicated),
    KITE_SDK_FIELD(AeroWingModuleComponent, EnableGroundEffect, "EnableGroundEffect", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroWingModuleComponent, AirfoilAssetPath, "AirfoilAssetPath", Kite::SDK::PropertyKind::AssetPath, kAssetRefFlags),
};
const Kite::SDK::ComponentSchemaDescPOD kWingSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kAeroSchemaVersion,
    static_cast<std::uint32_t>(sizeof(AeroWingModuleComponent)),
    static_cast<std::uint32_t>(sizeof(kWingFields) / sizeof(kWingFields[0])), kWingFields
};

const Kite::SDK::PropertyFieldDescPOD kSurfaceFields[] = {
    KITE_SDK_FIELD(ControlSurfaceModuleComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(ControlSurfaceModuleComponent, TargetWingEntity, "TargetWingEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(ControlSurfaceModuleComponent, Kind, "Kind", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSurfaceModuleComponent, MaxDeflectionDeg, "MaxDeflectionDeg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSurfaceModuleComponent, AuthoritySign, "AuthoritySign", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSurfaceModuleComponent, TrimOffset, "TrimOffset", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSurfaceModuleComponent, CurrentDeflectionRad, "CurrentDeflectionRad", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(ControlSurfaceModuleComponent, InvertInput, "InvertInput", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
};
const Kite::SDK::ComponentSchemaDescPOD kSurfaceSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kAeroSchemaVersion,
    static_cast<std::uint32_t>(sizeof(ControlSurfaceModuleComponent)),
    static_cast<std::uint32_t>(sizeof(kSurfaceFields) / sizeof(kSurfaceFields[0])), kSurfaceFields
};

const Kite::SDK::PropertyFieldDescPOD kGearFields[] = {
    KITE_SDK_FIELD(LandingGearModuleComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(LandingGearModuleComponent, Kind, "Kind", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(LandingGearModuleComponent, Retractable, "Retractable", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(LandingGearModuleComponent, IsRetracted, "IsRetracted", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Replicated),
    KITE_SDK_FIELD(LandingGearModuleComponent, OnSurface, "OnSurface", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(LandingGearModuleComponent, FloatVolumeM3, "FloatVolumeM3", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(LandingGearModuleComponent, FloatHalfHeight, "FloatHalfHeight", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(LandingGearModuleComponent, FloatBeamMeters, "FloatBeamMeters", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(LandingGearModuleComponent, StepPlaningSpeedMps, "StepPlaningSpeedMps", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(LandingGearModuleComponent, DeployedDragCoeff, "DeployedDragCoeff", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(LandingGearModuleComponent, LocalOffset, "LocalOffset", Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
};
const Kite::SDK::ComponentSchemaDescPOD kGearSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kAeroSchemaVersion,
    static_cast<std::uint32_t>(sizeof(LandingGearModuleComponent)),
    static_cast<std::uint32_t>(sizeof(kGearFields) / sizeof(kGearFields[0])), kGearFields
};

void UpdateAeroWingsBatch(void*, void* const* instances, const Kite::SDK::EntityRef* entities,
                          std::uint32_t count, Kite::SDK::Phase phase, float) noexcept {
    if (phase != Kite::SDK::Phase::FixedControls || !instances || !entities || count == 0u ||
        !s_Physics || !s_Physics->AddForceAtPosition || !s_Physics->GetLinearVelocity ||
        !s_Physics->GetAngularVelocity || !s_Runtime || !s_Runtime->GetTransform) {
        return;
    }
    const std::uint64_t sceneId = entities[0].Scene;
    for (std::uint32_t i = 0u; i < count; ++i) {
        auto* wing = static_cast<AeroWingModuleComponent*>(instances[i]);
        if (!wing || wing->IsSheared || wing->AssemblyRootEntity == 0u) continue;
        const Kite::SDK::EntityRef rootRef{ sceneId, wing->AssemblyRootEntity };
        Kite::SDK::Transform xform{};
        if (!s_Runtime->GetTransform(s_Runtime->User, s_Owner, rootRef, &xform)) continue;
        float linVel[3]{}, angVel[3]{};
        if (s_Physics->GetLinearVelocity(s_Physics->User, s_Owner, rootRef, linVel) != Kite::SDK::PhysicsStatus::Ok) continue;
        s_Physics->GetAngularVelocity(s_Physics->User, s_Owner, rootRef, angVel);
        const float pos[3] = { static_cast<float>(xform.Position[0]), static_cast<float>(xform.Position[1]), static_cast<float>(xform.Position[2]) };
        const float zeroCom[3] = { 0.0f, 0.0f, 0.0f };
        const WingPanelEvalResult res = EvaluateWingStrips(
            *wing, pos, xform.Rotation, linVel, angVel, zeroCom, pos[1], s_Env, s_Owner, sceneId);
        wing->LastLiftN = res.TotalLiftN;
        wing->LastDragN = res.TotalDragN;
        wing->LastMaxAoADeg = res.MaxAoADeg;
        wing->IsStalling = res.IsStalling;
        if (res.ExceededBreakLoad) {
            wing->IsSheared = 1u;
            continue;
        }
        for (std::uint32_t s = 0u; s < res.StripCount; ++s) {
            s_Physics->AddForceAtPosition(s_Physics->User, s_Owner, rootRef,
                                          res.Strips[s].WorldForce, res.Strips[s].WorldPosition);
        }
    }
}

bool RegisterAeroType(const char* typeId,
                      const Kite::SDK::ComponentSchemaDescPOD* schema,
                      void* createFn,
                      void* destroyFn,
                      void (*updateBatch)(void*, void* const*, const Kite::SDK::EntityRef*, std::uint32_t, Kite::SDK::Phase, float),
                      Kite::SDK::ComponentTypeHandle* outHandle) noexcept {
    Kite::SDK::ComponentType desc{};
    desc.StructSize = Kite::SDK::kComponentTypeV2Size;
    desc.TypeId = typeId;
    desc.Schema = kAeroSchemaVersion;
    desc.Required = false;
    desc.ContainsEntityReferences = true;
    desc.Create = reinterpret_cast<decltype(desc.Create)>(createFn);
    desc.Destroy = reinterpret_cast<decltype(desc.Destroy)>(destroyFn);
    desc.UpdateBatch = updateBatch;
    desc.PropertySchema = schema;
    desc.ExecutionOrder = kAeroPhaseExecutionOrder;
    return s_Runtime->RegisterComponentEx(s_Runtime->User, s_Owner, &desc, outHandle);
}

} // namespace

IsaAtmosphereState EvaluateIsaAtmosphere(float altitudeMeters) noexcept {
    const float h = std::clamp(std::isfinite(altitudeMeters) ? altitudeMeters : 0.0f, -500.0f, 50000.0f);
    IsaAtmosphereState s{};
    if (h <= 11000.0f) {
        const float factor = std::max(0.01f, 1.0f - 2.25577e-5f * h);
        s.TemperatureK = 288.15f - 0.0065f * h;
        s.DensityKgM3 = 1.225f * std::pow(factor, 4.25588f);
        s.PressurePa = 101325.0f * std::pow(factor, 5.25588f);
    } else {
        const float dh = h - 11000.0f;
        s.TemperatureK = 216.65f;
        const float expTerm = std::exp(-dh / 6341.62f);
        s.DensityKgM3 = 0.363918f * expTerm;
        s.PressurePa = 22632.1f * expTerm;
    }
    s.SpeedOfSoundMps = std::sqrt(1.4f * 287.05287f * std::max(100.0f, s.TemperatureK));
    return s;
}

void SampleAirfoilPolarPreset(AirfoilPresetKind preset,
                              float alphaDeg,
                              float mach,
                              float flapRad,
                              float& outCl,
                              float& outCd,
                              float& outCm) noexcept {
    float stallDeg = 16.0f, flapSlope = 1.25f, machCrit = 0.70f, zla = -2.1f;
    float clSlope = 5.8f, clMax = 1.62f, cdMin = 0.009f, cdFlat = 1.32f, cm0 = -0.045f;
    switch (preset) {
        case AirfoilPresetKind::NACA_0012:
            stallDeg = 15.0f; flapSlope = 1.10f; machCrit = 0.72f; zla = 0.0f;
            clSlope = 5.7f; clMax = 1.45f; cdMin = 0.008f; cdFlat = 1.28f; cm0 = 0.0f;
            break;
        case AirfoilPresetKind::Clark_Y:
            stallDeg = 17.0f; flapSlope = 1.35f; machCrit = 0.65f; zla = -3.5f;
            clSlope = 5.9f; clMax = 1.78f; cdMin = 0.011f; cdFlat = 1.36f; cm0 = -0.065f;
            break;
        case AirfoilPresetKind::Delta_Supersonic:
            stallDeg = 22.0f; flapSlope = 0.90f; machCrit = 0.92f; zla = 0.0f;
            clSlope = 3.2f; clMax = 1.18f; cdMin = 0.014f; cdFlat = 1.18f; cm0 = 0.0f;
            break;
        case AirfoilPresetKind::Rotor_NACA_23012:
            stallDeg = 15.5f; flapSlope = 1.05f; machCrit = 0.78f; zla = -1.2f;
            clSlope = 6.0f; clMax = 1.56f; cdMin = 0.0075f; cdFlat = 1.26f; cm0 = -0.012f;
            break;
        case AirfoilPresetKind::NACA_2412:
        default:
            break;
    }

    const float a = WrapAngleDeg180(alphaDeg);
    const float effRad = (a - zla) * kDegToRad;
    const float absEff = std::fabs(a - zla);
    const float linCl = std::clamp(clSlope * std::sin(effRad), -clMax, clMax);
    const float flatCl = 1.05f * std::sin(2.0f * effRad);
    const float stallSpan = std::max(4.0f, stallDeg * 0.45f);
    const float blend = std::clamp((absEff - stallDeg) / stallSpan, 0.0f, 1.0f);
    float cl = linCl * (1.0f - blend) + flatCl * blend;
    const float sinA = std::sin(effRad);
    float cd = std::max(0.002f, cdMin + (cdFlat - cdMin) * sinA * sinA + blend * 0.14f * std::fabs(sinA));
    float cm = cm0 - 0.12f * sinA * blend - 0.03f * sinA;

    const float flapEff = std::clamp(1.0f - (std::fabs(a) - stallDeg) / 25.0f, 0.15f, 1.0f);
    cl += flapSlope * flapRad * flapEff;
    cd += 0.045f * flapRad * flapRad + 0.02f * std::fabs(flapRad);
    cm -= 0.14f * flapRad * flapEff;

    const float m = std::clamp(std::isfinite(mach) ? mach : 0.0f, 0.0f, 2.5f);
    const float pgDenom = (m < 0.85f) ? std::sqrt(std::max(0.25f, 1.0f - m * m))
                                      : std::sqrt(std::max(0.25f, m * m - 1.0f));
    cl *= std::clamp(1.0f / pgDenom, 1.0f, 1.65f);
    if (m > machCrit) {
        const float dm = std::min(m - machCrit, 0.6f);
        cd += 0.85f * dm * dm;
    }

    outCl = std::isfinite(cl) ? cl : 0.0f;
    outCd = (std::isfinite(cd) && cd >= 0.0f) ? cd : 0.02f;
    outCm = std::isfinite(cm) ? cm : 0.0f;
}

WingPanelEvalResult EvaluateWingStrips(const AeroWingModuleComponent& wing,
                                       const float bodyWorldPos[3],
                                       const float bodyWorldRotWxyz[4],
                                       const float bodyLinearVelWorld[3],
                                       const float bodyAngularVelWorld[3],
                                       const float comLocalOffset[3],
                                       float altitudeMeters,
                                       const Kite::SDK::EnvironmentService* envSvc,
                                       std::uint64_t owner,
                                       std::uint64_t sceneId) noexcept {
    WingPanelEvalResult out{};
    if (wing.IsSheared) return out;
    const std::uint32_t count = std::clamp(wing.StripCount, 2u, kMaxWingStrips);
    out.StripCount = count;
    const float span = std::max(0.25f, wing.SpanMeters);
    const float rootC = std::max(0.1f, wing.RootChordMeters);
    const float tipC = std::max(0.05f, wing.TipChordMeters);
    const float meanChord = 0.5f * (rootC + tipC);
    const float aspectRatio = std::max(0.5f, span / meanChord);
    const float e = std::clamp(wing.OswaldEfficiency, 0.2f, 1.0f);
    const float stripSpan = span / static_cast<float>(count);
    const IsaAtmosphereState isa = EvaluateIsaAtmosphere(altitudeMeters);

    float panelRot[4]{ 1.0f, 0.0f, 0.0f, 0.0f };
    MulQuat(bodyWorldRotWxyz, wing.LocalRotation, panelRot);
    // Apply nose-up incidence around +X (-angle rotates +Z fwd toward +Y up in right-handed basis).
    const float incHalf = -0.5f * wing.IncidenceDeg * kDegToRad;
    const float incQ[4] = { std::cos(incHalf), std::sin(incHalf), 0.0f, 0.0f };
    float stripRot[4]{ 1.0f, 0.0f, 0.0f, 0.0f };
    MulQuat(panelRot, incQ, stripRot);

    const Vec3 right = RotateQuat(stripRot, { 1.0f, 0.0f, 0.0f });
    const Vec3 up = RotateQuat(stripRot, { 0.0f, 1.0f, 0.0f });
    const Vec3 fwd = RotateQuat(stripRot, { 0.0f, 0.0f, 1.0f });
    const Vec3 bodyPos{ bodyWorldPos[0], bodyWorldPos[1], bodyWorldPos[2] };
    const Vec3 linVel{ bodyLinearVelWorld[0], bodyLinearVelWorld[1], bodyLinearVelWorld[2] };
    const Vec3 angVel{ bodyAngularVelWorld[0], bodyAngularVelWorld[1], bodyAngularVelWorld[2] };
    const Vec3 comWorld = bodyPos + RotateQuat(bodyWorldRotWxyz, { comLocalOffset[0], comLocalOffset[1], comLocalOffset[2] });
    const Vec3 panelCenterOffset = RotateQuat(bodyWorldRotWxyz, { wing.LocalOffset[0], wing.LocalOffset[1], wing.LocalOffset[2] });
    const float dihTan = std::tan(wing.DihedralDeg * kDegToRad);

    float stripPosFlat[kMaxWingStrips * 3u]{};
    float windVelFlat[kMaxWingStrips * 3u]{};
    for (std::uint32_t k = 0u; k < count; ++k) {
        const float u = (static_cast<float>(k) + 0.5f) / static_cast<float>(count);
        const float localX = (u - 0.5f) * span;
        const float localY = std::fabs(localX) * dihTan;
        const float chord = rootC + (tipC - rootC) * u;
        const Vec3 wp = bodyPos + panelCenterOffset + right * localX + up * localY + fwd * (0.25f * chord);
        stripPosFlat[k * 3u + 0u] = wp.x;
        stripPosFlat[k * 3u + 1u] = wp.y;
        stripPosFlat[k * 3u + 2u] = wp.z;
    }

    if (envSvc && envSvc->BatchSampleWind && sceneId != 0u) {
        envSvc->BatchSampleWind(envSvc->User, owner, sceneId, stripPosFlat, windVelFlat, count, 0xFFFFFFFFu);
    }

    // Wieselsberger ground effect factor on induced drag.
    float geFactor = 1.0f;
    if (wing.EnableGroundEffect && wing.HeightAboveGroundMeters < span) {
        const float hb = std::max(0.05f, wing.HeightAboveGroundMeters / span);
        const float term = 16.0f * hb;
        geFactor = (term * term) / (1.0f + term * term);
    }

    const AirfoilPresetKind preset = static_cast<AirfoilPresetKind>(std::min(wing.AirfoilPreset, 4u));
    const float stallThresh = (preset == AirfoilPresetKind::Delta_Supersonic) ? 22.0f : 15.5f;

    for (std::uint32_t k = 0u; k < count; ++k) {
        const float u = (static_cast<float>(k) + 0.5f) / static_cast<float>(count);
        const float chord = rootC + (tipC - rootC) * u;
        const float area = chord * stripSpan;
        const Vec3 wp{ stripPosFlat[k * 3u + 0u], stripPosFlat[k * 3u + 1u], stripPosFlat[k * 3u + 2u] };
        const Vec3 r = wp - comWorld;
        const Vec3 wind{ windVelFlat[k * 3u + 0u], windVelFlat[k * 3u + 1u], windVelFlat[k * 3u + 2u] };
        // Relative velocity of wing through air (plus axial propwash slipstream from upstream propeller).
        const Vec3 vAir = (linVel + Cross(angVel, r)) - wind + fwd * wing.PropwashVelocityMps;
        const float vFwd = Dot(vAir, fwd);
        const float vUp = Dot(vAir, up);
        const float vPlaneSq = vFwd * vFwd + vUp * vUp;
        if (vPlaneSq < 1e-4f) continue;

        const float speed = std::sqrt(vPlaneSq);
        const float mach = speed / std::max(100.0f, isa.SpeedOfSoundMps);
        // Positive AoA when air comes from below (+vUp negative relative to wing moving down -> -vUp).
        const float alphaDeg = std::atan2(-vUp, vFwd) * kRadToDeg;
        float cl = 0.0f, cd0 = 0.0f, cm = 0.0f;
        SampleAirfoilPolarPreset(preset, alphaDeg, mach, wing.ControlDeflectionRad, cl, cd0, cm);
        const float cdi = ((cl * cl) / (kPi * e * aspectRatio)) * geFactor;
        const float cd = cd0 + cdi;
        const float qDyn = 0.5f * isa.DensityKgM3 * vPlaneSq * area;
        const float liftN = qDyn * cl;
        const float dragN = qDyn * cd;
        const float momentNm = qDyn * chord * cm;

        const Vec3 dragDir = (fwd * (-vFwd) + up * (-vUp)) * (1.0f / speed);
        const Vec3 liftDir = Cross(right, dragDir);
        const Vec3 force = liftDir * liftN + dragDir * dragN;
        const Vec3 torque = Cross(r, force) + right * momentNm;

        auto& sf = out.Strips[k];
        sf.WorldForce[0] = force.x; sf.WorldForce[1] = force.y; sf.WorldForce[2] = force.z;
        sf.WorldPosition[0] = wp.x; sf.WorldPosition[1] = wp.y; sf.WorldPosition[2] = wp.z;
        sf.AlphaDeg = alphaDeg;
        sf.LiftN = liftN;
        sf.DragN = dragN;
        sf.MomentNm = momentNm;
        sf.IsStalling = (std::fabs(alphaDeg) >= stallThresh) ? 1u : 0u;

        out.TotalForce[0] += force.x; out.TotalForce[1] += force.y; out.TotalForce[2] += force.z;
        out.TotalTorqueAboutCoM[0] += torque.x; out.TotalTorqueAboutCoM[1] += torque.y; out.TotalTorqueAboutCoM[2] += torque.z;
        out.TotalLiftN += liftN;
        out.TotalDragN += dragN;
        out.BendingForceN += std::fabs(liftN);
        if (std::fabs(alphaDeg) > std::fabs(out.MaxAoADeg)) out.MaxAoADeg = alphaDeg;
        if (sf.IsStalling) out.IsStalling = 1u;
    }

    if (wing.BreakImpulseThreshold > 0.0f && out.BendingForceN >= wing.BreakImpulseThreshold) {
        out.ExceededBreakLoad = 1u;
    }
    return out;
}

bool RegisterAeroWingComponents(const Kite::SDK::RuntimeServices* runtime,
                                const Kite::SDK::PhysicsService* physics,
                                const Kite::SDK::EnvironmentService* envSvc,
                                std::uint64_t owner) noexcept {
    if (!runtime || !runtime->RegisterComponentEx) return false;
    s_Runtime = runtime;
    s_Physics = physics;
    s_Env = envSvc;
    s_Owner = owner;
    return RegisterAeroType(kAeroWingModuleTypeId, &kWingSchema,
                            reinterpret_cast<void*>(&CreatePod<AeroWingModuleComponent>),
                            reinterpret_cast<void*>(&DestroyPod<AeroWingModuleComponent>),
                            &UpdateAeroWingsBatch, &s_WingHandle) &&
           RegisterAeroType(kControlSurfaceModuleTypeId, &kSurfaceSchema,
                            reinterpret_cast<void*>(&CreatePod<ControlSurfaceModuleComponent>),
                            reinterpret_cast<void*>(&DestroyPod<ControlSurfaceModuleComponent>),
                            nullptr, &s_SurfaceHandle) &&
           RegisterAeroType(kLandingGearModuleTypeId, &kGearSchema,
                            reinterpret_cast<void*>(&CreatePod<LandingGearModuleComponent>),
                            reinterpret_cast<void*>(&DestroyPod<LandingGearModuleComponent>),
                            nullptr, &s_GearHandle);
}

void UnregisterAeroWingState() noexcept {
    s_WingHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_SurfaceHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_GearHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_Env = nullptr;
    s_Physics = nullptr;
    s_Runtime = nullptr;
    s_Owner = 0u;
}

Kite::SDK::ComponentTypeHandle GetAeroWingModuleHandle() noexcept { return s_WingHandle; }
Kite::SDK::ComponentTypeHandle GetControlSurfaceModuleHandle() noexcept { return s_SurfaceHandle; }
Kite::SDK::ComponentTypeHandle GetLandingGearModuleHandle() noexcept { return s_GearHandle; }

} // namespace KiteVehicle
