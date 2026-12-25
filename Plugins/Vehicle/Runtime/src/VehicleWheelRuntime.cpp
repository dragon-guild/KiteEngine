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

#include "KiteVehicle/VehicleWheelRuntime.hpp"
#include "KiteVehicle/VehicleWheelTypes.hpp"
#include "KiteVehicle/VehicleWheelSolver.hpp"
#include "KiteVehicle/VehicleModularTypes.hpp"
#include "KiteVehicle/VehicleModularRuntime.hpp"
#include "KiteVehicle/VehiclePowertrainTypes.hpp"
#include "KiteVehicle/VehiclePowertrainRuntime.hpp"

#include <Kite/Contracts/WorldPluginContracts.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace KiteVehicle {
namespace {

const Kite::SDK::RuntimeServices* s_Runtime = nullptr;
const Kite::SDK::PhysicsService* s_Physics = nullptr;
const Kite::SDK::PluginBusService* s_Bus = nullptr;
std::uint64_t s_Owner = 0u;

Kite::SDK::ComponentTypeHandle s_WheelHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_SeatHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_TankHandle = Kite::SDK::kInvalidComponentTypeHandle;

// Persistent scratch buffers -> 0 steady-state heap allocations in Phase::FixedControls.
std::vector<Kite::SDK::WheelCastRequestPOD> s_CastRequests;
std::vector<Kite::SDK::WheelCastResultPOD> s_CastResults;
std::vector<WheelModuleComponent*> s_WheelPtrs;
std::vector<Kite::SDK::EntityRef> s_WheelRefs;

constexpr std::uint32_t kEntityRefFlags = Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::EntityRef;

const Kite::SDK::PropertyFieldDescPOD kWheelFields[] = {
    KITE_SDK_FIELD(WheelModuleComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(WheelModuleComponent, DriveInputEntity, "DriveInputEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(WheelModuleComponent, AntiRollPartnerEntity, "AntiRollPartnerEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(WheelModuleComponent, AxleIndex, "AxleIndex", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, LocalMountOffset, "LocalMountOffset", Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, LocalSuspensionAxis, "LocalSuspensionAxis", Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, LocalWheelRightAxis, "LocalWheelRightAxis", Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD_EX(WheelModuleComponent, Radius, "Radius", "Radius (m)", "Wheel", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default, 0.05f, 4.0f, 0.01f, true),
    KITE_SDK_FIELD(WheelModuleComponent, Width, "Width", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, RestLength, "RestLength", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, MinLength, "MinLength", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, MaxLength, "MaxLength", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, SpringStiffness, "SpringStiffness", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, BumpDamping, "BumpDamping", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, ReboundDamping, "ReboundDamping", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, BumpStopStiffness, "BumpStopStiffness", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, AntiRollStiffness, "AntiRollStiffness", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, LongitudinalGrip, "LongitudinalGrip", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, LateralGrip, "LateralGrip", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, RelaxationLength, "RelaxationLength", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, PeakSlipRatio, "PeakSlipRatio", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, PeakSlipAngleRad, "PeakSlipAngleRad", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, RollingResistance, "RollingResistance", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, WheelInertia, "WheelInertia", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, MaxBrakeTorque, "MaxBrakeTorque", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, HandbrakeTorque, "HandbrakeTorque", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, MaxSteerAngleDeg, "MaxSteerAngleDeg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::AngleDegrees),
    KITE_SDK_FIELD(WheelModuleComponent, SteerScale, "SteerScale", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, NormalForceN, "NormalForceN", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(WheelModuleComponent, SteerAngleRad, "SteerAngleRad", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(WheelModuleComponent, AngularVelocity, "AngularVelocity", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(WheelModuleComponent, EffectiveGripMu, "EffectiveGripMu", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(WheelModuleComponent, UseSphereCast, "UseSphereCast", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, CanSteer, "CanSteer", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, IsDriven, "IsDriven", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(WheelModuleComponent, IsOnGround, "IsOnGround", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::ReadOnly),
};

const Kite::SDK::ComponentSchemaDescPOD kWheelSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kWheelBusSchemaVersion,
    static_cast<std::uint32_t>(sizeof(WheelModuleComponent)),
    static_cast<std::uint32_t>(sizeof(kWheelFields) / sizeof(kWheelFields[0])),
    kWheelFields
};

const Kite::SDK::PropertyFieldDescPOD kSeatFields[] = {
    KITE_SDK_FIELD(ControlSeatComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(ControlSeatComponent, DriverEntity, "DriverEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD_EX(ControlSeatComponent, SteeringMode, "SteeringMode", "Steering Mode", "Controls", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 0.0f, 2.0f, 1.0f, true),
    KITE_SDK_FIELD(ControlSeatComponent, WheelbaseMeters, "WheelbaseMeters", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSeatComponent, TrackWidthMeters, "TrackWidthMeters", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSeatComponent, MaxSteerAngleDeg, "MaxSteerAngleDeg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::AngleDegrees),
    KITE_SDK_FIELD(ControlSeatComponent, Throttle, "Throttle", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSeatComponent, Brake, "Brake", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSeatComponent, Steer, "Steer", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSeatComponent, Handbrake, "Handbrake", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSeatComponent, Clutch, "Clutch", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSeatComponent, RequestedGear, "RequestedGear", Kite::SDK::PropertyKind::Int32, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSeatComponent, Aux0, "Aux0", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSeatComponent, Aux1, "Aux1", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSeatComponent, Aux2, "Aux2", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSeatComponent, Aux3, "Aux3", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSeatComponent, Aux4, "Aux4", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSeatComponent, Aux5, "Aux5", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSeatComponent, Aux6, "Aux6", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSeatComponent, Aux7, "Aux7", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ControlSeatComponent, IsOccupied, "IsOccupied", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
};

const Kite::SDK::ComponentSchemaDescPOD kSeatSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kWheelBusSchemaVersion,
    static_cast<std::uint32_t>(sizeof(ControlSeatComponent)),
    static_cast<std::uint32_t>(sizeof(kSeatFields) / sizeof(kSeatFields[0])),
    kSeatFields
};

const Kite::SDK::PropertyFieldDescPOD kTankFields[] = {
    KITE_SDK_FIELD(ResourceTankComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD_EX(ResourceTankComponent, ResourceKind, "ResourceKind", "Resource Kind (0=Fuel, 1=EV)", "Resource", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 0.0f, 1.0f, 1.0f, true),
    KITE_SDK_FIELD(ResourceTankComponent, Capacity, "Capacity", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ResourceTankComponent, CurrentAmount, "CurrentAmount", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ResourceTankComponent, MaxFlowRate, "MaxFlowRate", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ResourceTankComponent, MassPerUnitKg, "MassPerUnitKg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ResourceTankComponent, IsEmpty, "IsEmpty", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::ReadOnly),
};

const Kite::SDK::ComponentSchemaDescPOD kTankSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kWheelBusSchemaVersion,
    static_cast<std::uint32_t>(sizeof(ResourceTankComponent)),
    static_cast<std::uint32_t>(sizeof(kTankFields) / sizeof(kTankFields[0])),
    kTankFields
};

template <typename T>
void* CreatePod(void*, Kite::SDK::EntityRef, const char*, std::uint32_t) {
    return new T{};
}

template <typename T>
void DestroyPod(void*, void* ptr) {
    delete static_cast<T*>(ptr);
}

void RotateVecByQuat(const float q[4], const float v[3], float out[3]) noexcept {
    const float w = q[0], x = q[1], y = q[2], z = q[3];
    const float tx = 2.0f * (y * v[2] - z * v[1]);
    const float ty = 2.0f * (z * v[0] - x * v[2]);
    const float tz = 2.0f * (x * v[1] - y * v[0]);
    out[0] = v[0] + w * tx + (y * tz - z * ty);
    out[1] = v[1] + w * ty + (z * tx - x * tz);
    out[2] = v[2] + w * tz + (x * ty - y * tx);
}

void QuerySceneWeather(std::uint64_t sceneId, float& outWetness, float& outSnow) noexcept {
    outWetness = 0.0f;
    outSnow = 0.0f;
    if (!s_Bus || !s_Bus->QueryPluginInterface) return;
    const void* raw = s_Bus->QueryPluginInterface(
        s_Bus->User, s_Owner, Kite::SDK::Contracts::kWeatherStateInterfaceV1,
        sizeof(Kite::SDK::Contracts::WeatherStateInterfaceV1));
    if (!raw) return;
    const auto* weather = static_cast<const Kite::SDK::Contracts::WeatherStateInterfaceV1*>(raw);
    if (!weather->QueryGlobalState) return;
    Kite::SDK::Contracts::WeatherStateSampleV1 sample{};
    sample.StructSize = sizeof(sample);
    sample.Version = Kite::SDK::Version;
    if (weather->QueryGlobalState(weather->User, sceneId, &sample) && sample.Valid) {
        outWetness = std::clamp(sample.Wetness, 0.0f, 1.0f);
        outSnow = std::clamp(sample.SnowCoverage, 0.0f, 1.0f);
    }
}

void UpdateWheelsAndBusBatch(void*, void* const* instances, const Kite::SDK::EntityRef* entities,
                             std::uint32_t count, Kite::SDK::Phase phase, float dt) {
    if (phase != Kite::SDK::Phase::FixedControls || !s_Runtime || !instances || !entities || count == 0u) return;
    const std::uint64_t sceneId = entities[0].Scene;

    float wetness = 0.0f, snow = 0.0f;
    QuerySceneWeather(sceneId, wetness, snow);

    // Route ControlSeat inputs & ResourceTank updates.
    Kite::SDK::ComponentBucketViewPOD seatView{}, tankView{}, srcView{}, clutchView{}, gbView{}, asmView{};
    if (s_Runtime->GetComponentBucketView) {
        (void)s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_SeatHandle, &seatView);
        (void)s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_TankHandle, &tankView);
        (void)s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, GetPowerSourceHandle(), &srcView);
        (void)s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, GetClutchHandle(), &clutchView);
        (void)s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, GetGearboxHandle(), &gbView);
        (void)s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, GetVehicleAssemblyHandle(), &asmView);
    }

    for (std::uint32_t s = 0u; s < seatView.TotalCount; ++s) {
        auto* seat = static_cast<ControlSeatComponent*>(seatView.Instances[s]);
        if (!seat || seat->AssemblyRootEntity == 0u) continue;
        const std::uint64_t rootId = seat->AssemblyRootEntity;
        for (std::uint32_t p = 0u; p < srcView.TotalCount; ++p) {
            auto* ps = static_cast<PowerSourceComponent*>(srcView.Instances[p]);
            if (ps && ps->AssemblyRootEntity == rootId) {
                ps->ThrottleInput = (ps->Kind == 1u) ? std::clamp(seat->Throttle - seat->Brake, -1.0f, 1.0f)
                                                     : std::clamp(seat->Throttle, 0.0f, 1.0f);
            }
        }
        for (std::uint32_t c = 0u; c < clutchView.TotalCount; ++c) {
            auto* cl = static_cast<ClutchComponent*>(clutchView.Instances[c]);
            if (cl && cl->AssemblyRootEntity == rootId) cl->Engagement = std::clamp(seat->Clutch, 0.0f, 1.0f);
        }
        for (std::uint32_t g = 0u; g < gbView.TotalCount; ++g) {
            auto* gb = static_cast<GearboxComponent*>(gbView.Instances[g]);
            if (gb && gb->AssemblyRootEntity == rootId) gb->TargetGear = seat->RequestedGear;
        }
    }

    // Update ResourceTank depletion/regen from sibling PowerSources.
    for (std::uint32_t p = 0u; p < srcView.TotalCount; ++p) {
        auto* ps = static_cast<PowerSourceComponent*>(srcView.Instances[p]);
        if (!ps || ps->AssemblyRootEntity == 0u) continue;
        const std::uint32_t desiredKind = (ps->Kind == 1u) ? static_cast<std::uint32_t>(ResourceKind::ElectricCharge)
                                                           : static_cast<std::uint32_t>(ResourceKind::Fuel);
        bool sawTank = false;
        bool hasSupply = false;
        for (std::uint32_t t = 0u; t < tankView.TotalCount; ++t) {
            auto* tank = static_cast<ResourceTankComponent*>(tankView.Instances[t]);
            if (!tank || tank->AssemblyRootEntity != ps->AssemblyRootEntity || tank->ResourceKind != desiredKind) continue;
            sawTank = true;
            const float delta = (ps->RegenPowerKw - ps->FuelDemandRate) * dt;
            tank->CurrentAmount = std::clamp(tank->CurrentAmount + delta, 0.0f, std::max(0.0f, tank->Capacity));
            tank->IsEmpty = (tank->CurrentAmount <= 1e-4f) ? 1u : 0u;
            if (!tank->IsEmpty) hasSupply = true;
        }
        if (sawTank && !hasSupply) {
            ps->IsRunning = 0u;
        }
    }

    if (!s_Physics || !s_Physics->BatchWheelCast || !s_Runtime->GetTransform) return;

    s_CastRequests.clear();
    s_CastResults.clear();
    s_WheelPtrs.clear();
    s_WheelRefs.clear();

    for (std::uint32_t i = 0u; i < count; ++i) {
        auto* wheel = static_cast<WheelModuleComponent*>(instances[i]);
        if (!wheel || wheel->AssemblyRootEntity == 0u) continue;
        Kite::SDK::Transform rootT{};
        if (!s_Runtime->GetTransform(s_Runtime->User, s_Owner, { sceneId, wheel->AssemblyRootEntity }, &rootT)) continue;

        float mountW[3]{}, axisW[3]{};
        RotateVecByQuat(rootT.Rotation, wheel->LocalMountOffset, mountW);
        RotateVecByQuat(rootT.Rotation, wheel->LocalSuspensionAxis, axisW);

        Kite::SDK::WheelCastRequestPOD req{};
        req.StructSize = sizeof(req);
        req.Version = Kite::SDK::Version;
        req.Origin[0] = rootT.Position[0] + mountW[0];
        req.Origin[1] = rootT.Position[1] + mountW[1];
        req.Origin[2] = rootT.Position[2] + mountW[2];
        req.Direction[0] = axisW[0];
        req.Direction[1] = axisW[1];
        req.Direction[2] = axisW[2];
        req.MaxDistance = wheel->MaxLength + wheel->Radius;
        req.Radius = wheel->Radius;
        req.UseSphereCast = wheel->UseSphereCast;
        req.IgnoreTriggers = 1u;
        req.LayerMask = 0xFFFFFFFFu;
        req.IgnoreEntity = { sceneId, wheel->AssemblyRootEntity };
        s_CastRequests.push_back(req);
        s_WheelPtrs.push_back(wheel);
        s_WheelRefs.push_back(entities[i]);
    }

    const std::uint32_t castCount = static_cast<std::uint32_t>(s_CastRequests.size());
    if (castCount == 0u) return;
    s_CastResults.resize(castCount);
    if (s_Physics->BatchWheelCast(s_Physics->User, s_Owner, sceneId,
                                  s_CastRequests.data(), s_CastResults.data(), castCount) != Kite::SDK::PhysicsStatus::Ok) {
        return;
    }

    // Apply per-wheel suspension & combined-slip tire forces.
    for (std::uint32_t i = 0u; i < castCount; ++i) {
        WheelModuleComponent* w = s_WheelPtrs[i];
        const auto& hit = s_CastResults[i];
        const bool hasHit = (hit.HasHit != 0u);
        w->HitSurfaceTagId = hasHit ? hit.SurfaceTagId : 0u;
        const float normalF = EvaluateSuspensionForce(*w, hit.Distance, hasHit, 0.0f, dt);

        // Compute steering angle from matching ControlSeat if steerable.
        float brakeTorque = 0.0f;
        float driveTorque = 0.0f;
        if (w->CanSteer) {
            float steerIn = 0.0f, maxDeg = w->MaxSteerAngleDeg, wb = 2.8f, tw = 1.7f, comZ = 0.0f;
            SteeringMode mode = SteeringMode::Ackermann;
            for (std::uint32_t s = 0u; s < seatView.TotalCount; ++s) {
                const auto* seat = static_cast<const ControlSeatComponent*>(seatView.Instances[s]);
                if (seat && seat->AssemblyRootEntity == w->AssemblyRootEntity) {
                    steerIn = seat->Steer;
                    wb = seat->WheelbaseMeters;
                    tw = seat->TrackWidthMeters;
                    mode = static_cast<SteeringMode>(std::min<std::uint32_t>(seat->SteeringMode, 2u));
                    brakeTorque = seat->Brake * w->MaxBrakeTorque + seat->Handbrake * w->HandbrakeTorque;
                    break;
                }
            }
            for (std::uint32_t a = 0u; a < asmView.TotalCount; ++a) {
                const auto* ac = static_cast<const VehicleAssemblyComponent*>(asmView.Instances[a]);
                if (ac && asmView.Entities[a].Entity == w->AssemblyRootEntity) {
                    comZ = ac->CenterOfMass[2];
                    break;
                }
            }
            constexpr float kDegToRad = 0.01745329252f;
            w->SteerAngleRad = ComputeAckermannSteerAngle(
                steerIn, maxDeg * kDegToRad * w->SteerScale,
                w->LocalMountOffset[0], w->LocalMountOffset[2], comZ, wb, tw, mode);
        }

        float vLong = 0.0f, vLat = 0.0f;
        Kite::SDK::Transform rootT{};
        float vel[3]{};
        if (hasHit && s_Physics->GetLinearVelocity &&
            s_Runtime->GetTransform(s_Runtime->User, s_Owner, { sceneId, w->AssemblyRootEntity }, &rootT) &&
            s_Physics->GetLinearVelocity(s_Physics->User, s_Owner, { sceneId, w->AssemblyRootEntity }, vel) == Kite::SDK::PhysicsStatus::Ok) {
            const float localFwd[3] = { std::sin(w->SteerAngleRad), 0.0f, std::cos(w->SteerAngleRad) };
            const float localRight[3] = { std::cos(w->SteerAngleRad), 0.0f, -std::sin(w->SteerAngleRad) };
            float wFwd[3]{}, wRight[3]{};
            RotateVecByQuat(rootT.Rotation, localFwd, wFwd);
            RotateVecByQuat(rootT.Rotation, localRight, wRight);
            vLong = vel[0] * wFwd[0] + vel[1] * wFwd[1] + vel[2] * wFwd[2];
            vLat = vel[0] * wRight[0] + vel[1] * wRight[1] + vel[2] * wRight[2];

            const float mu = ComputeSurfaceAndWeatherGrip(w->LongitudinalGrip, hit.SurfaceTagId, wetness, snow);
            float fLong = 0.0f, fLat = 0.0f;
            EvaluateCombinedSlipTire(*w, normalF, vLong, vLat, driveTorque, brakeTorque, mu, dt, fLong, fLat);

            if (s_Physics->AddForceAtPosition) {
                const float totalForce[3] = {
                    hit.Normal[0] * normalF + wFwd[0] * fLong + wRight[0] * fLat,
                    hit.Normal[1] * normalF + wFwd[1] * fLong + wRight[1] * fLat,
                    hit.Normal[2] * normalF + wFwd[2] * fLong + wRight[2] * fLat
                };
                (void)s_Physics->AddForceAtPosition(s_Physics->User, s_Owner, { sceneId, w->AssemblyRootEntity }, totalForce, hit.Position);
            }
        }
    }
}

bool RegisterOne(const char* typeId,
                 const Kite::SDK::ComponentSchemaDescPOD* schema,
                 void* (*createFn)(void*, Kite::SDK::EntityRef, const char*, std::uint32_t),
                 void (*destroyFn)(void*, void*),
                 bool withBatch,
                 Kite::SDK::ComponentTypeHandle* outHandle) noexcept {
    Kite::SDK::ComponentType desc{};
    desc.StructSize = Kite::SDK::kComponentTypeV2Size;
    desc.TypeId = typeId;
    desc.Schema = kWheelBusSchemaVersion;
    desc.Required = false;
    desc.ContainsEntityReferences = true;
    desc.Create = createFn;
    desc.Destroy = destroyFn;
    if (withBatch) desc.UpdateBatch = &UpdateWheelsAndBusBatch;
    desc.PropertySchema = schema;
    desc.ExecutionOrder = kVehiclePhaseExecutionOrder;
    return s_Runtime->RegisterComponentEx(s_Runtime->User, s_Owner, &desc, outHandle);
}

} // namespace

void StepWheelAssemblyDirect(WheelModuleComponent* wheels,
                             std::uint32_t wheelCount,
                             const float* hitDistances,
                             const std::uint8_t* hasHits,
                             const std::uint32_t* surfaceTags,
                             const float* contactVelLong,
                             const float* contactVelLat,
                             const float* driveTorques,
                             const float* brakeTorques,
                             float wetness,
                             float snowCoverage,
                             float dt,
                             float* outSuspForces,
                             float* outLongForces,
                             float* outLatForces) noexcept {
    if (!wheels || wheelCount == 0u) return;
    for (std::uint32_t i = 0u; i < wheelCount; ++i) {
        const bool hit = hasHits ? (hasHits[i] != 0u) : true;
        const float dist = hitDistances ? hitDistances[i] : (wheels[i].RestLength + wheels[i].Radius);
        const std::uint32_t tag = surfaceTags ? surfaceTags[i] : 0u;
        const float vLong = contactVelLong ? contactVelLong[i] : 0.0f;
        const float vLat = contactVelLat ? contactVelLat[i] : 0.0f;
        const float dTq = driveTorques ? driveTorques[i] : 0.0f;
        const float bTq = brakeTorques ? brakeTorques[i] : 0.0f;

        const float fN = EvaluateSuspensionForce(wheels[i], dist, hit, 0.0f, dt);
        const float mu = ComputeSurfaceAndWeatherGrip(wheels[i].LongitudinalGrip, tag, wetness, snowCoverage);
        float fLong = 0.0f, fLat = 0.0f;
        EvaluateCombinedSlipTire(wheels[i], fN, vLong, vLat, dTq, bTq, mu, dt, fLong, fLat);
        if (outSuspForces) outSuspForces[i] = fN;
        if (outLongForces) outLongForces[i] = fLong;
        if (outLatForces) outLatForces[i] = fLat;
    }
}

bool RegisterWheelAndBusComponents(const Kite::SDK::RuntimeServices* runtime,
                                   const Kite::SDK::PhysicsService* physics,
                                   const Kite::SDK::PluginBusService* bus,
                                   std::uint64_t owner) noexcept {
    if (!runtime || !runtime->RegisterComponentEx) return false;
    s_Runtime = runtime;
    s_Physics = physics;
    s_Bus = bus;
    s_Owner = owner;

    s_CastRequests.reserve(256u);
    s_CastResults.reserve(256u);
    s_WheelPtrs.reserve(256u);
    s_WheelRefs.reserve(256u);

    if (!RegisterOne(kWheelModuleTypeId, &kWheelSchema, &CreatePod<WheelModuleComponent>, &DestroyPod<WheelModuleComponent>, true, &s_WheelHandle)) return false;
    if (!RegisterOne(kControlSeatTypeId, &kSeatSchema, &CreatePod<ControlSeatComponent>, &DestroyPod<ControlSeatComponent>, false, &s_SeatHandle)) return false;
    if (!RegisterOne(kResourceTankTypeId, &kTankSchema, &CreatePod<ResourceTankComponent>, &DestroyPod<ResourceTankComponent>, false, &s_TankHandle)) return false;
    return true;
}

void UnregisterWheelAndBusState() noexcept {
    s_CastRequests.clear();
    s_CastResults.clear();
    s_WheelPtrs.clear();
    s_WheelRefs.clear();
    s_WheelHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_SeatHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_TankHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_Bus = nullptr;
    s_Physics = nullptr;
    s_Runtime = nullptr;
    s_Owner = 0u;
}

Kite::SDK::ComponentTypeHandle GetWheelModuleHandle() noexcept { return s_WheelHandle; }
Kite::SDK::ComponentTypeHandle GetControlSeatHandle() noexcept { return s_SeatHandle; }
Kite::SDK::ComponentTypeHandle GetResourceTankHandle() noexcept { return s_TankHandle; }

} // namespace KiteVehicle
