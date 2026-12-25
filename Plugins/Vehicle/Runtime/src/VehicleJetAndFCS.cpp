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

#include "KiteVehicle/VehicleJetAndFCS.hpp"
#include "KiteVehicle/VehicleAeroWing.hpp"

#include <algorithm>
#include <cmath>

namespace KiteVehicle {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRpmToRadPerSec = (2.0f * kPi) / 60.0f;

const Kite::SDK::RuntimeServices* s_Runtime = nullptr;
const Kite::SDK::PhysicsService* s_Physics = nullptr;
std::uint64_t s_Owner = 0u;
Kite::SDK::ComponentTypeHandle s_PropHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_JetHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_FcsHandle = Kite::SDK::kInvalidComponentTypeHandle;

struct Vec3 { float x, y, z; };
inline Vec3 operator+(Vec3 a, Vec3 b) noexcept { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline Vec3 operator*(Vec3 a, float s) noexcept { return { a.x * s, a.y * s, a.z * s }; }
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
void* CreatePod(void*, Kite::SDK::EntityRef, const char*, std::uint32_t) noexcept { return new T{}; }
template <typename T>
void DestroyPod(void*, void* ptr) noexcept { delete static_cast<T*>(ptr); }

constexpr std::uint32_t kEntityRefFlags = Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::EntityRef;

const Kite::SDK::PropertyFieldDescPOD kPropFields[] = {
    KITE_SDK_FIELD(AeroPropellerModuleComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(AeroPropellerModuleComponent, DriveInputEntity, "DriveInputEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD_EX(AeroPropellerModuleComponent, PitchMode, "PitchMode", "Pitch Mode", "Propeller", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 0.0f, 3.0f, 1.0f, true),
    KITE_SDK_FIELD(AeroPropellerModuleComponent, BladeCount, "BladeCount", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroPropellerModuleComponent, RadiusMeters, "RadiusMeters", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroPropellerModuleComponent, BladePitchDeg, "BladePitchDeg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroPropellerModuleComponent, TargetRpm, "TargetRpm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroPropellerModuleComponent, CurrentRpm, "CurrentRpm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(AeroPropellerModuleComponent, Efficiency, "Efficiency", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroPropellerModuleComponent, LocalOffset, "LocalOffset", Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroPropellerModuleComponent, LocalRotation, "LocalRotation", Kite::SDK::PropertyKind::QuatWxyz, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AeroPropellerModuleComponent, LastThrustN, "LastThrustN", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(AeroPropellerModuleComponent, LastPropwashMps, "LastPropwashMps", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
};
const Kite::SDK::ComponentSchemaDescPOD kPropSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kPropulsionSchemaVersion,
    static_cast<std::uint32_t>(sizeof(AeroPropellerModuleComponent)),
    static_cast<std::uint32_t>(sizeof(kPropFields) / sizeof(kPropFields[0])), kPropFields
};

const Kite::SDK::PropertyFieldDescPOD kJetFields[] = {
    KITE_SDK_FIELD(JetTurbineModuleComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(JetTurbineModuleComponent, FuelTankEntity, "FuelTankEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD_EX(JetTurbineModuleComponent, Kind, "Kind", "Jet Kind", "Jet", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 0.0f, 2.0f, 1.0f, true),
    KITE_SDK_FIELD(JetTurbineModuleComponent, MaxDryThrustN, "MaxDryThrustN", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(JetTurbineModuleComponent, AfterburnerThrustMultiplier, "AfterburnerThrustMultiplier", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(JetTurbineModuleComponent, SpoolUpTimeSec, "SpoolUpTimeSec", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(JetTurbineModuleComponent, SpoolDownTimeSec, "SpoolDownTimeSec", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(JetTurbineModuleComponent, DryFuelBurnRate, "DryFuelBurnRate", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(JetTurbineModuleComponent, MaxGimbalDeg, "MaxGimbalDeg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(JetTurbineModuleComponent, ThrottleInput, "ThrottleInput", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(JetTurbineModuleComponent, AfterburnerActive, "AfterburnerActive", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(JetTurbineModuleComponent, SpoolFraction, "SpoolFraction", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Replicated),
    KITE_SDK_FIELD(JetTurbineModuleComponent, LastThrustN, "LastThrustN", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(JetTurbineModuleComponent, LocalOffset, "LocalOffset", Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(JetTurbineModuleComponent, IsRunning, "IsRunning", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
};
const Kite::SDK::ComponentSchemaDescPOD kJetSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kPropulsionSchemaVersion,
    static_cast<std::uint32_t>(sizeof(JetTurbineModuleComponent)),
    static_cast<std::uint32_t>(sizeof(kJetFields) / sizeof(kJetFields[0])), kJetFields
};

const Kite::SDK::PropertyFieldDescPOD kFcsFields[] = {
    KITE_SDK_FIELD(FlightControlComputerComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD_EX(FlightControlComputerComponent, Mode, "Mode", "FCS Mode", "FCS", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 0.0f, 2.0f, 1.0f, true),
    KITE_SDK_FIELD_EX(FlightControlComputerComponent, FidelityTier, "FidelityTier", "Aero LOD", "FCS", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 0.0f, 2.0f, 1.0f, true),
    KITE_SDK_FIELD(FlightControlComputerComponent, RateKp, "RateKp", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(FlightControlComputerComponent, RateKd, "RateKd", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(FlightControlComputerComponent, AttitudeKp, "AttitudeKp", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(FlightControlComputerComponent, AltitudeKp, "AltitudeKp", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(FlightControlComputerComponent, AltitudeKd, "AltitudeKd", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(FlightControlComputerComponent, OutPitchCmd, "OutPitchCmd", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(FlightControlComputerComponent, OutRollCmd, "OutRollCmd", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(FlightControlComputerComponent, OutYawCmd, "OutYawCmd", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(FlightControlComputerComponent, OutCollectiveCmd, "OutCollectiveCmd", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
};
const Kite::SDK::ComponentSchemaDescPOD kFcsSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kPropulsionSchemaVersion,
    static_cast<std::uint32_t>(sizeof(FlightControlComputerComponent)),
    static_cast<std::uint32_t>(sizeof(kFcsFields) / sizeof(kFcsFields[0])), kFcsFields
};

void UpdateJetsBatch(void*, void* const* instances, const Kite::SDK::EntityRef* entities,
                     std::uint32_t count, Kite::SDK::Phase phase, float dt) noexcept {
    if (phase != Kite::SDK::Phase::FixedControls || !instances || !entities || count == 0u ||
        !s_Runtime || !s_Runtime->GetTransform || !s_Physics || !s_Physics->AddForceAtPosition ||
        !s_Physics->GetLinearVelocity) {
        return;
    }
    const std::uint64_t sceneId = entities[0].Scene;
    for (std::uint32_t i = 0u; i < count; ++i) {
        auto* jet = static_cast<JetTurbineModuleComponent*>(instances[i]);
        if (!jet || jet->AssemblyRootEntity == 0u) continue;
        const Kite::SDK::EntityRef rootRef{ sceneId, jet->AssemblyRootEntity };
        Kite::SDK::Transform xform{};
        if (!s_Runtime->GetTransform(s_Runtime->User, s_Owner, rootRef, &xform)) continue;
        float linVel[3]{};
        if (s_Physics->GetLinearVelocity(s_Physics->User, s_Owner, rootRef, linVel) != Kite::SDK::PhysicsStatus::Ok) continue;
        const float speed = std::sqrt(linVel[0] * linVel[0] + linVel[1] * linVel[1] + linVel[2] * linVel[2]);
        const JetEvalResult res = EvaluateJetTurbine(*jet, xform.Rotation, speed, static_cast<float>(xform.Position[1]), dt);
        if (std::fabs(res.ThrustN) > 0.1f) {
            const Vec3 wp = Vec3{ static_cast<float>(xform.Position[0]), static_cast<float>(xform.Position[1]), static_cast<float>(xform.Position[2]) } +
                            RotateQuat(xform.Rotation, { jet->LocalOffset[0], jet->LocalOffset[1], jet->LocalOffset[2] });
            const float wp3[3] = { wp.x, wp.y, wp.z };
            s_Physics->AddForceAtPosition(s_Physics->User, s_Owner, rootRef, res.WorldForce, wp3);
        }
    }
}

bool RegisterPropType(const char* typeId,
                      const Kite::SDK::ComponentSchemaDescPOD* schema,
                      void* createFn,
                      void* destroyFn,
                      void (*updateBatch)(void*, void* const*, const Kite::SDK::EntityRef*, std::uint32_t, Kite::SDK::Phase, float),
                      Kite::SDK::ComponentTypeHandle* outHandle) noexcept {
    Kite::SDK::ComponentType desc{};
    desc.StructSize = Kite::SDK::kComponentTypeV2Size;
    desc.TypeId = typeId;
    desc.Schema = kPropulsionSchemaVersion;
    desc.Required = false;
    desc.ContainsEntityReferences = true;
    desc.Create = reinterpret_cast<decltype(desc.Create)>(createFn);
    desc.Destroy = reinterpret_cast<decltype(desc.Destroy)>(destroyFn);
    desc.UpdateBatch = updateBatch;
    desc.PropertySchema = schema;
    desc.ExecutionOrder = kPropulsionPhaseExecutionOrder;
    return s_Runtime->RegisterComponentEx(s_Runtime->User, s_Owner, &desc, outHandle);
}

} // namespace

PropellerEvalResult EvaluateAeroPropeller(AeroPropellerModuleComponent& prop,
                                          float forwardAirspeedMps,
                                          float altitudeMeters,
                                          float dt) noexcept {
    PropellerEvalResult out{};
    const IsaAtmosphereState isa = EvaluateIsaAtmosphere(altitudeMeters);
    const float r = std::max(0.2f, prop.RadiusMeters);
    const float d = 2.0f * r;
    const float area = kPi * r * r;
    const float omega = std::max(0.0f, prop.CurrentRpm * kRpmToRadPerSec);
    const float v = std::max(0.0f, forwardAirspeedMps);
    const PropellerPitchMode mode = static_cast<PropellerPitchMode>(std::min(prop.PitchMode, 3u));

    float pitchDeg = prop.BladePitchDeg;
    if (mode == PropellerPitchMode::Feather) {
        pitchDeg = 85.0f;
        out.ThrustN = -0.02f * isa.DensityKgM3 * v * v * area; // Minimal feathered drag
        out.PropwashMps = 0.0f;
        out.ShaftLoadTorqueNm = 0.5f;
        out.UpdatedPitchDeg = pitchDeg;
        prop.BladePitchDeg = pitchDeg;
        prop.LastThrustN = out.ThrustN;
        prop.LastPropwashMps = 0.0f;
        prop.LastShaftLoadTorqueNm = out.ShaftLoadTorqueNm;
        return out;
    }

    if (mode == PropellerPitchMode::ConstantSpeedGovernor) {
        const float rpmErr = prop.CurrentRpm - std::max(400.0f, prop.TargetRpm);
        pitchDeg = std::clamp(pitchDeg + rpmErr * 0.05f * std::max(0.001f, dt) * 60.0f, 8.0f, 55.0f);
    } else if (mode == PropellerPitchMode::ReverseBeta) {
        pitchDeg = -18.0f;
    }

    const float vTip = omega * r;
    const float vPitch = (omega / (2.0f * kPi)) * (d * std::tan(std::clamp(pitchDeg, -30.0f, 65.0f) * kDegToRad));
    const float deltaV = vPitch - v;
    const float eff = std::clamp(prop.Efficiency, 0.3f, 0.96f);
    const float thrust = isa.DensityKgM3 * area * eff * deltaV * std::max(std::fabs(vPitch), std::fabs(v) + 2.0f) * 0.25f;
    const float loadTorque = std::max(1.0f, (std::fabs(thrust) * std::max(2.0f, std::fabs(vPitch))) / std::max(10.0f, omega));
    const float propwash = std::max(0.0f, deltaV * 0.65f);

    out.ThrustN = thrust;
    out.PropwashMps = propwash;
    out.ShaftLoadTorqueNm = loadTorque;
    out.UpdatedPitchDeg = pitchDeg;
    prop.BladePitchDeg = pitchDeg;
    prop.LastThrustN = thrust;
    prop.LastPropwashMps = propwash;
    prop.LastShaftLoadTorqueNm = loadTorque;
    (void)vTip;
    return out;
}

JetEvalResult EvaluateJetTurbine(JetTurbineModuleComponent& jet,
                                 const float bodyWorldRotWxyz[4],
                                 float forwardAirspeedMps,
                                 float altitudeMeters,
                                 float dt) noexcept {
    JetEvalResult out{};
    const float targetSpool = jet.IsRunning ? std::clamp(jet.ThrottleInput, 0.0f, 1.0f) : 0.0f;
    const float tau = (targetSpool >= jet.SpoolFraction)
        ? std::max(0.05f, jet.SpoolUpTimeSec) : std::max(0.05f, jet.SpoolDownTimeSec);
    const float alpha = std::clamp(std::max(0.0f, dt) / tau, 0.0f, 1.0f);
    jet.SpoolFraction += (targetSpool - jet.SpoolFraction) * alpha;
    out.UpdatedSpool = jet.SpoolFraction;

    const IsaAtmosphereState isa = EvaluateIsaAtmosphere(altitudeMeters);
    const float densityLapse = std::pow(std::clamp(isa.DensityKgM3 / 1.225f, 0.05f, 1.2f), 0.72f);
    const float mach = std::fabs(forwardAirspeedMps) / std::max(100.0f, isa.SpeedOfSoundMps);
    const float machFactor = 1.0f + 0.18f * std::min(mach, 1.5f);

    const float abAllowed = (jet.Kind == static_cast<std::uint32_t>(JetEngineKind::AfterburningTurbofan) &&
                             jet.SpoolFraction > 0.85f) ? std::clamp(jet.AfterburnerActive, 0.0f, 1.0f) : 0.0f;
    const float abThrustScale = 1.0f + abAllowed * (std::max(1.0f, jet.AfterburnerThrustMultiplier) - 1.0f);
    const float abFuelScale = 1.0f + abAllowed * (std::max(1.0f, jet.AfterburnerFuelMultiplier) - 1.0f);

    const float spoolThrust = std::pow(std::clamp(jet.SpoolFraction, 0.0f, 1.0f), 2.2f);
    out.ThrustN = jet.MaxDryThrustN * spoolThrust * densityLapse * machFactor * abThrustScale;
    out.FuelDemand = jet.DryFuelBurnRate * jet.SpoolFraction * densityLapse * abFuelScale;

    const float maxG = std::clamp(jet.MaxGimbalDeg, 0.0f, 45.0f);
    const float gp = std::clamp(jet.GimbalPitchDeg, -maxG, maxG) * kDegToRad;
    const float gy = std::clamp(jet.GimbalYawDeg, -maxG, maxG) * kDegToRad;
    const Vec3 localDir{ std::sin(gy) * std::cos(gp), std::sin(gp), std::cos(gp) * std::cos(gy) };
    float worldRot[4]{ 1.0f, 0.0f, 0.0f, 0.0f };
    MulQuat(bodyWorldRotWxyz, jet.LocalRotation, worldRot);
    const Vec3 worldDir = RotateQuat(worldRot, localDir);
    out.WorldForce[0] = worldDir.x * out.ThrustN;
    out.WorldForce[1] = worldDir.y * out.ThrustN;
    out.WorldForce[2] = worldDir.z * out.ThrustN;

    jet.LastThrustN = out.ThrustN;
    jet.LastFuelDemand = out.FuelDemand;
    return out;
}

void StepFlightControlComputer(FlightControlComputerComponent& fcs,
                               float pitchRad,
                               float rollRad,
                               float altitudeMeters,
                               const float angularVelLocal[3],
                               float verticalVelMps,
                               float pilotPitch,
                               float pilotRoll,
                               float pilotYaw,
                               float pilotCollective) noexcept {
    const FlightControlMode mode = static_cast<FlightControlMode>(std::min(fcs.Mode, 2u));
    if (mode == FlightControlMode::RawMechanical) {
        fcs.OutPitchCmd = std::clamp(pilotPitch, -1.0f, 1.0f);
        fcs.OutRollCmd = std::clamp(pilotRoll, -1.0f, 1.0f);
        fcs.OutYawCmd = std::clamp(pilotYaw, -1.0f, 1.0f);
        fcs.OutCollectiveCmd = std::clamp(pilotCollective, 0.0f, 1.0f);
        return;
    }

    const float wx = angularVelLocal ? angularVelLocal[0] : 0.0f;
    const float wy = angularVelLocal ? angularVelLocal[1] : 0.0f;
    const float wz = angularVelLocal ? angularVelLocal[2] : 0.0f;

    if (mode == FlightControlMode::RateDampingSAS) {
        fcs.OutPitchCmd = std::clamp(pilotPitch - fcs.RateKp * wx * 0.25f, -1.0f, 1.0f);
        fcs.OutRollCmd = std::clamp(pilotRoll - fcs.RateKp * wz * 0.25f, -1.0f, 1.0f);
        fcs.OutYawCmd = std::clamp(pilotYaw - fcs.RateKp * wy * 0.25f, -1.0f, 1.0f);
        fcs.OutCollectiveCmd = std::clamp(pilotCollective, 0.0f, 1.0f);
        return;
    }

    // AttitudeAndHoverHold: outer attitude loop + inner rate damping + altitude hold.
    const float desiredPitch = fcs.TargetPitchRad + pilotPitch * 0.45f;
    const float desiredRoll = fcs.TargetRollRad + pilotRoll * 0.45f;
    const float pitchErr = desiredPitch - pitchRad;
    const float rollErr = desiredRoll - rollRad;
    const float altErr = fcs.TargetAltitudeMeters - altitudeMeters;
    fcs.OutPitchCmd = std::clamp(fcs.AttitudeKp * pitchErr - fcs.RateKd * wx, -1.0f, 1.0f);
    fcs.OutRollCmd = std::clamp(fcs.AttitudeKp * rollErr - fcs.RateKd * wz, -1.0f, 1.0f);
    fcs.OutYawCmd = std::clamp(pilotYaw - fcs.RateKp * wy * 0.25f, -1.0f, 1.0f);
    fcs.OutCollectiveCmd = std::clamp(pilotCollective + fcs.AltitudeKp * altErr * 0.1f - fcs.AltitudeKd * verticalVelMps * 0.1f, 0.0f, 1.0f);
}

void ComputeMultirotorMixer(const MultirotorMixerInput* rotors,
                            std::uint32_t rotorCount,
                            const float comLocal[3],
                            float baseCollective,
                            float pitchCmd,
                            float rollCmd,
                            float yawCmd,
                            float* outThrottles) noexcept {
    if (!rotors || !outThrottles || rotorCount == 0u) return;
    const std::uint32_t n = std::min(rotorCount, 16u);
    float rx[16]{}, rz[16]{};
    float sumRx2 = 0.0f, sumRz2 = 0.0f;
    float meanRx = 0.0f, meanRz = 0.0f;
    for (std::uint32_t i = 0u; i < n; ++i) {
        rx[i] = rotors[i].RotorPosLocal[0] - (comLocal ? comLocal[0] : 0.0f);
        rz[i] = rotors[i].RotorPosLocal[2] - (comLocal ? comLocal[2] : 0.0f);
        sumRx2 += rx[i] * rx[i];
        sumRz2 += rz[i] * rz[i];
        meanRx += rx[i];
        meanRz += rz[i];
    }
    meanRx /= static_cast<float>(n);
    meanRz /= static_cast<float>(n);

    // CoM-aware static hover trim biases so sum(T_i * rx_i) == 0 and sum(T_i * rz_i) == 0.
    const float trimX = (sumRx2 > 1e-4f) ? -(meanRx / (sumRx2 / static_cast<float>(n))) * baseCollective : 0.0f;
    const float trimZ = (sumRz2 > 1e-4f) ? -(meanRz / (sumRz2 / static_cast<float>(n))) * baseCollective : 0.0f;

    for (std::uint32_t i = 0u; i < n; ++i) {
        const float pitchMix = (sumRz2 > 1e-4f) ? (rz[i] * pitchCmd * 0.25f) : 0.0f;
        const float rollMix = (sumRx2 > 1e-4f) ? (-rx[i] * rollCmd * 0.25f) : 0.0f;
        const float yawMix = rotors[i].SpinSign * yawCmd * 0.2f;
        const float trim = rx[i] * trimX + rz[i] * trimZ;
        outThrottles[i] = std::clamp(baseCollective + trim + pitchMix + rollMix + yawMix, 0.0f, 1.0f);
    }
}

std::uint32_t ResolveAeroStripCountForTier(std::uint32_t requested, AeroFidelityTier tier) noexcept {
    switch (tier) {
        case AeroFidelityTier::Full: return std::clamp(requested, 2u, 8u);
        case AeroFidelityTier::Near: return 2u;
        case AeroFidelityTier::Far:
        default:                     return 1u;
    }
}

bool RegisterPropulsionAndFcsComponents(const Kite::SDK::RuntimeServices* runtime,
                                        const Kite::SDK::PhysicsService* physics,
                                        std::uint64_t owner) noexcept {
    if (!runtime || !runtime->RegisterComponentEx) return false;
    s_Runtime = runtime;
    s_Physics = physics;
    s_Owner = owner;
    return RegisterPropType(kAeroPropellerModuleTypeId, &kPropSchema,
                            reinterpret_cast<void*>(&CreatePod<AeroPropellerModuleComponent>),
                            reinterpret_cast<void*>(&DestroyPod<AeroPropellerModuleComponent>),
                            nullptr, &s_PropHandle) &&
           RegisterPropType(kJetTurbineModuleTypeId, &kJetSchema,
                            reinterpret_cast<void*>(&CreatePod<JetTurbineModuleComponent>),
                            reinterpret_cast<void*>(&DestroyPod<JetTurbineModuleComponent>),
                            &UpdateJetsBatch, &s_JetHandle) &&
           RegisterPropType(kFlightControlComputerTypeId, &kFcsSchema,
                            reinterpret_cast<void*>(&CreatePod<FlightControlComputerComponent>),
                            reinterpret_cast<void*>(&DestroyPod<FlightControlComputerComponent>),
                            nullptr, &s_FcsHandle);
}

void UnregisterPropulsionAndFcsState() noexcept {
    s_PropHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_JetHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_FcsHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_Physics = nullptr;
    s_Runtime = nullptr;
    s_Owner = 0u;
}

Kite::SDK::ComponentTypeHandle GetAeroPropellerModuleHandle() noexcept { return s_PropHandle; }
Kite::SDK::ComponentTypeHandle GetJetTurbineModuleHandle() noexcept { return s_JetHandle; }
Kite::SDK::ComponentTypeHandle GetFlightControlComputerHandle() noexcept { return s_FcsHandle; }

} // namespace KiteVehicle
