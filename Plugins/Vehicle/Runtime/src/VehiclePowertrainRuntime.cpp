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

#include "KiteVehicle/VehiclePowertrainRuntime.hpp"
#include "KiteVehicle/VehiclePowertrainTypes.hpp"
#include "KiteVehicle/VehiclePowertrainSolver.hpp"
#include "KiteVehicle/VehicleModularRuntime.hpp"
#include "KiteVehicle/VehicleModularTypes.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace KiteVehicle {
namespace {

const Kite::SDK::RuntimeServices* s_Runtime = nullptr;
const Kite::SDK::PhysicsService* s_Physics = nullptr;
std::uint64_t s_Owner = 0u;

Kite::SDK::ComponentTypeHandle s_PowerSourceHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_ClutchHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_GearboxHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_DiffHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_DriveshaftHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_ActuatorHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_FreewheelHandle = Kite::SDK::kInvalidComponentTypeHandle;

struct NodeBinding {
    std::uint64_t EntityId = 0u;
    std::uint8_t Kind = 0u;
    void* Component = nullptr;
};

// Persistent scratch buffers so Phase::FixedControls performs 0 steady-state heap allocations.
std::vector<PowertrainNode> s_Nodes;
std::vector<PowertrainEdge> s_Edges;
std::vector<NodeBinding> s_Bindings;
PowertrainWorkspace s_Workspace;

constexpr std::uint32_t kEntityRefFlags = Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::EntityRef;

const Kite::SDK::PropertyFieldDescPOD kPowerSourceFields[] = {
    KITE_SDK_FIELD(PowerSourceComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(PowerSourceComponent, OutputTargetEntity, "OutputTargetEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD_EX(PowerSourceComponent, Kind, "Kind", "Source Kind (0=ICE, 1=EV)", "PowerSource", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 0.0f, 1.0f, 1.0f, true),
    KITE_SDK_FIELD_EX(PowerSourceComponent, MaxTorqueNm, "MaxTorqueNm", "Max Torque (N.m)", "PowerSource", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default, 1.0f, 50000.0f, 10.0f, true),
    KITE_SDK_FIELD(PowerSourceComponent, PeakTorqueRpm, "PeakTorqueRpm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(PowerSourceComponent, RedlineRpm, "RedlineRpm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(PowerSourceComponent, IdleRpm, "IdleRpm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(PowerSourceComponent, StallRpm, "StallRpm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(PowerSourceComponent, RotationalInertia, "RotationalInertia", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(PowerSourceComponent, EngineBrakingNm, "EngineBrakingNm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(PowerSourceComponent, RegenEfficiency, "RegenEfficiency", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD_EX(PowerSourceComponent, ThrottleInput, "ThrottleInput", "Throttle", "Runtime", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default, -1.0f, 1.0f, 0.05f, true),
    KITE_SDK_FIELD(PowerSourceComponent, CurrentRpm, "CurrentRpm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly | Kite::SDK::PropertyFlagBits::Replicated),
    KITE_SDK_FIELD(PowerSourceComponent, CurrentTorqueNm, "CurrentTorqueNm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(PowerSourceComponent, FuelDemandRate, "FuelDemandRate", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(PowerSourceComponent, PowerOutputKw, "PowerOutputKw", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(PowerSourceComponent, RegenPowerKw, "RegenPowerKw", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(PowerSourceComponent, IsStalled, "IsStalled", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(PowerSourceComponent, IsRunning, "IsRunning", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
};

const Kite::SDK::ComponentSchemaDescPOD kPowerSourceSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kPowertrainSchemaVersion,
    static_cast<std::uint32_t>(sizeof(PowerSourceComponent)),
    static_cast<std::uint32_t>(sizeof(kPowerSourceFields) / sizeof(kPowerSourceFields[0])),
    kPowerSourceFields
};

const Kite::SDK::PropertyFieldDescPOD kClutchFields[] = {
    KITE_SDK_FIELD(ClutchComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(ClutchComponent, InputEntity, "InputEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(ClutchComponent, OutputEntity, "OutputEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(ClutchComponent, MaxTorqueNm, "MaxTorqueNm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD_EX(ClutchComponent, Engagement, "Engagement", "Engagement", "Clutch", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default, 0.0f, 1.0f, 0.05f, true),
    KITE_SDK_FIELD(ClutchComponent, RotationalInertia, "RotationalInertia", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ClutchComponent, SlipAngularVel, "SlipAngularVel", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(ClutchComponent, TransmittedTorqueNm, "TransmittedTorqueNm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
};

const Kite::SDK::ComponentSchemaDescPOD kClutchSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kPowertrainSchemaVersion,
    static_cast<std::uint32_t>(sizeof(ClutchComponent)),
    static_cast<std::uint32_t>(sizeof(kClutchFields) / sizeof(kClutchFields[0])),
    kClutchFields
};

const Kite::SDK::PropertyFieldDescPOD kGearboxFields[] = {
    KITE_SDK_FIELD(GearboxComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(GearboxComponent, InputEntity, "InputEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(GearboxComponent, OutputEntity, "OutputEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD_EX(GearboxComponent, GearCount, "GearCount", "Gear Count", "Gearbox", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 1.0f, 6.0f, 1.0f, true),
    KITE_SDK_FIELD(GearboxComponent, CurrentGear, "CurrentGear", Kite::SDK::PropertyKind::Int32, Kite::SDK::PropertyFlagBits::ReadOnly | Kite::SDK::PropertyFlagBits::Replicated),
    KITE_SDK_FIELD(GearboxComponent, TargetGear, "TargetGear", Kite::SDK::PropertyKind::Int32, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(GearboxComponent, FinalDriveRatio, "FinalDriveRatio", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(GearboxComponent, Efficiency, "Efficiency", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(GearboxComponent, ShiftDurationSec, "ShiftDurationSec", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(GearboxComponent, ReverseRatio, "ReverseRatio", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(GearboxComponent, GearRatio1, "GearRatio1", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(GearboxComponent, GearRatio2, "GearRatio2", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(GearboxComponent, GearRatio3, "GearRatio3", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(GearboxComponent, GearRatio4, "GearRatio4", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(GearboxComponent, GearRatio5, "GearRatio5", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(GearboxComponent, GearRatio6, "GearRatio6", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(GearboxComponent, RotationalInertia, "RotationalInertia", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(GearboxComponent, InputRpm, "InputRpm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(GearboxComponent, OutputRpm, "OutputRpm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(GearboxComponent, OutputTorqueNm, "OutputTorqueNm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
};

const Kite::SDK::ComponentSchemaDescPOD kGearboxSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kPowertrainSchemaVersion,
    static_cast<std::uint32_t>(sizeof(GearboxComponent)),
    static_cast<std::uint32_t>(sizeof(kGearboxFields) / sizeof(kGearboxFields[0])),
    kGearboxFields
};

const Kite::SDK::PropertyFieldDescPOD kDifferentialFields[] = {
    KITE_SDK_FIELD(DifferentialComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(DifferentialComponent, InputEntity, "InputEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(DifferentialComponent, OutputLeftEntity, "OutputLeftEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(DifferentialComponent, OutputRightEntity, "OutputRightEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD_EX(DifferentialComponent, Kind, "Kind", "Diff Kind", "Differential", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 0.0f, 3.0f, 1.0f, true),
    KITE_SDK_FIELD(DifferentialComponent, LockFactor, "LockFactor", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(DifferentialComponent, BiasRatio, "BiasRatio", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(DifferentialComponent, FrontRearSplit, "FrontRearSplit", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(DifferentialComponent, LowRangeRatio, "LowRangeRatio", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(DifferentialComponent, LowRangeActive, "LowRangeActive", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(DifferentialComponent, LockDiff, "LockDiff", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(DifferentialComponent, RotationalInertia, "RotationalInertia", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(DifferentialComponent, LeftTorqueNm, "LeftTorqueNm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(DifferentialComponent, RightTorqueNm, "RightTorqueNm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(DifferentialComponent, Efficiency, "Efficiency", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
};

const Kite::SDK::ComponentSchemaDescPOD kDifferentialSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kPowertrainSchemaVersion,
    static_cast<std::uint32_t>(sizeof(DifferentialComponent)),
    static_cast<std::uint32_t>(sizeof(kDifferentialFields) / sizeof(kDifferentialFields[0])),
    kDifferentialFields
};

const Kite::SDK::PropertyFieldDescPOD kDriveshaftFields[] = {
    KITE_SDK_FIELD(DriveshaftComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(DriveshaftComponent, SourceEntity, "SourceEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(DriveshaftComponent, TargetEntity, "TargetEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(DriveshaftComponent, SourceLocalOffset, "SourceLocalOffset", Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(DriveshaftComponent, TargetLocalOffset, "TargetLocalOffset", Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(DriveshaftComponent, SourceLocalAxis, "SourceLocalAxis", Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(DriveshaftComponent, TargetLocalAxis, "TargetLocalAxis", Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(DriveshaftComponent, MinLength, "MinLength", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(DriveshaftComponent, MaxLength, "MaxLength", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD_EX(DriveshaftComponent, MaxShaftAngleDeg, "MaxShaftAngleDeg", "Max Angle (deg)", "Driveshaft", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::AngleDegrees, 1.0f, 89.0f, 1.0f, true),
    KITE_SDK_FIELD(DriveshaftComponent, MaxTorqueNm, "MaxTorqueNm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(DriveshaftComponent, TorsionalStiffness, "TorsionalStiffness", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(DriveshaftComponent, TorsionalDamping, "TorsionalDamping", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(DriveshaftComponent, RotationalInertia, "RotationalInertia", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(DriveshaftComponent, CurrentLength, "CurrentLength", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(DriveshaftComponent, CurrentGimbalAngleDeg, "CurrentGimbalAngleDeg", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(DriveshaftComponent, CurrentTorqueNm, "CurrentTorqueNm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(DriveshaftComponent, IsSheared, "IsSheared", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::ReadOnly),
};

const Kite::SDK::ComponentSchemaDescPOD kDriveshaftSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kPowertrainSchemaVersion,
    static_cast<std::uint32_t>(sizeof(DriveshaftComponent)),
    static_cast<std::uint32_t>(sizeof(kDriveshaftFields) / sizeof(kDriveshaftFields[0])),
    kDriveshaftFields
};

const Kite::SDK::PropertyFieldDescPOD kActuatorFields[] = {
    KITE_SDK_FIELD(MechanicalActuatorComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(MechanicalActuatorComponent, InputEntity, "InputEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD_EX(MechanicalActuatorComponent, Kind, "Kind", "Actuator Kind", "Actuator", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 0.0f, 4.0f, 1.0f, true),
    KITE_SDK_FIELD(MechanicalActuatorComponent, ThrustAxisLocal, "ThrustAxisLocal", Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(MechanicalActuatorComponent, Efficiency, "Efficiency", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(MechanicalActuatorComponent, MaxForceOrTorque, "MaxForceOrTorque", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(MechanicalActuatorComponent, DragCoeff, "DragCoeff", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(MechanicalActuatorComponent, RotationalInertia, "RotationalInertia", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(MechanicalActuatorComponent, CurrentRpm, "CurrentRpm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(MechanicalActuatorComponent, CurrentOutputForce, "CurrentOutputForce", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(MechanicalActuatorComponent, GeneratedPowerKw, "GeneratedPowerKw", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(MechanicalActuatorComponent, CableLengthMeters, "CableLengthMeters", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(MechanicalActuatorComponent, WinchDirection, "WinchDirection", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
};

const Kite::SDK::ComponentSchemaDescPOD kActuatorSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kPowertrainSchemaVersion,
    static_cast<std::uint32_t>(sizeof(MechanicalActuatorComponent)),
    static_cast<std::uint32_t>(sizeof(kActuatorFields) / sizeof(kActuatorFields[0])),
    kActuatorFields
};

template <typename T>
void* CreatePod(void*, Kite::SDK::EntityRef, const char*, std::uint32_t) {
    return new T{};
}

template <typename T>
void DestroyPod(void*, void* ptr) {
    delete static_cast<T*>(ptr);
}

void RotateVecByQuatWxyz(const float q[4], const float v[3], float out[3]) noexcept {
    const float w = q[0], x = q[1], y = q[2], z = q[3];
    const float tx = 2.0f * (y * v[2] - z * v[1]);
    const float ty = 2.0f * (z * v[0] - x * v[2]);
    const float tz = 2.0f * (x * v[1] - y * v[0]);
    out[0] = v[0] + w * tx + (y * tz - z * ty);
    out[1] = v[1] + w * ty + (z * tx - x * tz);
    out[2] = v[2] + w * tz + (x * ty - y * tx);
}

std::uint32_t FindNodeByEntity(std::uint64_t entityId) noexcept {
    if (entityId == 0u) return kInvalidPowertrainNode;
    for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(s_Bindings.size()); ++i) {
        if (s_Bindings[i].EntityId == entityId) return i;
    }
    return kInvalidPowertrainNode;
}

void UpdateDriveshaftEndpoints(std::uint64_t sceneId, DriveshaftComponent& ds) noexcept {
    if (!s_Runtime || !s_Runtime->GetTransform || ds.SourceEntity == 0u || ds.TargetEntity == 0u) return;
    Kite::SDK::Transform ts{}, tt{};
    if (!s_Runtime->GetTransform(s_Runtime->User, s_Owner, { sceneId, ds.SourceEntity }, &ts) ||
        !s_Runtime->GetTransform(s_Runtime->User, s_Owner, { sceneId, ds.TargetEntity }, &tt)) {
        return;
    }
    float rOffS[3]{}, rOffT[3]{}, wAxisS[3]{}, wAxisT[3]{};
    RotateVecByQuatWxyz(ts.Rotation, ds.SourceLocalOffset, rOffS);
    RotateVecByQuatWxyz(tt.Rotation, ds.TargetLocalOffset, rOffT);
    RotateVecByQuatWxyz(ts.Rotation, ds.SourceLocalAxis, wAxisS);
    RotateVecByQuatWxyz(tt.Rotation, ds.TargetLocalAxis, wAxisT);
    const float wPosS[3] = { ts.Position[0] + rOffS[0], ts.Position[1] + rOffS[1], ts.Position[2] + rOffS[2] };
    const float wPosT[3] = { tt.Position[0] + rOffT[0], tt.Position[1] + rOffT[1], tt.Position[2] + rOffT[2] };
    ComputeDriveshaftGeometry(wPosS, wAxisS, wPosT, wAxisT, ds.CurrentLength, ds.CurrentGimbalAngleDeg);
}

void StepPowertrainBatch(void*, void* const*, const Kite::SDK::EntityRef* entities,
                         std::uint32_t count, Kite::SDK::Phase phase, float dt) {
    if (phase != Kite::SDK::Phase::FixedControls || !s_Runtime || !entities || count == 0u) return;
    if (!s_Runtime->GetComponentBucketView) return;

    const std::uint64_t sceneId = entities[0].Scene;
    Kite::SDK::ComponentBucketViewPOD srcView{}, clutchView{}, gbView{}, diffView{}, dsView{}, actView{};
    (void)s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_PowerSourceHandle, &srcView);
    (void)s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_ClutchHandle, &clutchView);
    (void)s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_GearboxHandle, &gbView);
    (void)s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_DiffHandle, &diffView);
    (void)s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_DriveshaftHandle, &dsView);
    (void)s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_ActuatorHandle, &actView);

    s_Nodes.clear();
    s_Edges.clear();
    s_Bindings.clear();

    // Build flat node array from all registered powertrain buckets.
    for (std::uint32_t i = 0u; i < srcView.TotalCount; ++i) {
        auto* c = static_cast<PowerSourceComponent*>(srcView.Instances[i]);
        if (!c) continue;
        PowertrainNode n{};
        n.Kind = PowertrainNodeKind::PowerSource;
        n.SubKind = static_cast<std::uint8_t>(std::min<std::uint32_t>(c->Kind, 1u));
        n.IsRunning = c->IsRunning;
        n.IsStalled = c->IsStalled;
        n.Inertia = c->RotationalInertia;
        n.Omega = c->CurrentRpm * kRpmToRadPerSec;
        n.Throttle = c->ThrottleInput;
        n.MaxTorqueNm = c->MaxTorqueNm;
        n.IdleRpm = c->IdleRpm;
        n.PeakTorqueRpm = c->PeakTorqueRpm;
        n.RedlineRpm = c->RedlineRpm;
        n.StallRpm = c->StallRpm;
        n.EngineBrakingNm = c->EngineBrakingNm;
        n.RegenEfficiency = c->RegenEfficiency;
        s_Nodes.push_back(n);
        s_Bindings.push_back({ srcView.Entities[i].Entity, static_cast<std::uint8_t>(PowertrainNodeKind::PowerSource), c });
    }
    for (std::uint32_t i = 0u; i < clutchView.TotalCount; ++i) {
        auto* c = static_cast<ClutchComponent*>(clutchView.Instances[i]);
        if (!c) continue;
        PowertrainNode n{};
        n.Kind = PowertrainNodeKind::Clutch;
        n.Inertia = c->RotationalInertia;
        n.MaxTorqueNm = c->MaxTorqueNm;
        n.ClutchEngagement = c->Engagement;
        s_Nodes.push_back(n);
        s_Bindings.push_back({ clutchView.Entities[i].Entity, static_cast<std::uint8_t>(PowertrainNodeKind::Clutch), c });
    }
    for (std::uint32_t i = 0u; i < gbView.TotalCount; ++i) {
        auto* c = static_cast<GearboxComponent*>(gbView.Instances[i]);
        if (!c) continue;
        PowertrainNode n{};
        n.Kind = PowertrainNodeKind::Gearbox;
        n.Inertia = c->RotationalInertia;
        n.Omega = c->InputRpm * kRpmToRadPerSec;
        n.GearCount = std::clamp<std::uint32_t>(c->GearCount, 1u, 6u);
        n.CurrentGear = c->CurrentGear;
        n.TargetGear = c->TargetGear;
        n.FinalDriveRatio = c->FinalDriveRatio;
        n.Efficiency = c->Efficiency;
        n.ShiftDurationSec = c->ShiftDurationSec;
        n.ShiftTimerSec = c->ShiftTimerSec;
        n.ReverseRatio = c->ReverseRatio;
        n.GearRatios[0] = c->GearRatio1;
        n.GearRatios[1] = c->GearRatio2;
        n.GearRatios[2] = c->GearRatio3;
        n.GearRatios[3] = c->GearRatio4;
        n.GearRatios[4] = c->GearRatio5;
        n.GearRatios[5] = c->GearRatio6;
        s_Nodes.push_back(n);
        s_Bindings.push_back({ gbView.Entities[i].Entity, static_cast<std::uint8_t>(PowertrainNodeKind::Gearbox), c });
    }
    for (std::uint32_t i = 0u; i < diffView.TotalCount; ++i) {
        auto* c = static_cast<DifferentialComponent*>(diffView.Instances[i]);
        if (!c) continue;
        PowertrainNode n{};
        n.Kind = PowertrainNodeKind::Differential;
        n.SubKind = static_cast<std::uint8_t>(std::min<std::uint32_t>(c->Kind, 3u));
        n.Inertia = c->RotationalInertia;
        n.LockFactor = c->LockFactor;
        n.BiasRatio = c->BiasRatio;
        n.FrontRearSplit = c->FrontRearSplit;
        n.LowRangeRatio = c->LowRangeRatio;
        n.LowRangeActive = c->LowRangeActive;
        n.LockDiff = c->LockDiff;
        n.Efficiency = c->Efficiency;
        s_Nodes.push_back(n);
        s_Bindings.push_back({ diffView.Entities[i].Entity, static_cast<std::uint8_t>(PowertrainNodeKind::Differential), c });
    }
    for (std::uint32_t i = 0u; i < dsView.TotalCount; ++i) {
        auto* c = static_cast<DriveshaftComponent*>(dsView.Instances[i]);
        if (!c) continue;
        UpdateDriveshaftEndpoints(sceneId, *c);
        PowertrainNode n{};
        n.Kind = PowertrainNodeKind::Driveshaft;
        n.Inertia = c->RotationalInertia;
        n.MinLength = c->MinLength;
        n.MaxLength = c->MaxLength;
        n.MaxShaftAngleDeg = c->MaxShaftAngleDeg;
        n.MaxShaftTorqueNm = c->MaxTorqueNm;
        n.TorsionalStiffness = c->TorsionalStiffness;
        n.TorsionalDamping = c->TorsionalDamping;
        n.CurrentLength = c->CurrentLength;
        n.CurrentGimbalAngleDeg = c->CurrentGimbalAngleDeg;
        n.IsSheared = c->IsSheared;
        s_Nodes.push_back(n);
        s_Bindings.push_back({ dsView.Entities[i].Entity, static_cast<std::uint8_t>(PowertrainNodeKind::Driveshaft), c });
    }
    for (std::uint32_t i = 0u; i < actView.TotalCount; ++i) {
        auto* c = static_cast<MechanicalActuatorComponent*>(actView.Instances[i]);
        if (!c) continue;
        PowertrainNode n{};
        n.Kind = PowertrainNodeKind::LoadSink;
        n.SubKind = static_cast<std::uint8_t>(LoadSinkKind::ActuatorLoad);
        n.Inertia = c->RotationalInertia;
        n.Omega = c->CurrentRpm * kRpmToRadPerSec;
        float dragTq = 0.0f, outForce = 0.0f, outKw = 0.0f;
        EvaluateMechanicalActuator(*c, n.Omega, dragTq, outForce, outKw);
        n.ExternalLoadTorque = dragTq;
        s_Nodes.push_back(n);
        s_Bindings.push_back({ actView.Entities[i].Entity, static_cast<std::uint8_t>(PowertrainNodeKind::LoadSink), c });
    }

    // Wire directed edges from EntityUUID links.
    const std::uint32_t totalNodes = static_cast<std::uint32_t>(s_Bindings.size());
    for (std::uint32_t i = 0u; i < totalNodes; ++i) {
        const auto& b = s_Bindings[i];
        switch (static_cast<PowertrainNodeKind>(b.Kind)) {
            case PowertrainNodeKind::PowerSource: {
                const auto* c = static_cast<const PowerSourceComponent*>(b.Component);
                const std::uint32_t dst = FindNodeByEntity(c->OutputTargetEntity);
                if (dst != kInvalidPowertrainNode) s_Edges.push_back({ i, dst, 0u, 1u, {}, 12000.0f, 250.0f, 0.0f, 0.0f });
                break;
            }
            case PowertrainNodeKind::Clutch: {
                const auto* c = static_cast<const ClutchComponent*>(b.Component);
                const std::uint32_t dst = FindNodeByEntity(c->OutputEntity);
                if (dst != kInvalidPowertrainNode) s_Edges.push_back({ i, dst, 0u, 1u, {}, 12000.0f, 250.0f, 0.0f, 0.0f });
                break;
            }
            case PowertrainNodeKind::Gearbox: {
                const auto* c = static_cast<const GearboxComponent*>(b.Component);
                const std::uint32_t dst = FindNodeByEntity(c->OutputEntity);
                if (dst != kInvalidPowertrainNode) s_Edges.push_back({ i, dst, 0u, 1u, {}, 12000.0f, 250.0f, 0.0f, 0.0f });
                break;
            }
            case PowertrainNodeKind::Differential: {
                const auto* c = static_cast<const DifferentialComponent*>(b.Component);
                const std::uint32_t dstL = FindNodeByEntity(c->OutputLeftEntity);
                const std::uint32_t dstR = FindNodeByEntity(c->OutputRightEntity);
                if (dstL != kInvalidPowertrainNode) s_Edges.push_back({ i, dstL, 0u, 1u, {}, 10000.0f, 200.0f, 0.0f, 0.0f });
                if (dstR != kInvalidPowertrainNode) s_Edges.push_back({ i, dstR, 1u, 1u, {}, 10000.0f, 200.0f, 0.0f, 0.0f });
                break;
            }
            case PowertrainNodeKind::Driveshaft: {
                const auto* c = static_cast<const DriveshaftComponent*>(b.Component);
                const std::uint32_t src = FindNodeByEntity(c->SourceEntity);
                const std::uint32_t dst = FindNodeByEntity(c->TargetEntity);
                if (src != kInvalidPowertrainNode) s_Edges.push_back({ src, i, 0u, 1u, {}, c->TorsionalStiffness, c->TorsionalDamping, 0.0f, 0.0f });
                if (dst != kInvalidPowertrainNode) s_Edges.push_back({ i, dst, 0u, 1u, {}, c->TorsionalStiffness, c->TorsionalDamping, 0.0f, 0.0f });
                break;
            }
            default:
                break;
        }
    }

    PowertrainStepSettings settings{};
    settings.DeltaTime = dt;
    settings.SubSteps = 6u;
    settings.ArcadeAssist = true;
    settings.AllowShear = true;
    StepPowertrainGraph(s_Nodes.data(), s_Nodes.size(), s_Edges.data(), s_Edges.size(), settings, s_Workspace);

    // Write solved state back to components and apply actuator thrust forces.
    for (std::uint32_t i = 0u; i < totalNodes; ++i) {
        const auto& b = s_Bindings[i];
        const PowertrainNode& n = s_Nodes[i];
        switch (static_cast<PowertrainNodeKind>(b.Kind)) {
            case PowertrainNodeKind::PowerSource: {
                auto* c = static_cast<PowerSourceComponent*>(b.Component);
                c->CurrentRpm = n.Omega * kRadPerSecToRpm;
                c->CurrentTorqueNm = n.CurrentTorqueNm;
                c->PowerOutputKw = n.PowerOutputKw;
                c->FuelDemandRate = n.FuelDemandRate;
                c->RegenPowerKw = n.RegenPowerKw;
                c->IsStalled = n.IsStalled;
                c->IsRunning = n.IsRunning;
                break;
            }
            case PowertrainNodeKind::Clutch: {
                auto* c = static_cast<ClutchComponent*>(b.Component);
                c->SlipAngularVel = n.SlipAngularVel;
                c->TransmittedTorqueNm = n.TransmittedTorqueA;
                break;
            }
            case PowertrainNodeKind::Gearbox: {
                auto* c = static_cast<GearboxComponent*>(b.Component);
                c->CurrentGear = n.CurrentGear;
                c->TargetGear = n.TargetGear;
                c->ShiftTimerSec = n.ShiftTimerSec;
                c->InputRpm = n.Omega * kRadPerSecToRpm;
                const float ratio = GetGearboxTotalRatio(n);
                c->OutputRpm = (std::fabs(ratio) > 1e-4f) ? (c->InputRpm / ratio) : 0.0f;
                c->OutputTorqueNm = n.TransmittedTorqueA;
                break;
            }
            case PowertrainNodeKind::Differential: {
                auto* c = static_cast<DifferentialComponent*>(b.Component);
                c->LeftTorqueNm = n.TransmittedTorqueA;
                c->RightTorqueNm = n.TransmittedTorqueB;
                break;
            }
            case PowertrainNodeKind::Driveshaft: {
                auto* c = static_cast<DriveshaftComponent*>(b.Component);
                c->CurrentTorqueNm = n.CurrentTorqueNm;
                c->IsSheared = n.IsSheared;
                break;
            }
            case PowertrainNodeKind::LoadSink: {
                auto* c = static_cast<MechanicalActuatorComponent*>(b.Component);
                c->CurrentRpm = n.Omega * kRadPerSecToRpm;
                float dragTq = 0.0f, outForce = 0.0f, outKw = 0.0f;
                EvaluateMechanicalActuator(*c, n.Omega, dragTq, outForce, outKw);
                c->CurrentOutputForce = outForce;
                c->GeneratedPowerKw = outKw;
                if (c->Kind == static_cast<std::uint32_t>(ActuatorKind::WinchDrum)) {
                    c->CableLengthMeters = std::max(0.0f, c->CableLengthMeters + c->WinchDirection * std::fabs(n.Omega) * 0.1f * dt);
                }
                if ((c->Kind == static_cast<std::uint32_t>(ActuatorKind::MarinePropeller) ||
                     c->Kind == static_cast<std::uint32_t>(ActuatorKind::AirThruster)) &&
                    std::fabs(outForce) > 1e-3f && c->AssemblyRootEntity != 0u &&
                    s_Physics && s_Physics->AddForceAtPosition && s_Runtime->GetTransform) {
                    Kite::SDK::Transform t{};
                    if (s_Runtime->GetTransform(s_Runtime->User, s_Owner, { sceneId, c->AssemblyRootEntity }, &t)) {
                        float wDir[3]{};
                        RotateVecByQuatWxyz(t.Rotation, c->ThrustAxisLocal, wDir);
                        const float force[3] = { wDir[0] * outForce, wDir[1] * outForce, wDir[2] * outForce };
                        (void)s_Physics->AddForceAtPosition(s_Physics->User, s_Owner, { sceneId, c->AssemblyRootEntity }, force, t.Position);
                    }
                }
                break;
            }
            default:
                break;
        }
    }
}

bool RegisterOne(const char* typeId,
                 const Kite::SDK::ComponentSchemaDescPOD* schema,
                 void* (*createFn)(void*, Kite::SDK::EntityRef, const char*, std::uint32_t),
                 void (*destroyFn)(void*, void*),
                 bool withBatchUpdate,
                 Kite::SDK::ComponentTypeHandle* outHandle) noexcept {
    Kite::SDK::ComponentType desc{};
    desc.StructSize = Kite::SDK::kComponentTypeV2Size;
    desc.TypeId = typeId;
    desc.Schema = kPowertrainSchemaVersion;
    desc.Required = false;
    desc.ContainsEntityReferences = true;
    desc.Create = createFn;
    desc.Destroy = destroyFn;
    if (withBatchUpdate) desc.UpdateBatch = &StepPowertrainBatch;
    desc.PropertySchema = schema;
    desc.ExecutionOrder = kVehiclePhaseExecutionOrder;
    return s_Runtime->RegisterComponentEx(s_Runtime->User, s_Owner, &desc, outHandle);
}

} // namespace

void EvaluateMechanicalActuator(const MechanicalActuatorComponent& act,
                                float shaftOmega,
                                float& outDragTorqueNm,
                                float& outThrustOrForce,
                                float& outGeneratedKw) noexcept {
    outDragTorqueNm = 0.0f;
    outThrustOrForce = 0.0f;
    outGeneratedKw = 0.0f;
    if (!std::isfinite(shaftOmega)) return;

    const float eff = std::clamp(std::isfinite(act.Efficiency) ? act.Efficiency : 0.85f, 0.05f, 1.0f);
    const float drag = std::max(0.0f, std::isfinite(act.DragCoeff) ? act.DragCoeff : 0.25f);
    const float maxF = std::max(0.0f, std::isfinite(act.MaxForceOrTorque) ? act.MaxForceOrTorque : 5000.0f);
    const float sgn = (shaftOmega >= 0.0f) ? 1.0f : -1.0f;
    const float absW = std::fabs(shaftOmega);

    switch (static_cast<ActuatorKind>(act.Kind)) {
        case ActuatorKind::MarinePropeller:
        case ActuatorKind::AirThruster: {
            outDragTorqueNm = sgn * drag * absW * absW * 0.1f;
            outThrustOrForce = std::clamp(sgn * drag * absW * absW * eff, -maxF, maxF);
            break;
        }
        case ActuatorKind::WinchDrum: {
            outDragTorqueNm = sgn * drag * absW;
            outThrustOrForce = std::clamp(outDragTorqueNm * 10.0f * eff, -maxF, maxF);
            break;
        }
        case ActuatorKind::RotaryJointMotor: {
            outDragTorqueNm = sgn * drag * absW;
            outThrustOrForce = std::clamp(outDragTorqueNm * eff, -maxF, maxF);
            break;
        }
        case ActuatorKind::ElectricGenerator: {
            outDragTorqueNm = sgn * drag * absW;
            const float mechKw = (std::fabs(outDragTorqueNm) * absW) * 0.001f;
            outGeneratedKw = mechKw * eff;
            break;
        }
    }
}

bool RegisterPowertrainComponents(const Kite::SDK::RuntimeServices* runtime,
                                  const Kite::SDK::PhysicsService* physics,
                                  std::uint64_t owner) noexcept {
    if (!runtime || !runtime->RegisterComponentEx) return false;
    s_Runtime = runtime;
    s_Physics = physics;
    s_Owner = owner;

    // Pre-reserve scratch buffers so first FixedControls ticks stay allocation-free.
    s_Nodes.reserve(64u);
    s_Edges.reserve(96u);
    s_Bindings.reserve(64u);
    s_Workspace.Reserve(64u);

    if (!RegisterOne(kPowerSourceTypeId, &kPowerSourceSchema, &CreatePod<PowerSourceComponent>, &DestroyPod<PowerSourceComponent>, true, &s_PowerSourceHandle)) return false;
    if (!RegisterOne(kClutchTypeId, &kClutchSchema, &CreatePod<ClutchComponent>, &DestroyPod<ClutchComponent>, false, &s_ClutchHandle)) return false;
    if (!RegisterOne(kGearboxTypeId, &kGearboxSchema, &CreatePod<GearboxComponent>, &DestroyPod<GearboxComponent>, false, &s_GearboxHandle)) return false;
    if (!RegisterOne(kDifferentialTypeId, &kDifferentialSchema, &CreatePod<DifferentialComponent>, &DestroyPod<DifferentialComponent>, false, &s_DiffHandle)) return false;
    if (!RegisterOne(kDriveshaftTypeId, &kDriveshaftSchema, &CreatePod<DriveshaftComponent>, &DestroyPod<DriveshaftComponent>, false, &s_DriveshaftHandle)) return false;
    if (!RegisterOne(kMechanicalActuatorTypeId, &kActuatorSchema, &CreatePod<MechanicalActuatorComponent>, &DestroyPod<MechanicalActuatorComponent>, false, &s_ActuatorHandle)) return false;
    static const Kite::SDK::PropertyFieldDescPOD kFreewheelFields[] = {
        KITE_SDK_FIELD(FreewheelingClutchComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
        KITE_SDK_FIELD(FreewheelingClutchComponent, InputEntity, "InputEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
        KITE_SDK_FIELD(FreewheelingClutchComponent, OutputEntity, "OutputEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
        KITE_SDK_FIELD(FreewheelingClutchComponent, MaxTorqueNm, "MaxTorqueNm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
        KITE_SDK_FIELD(FreewheelingClutchComponent, RotationalInertia, "RotationalInertia", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
        KITE_SDK_FIELD(FreewheelingClutchComponent, OverrunSlipOmega, "OverrunSlipOmega", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
        KITE_SDK_FIELD(FreewheelingClutchComponent, TransmittedTorqueNm, "TransmittedTorqueNm", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
        KITE_SDK_FIELD(FreewheelingClutchComponent, IsOverrunning, "IsOverrunning", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::ReadOnly),
    };
    static const Kite::SDK::ComponentSchemaDescPOD kFreewheelSchema{
        sizeof(Kite::SDK::ComponentSchemaDescPOD), kPowertrainSchemaVersion,
        static_cast<std::uint32_t>(sizeof(FreewheelingClutchComponent)),
        static_cast<std::uint32_t>(sizeof(kFreewheelFields) / sizeof(kFreewheelFields[0])), kFreewheelFields
    };
    if (!RegisterOne(kFreewheelingClutchTypeId, &kFreewheelSchema, &CreatePod<FreewheelingClutchComponent>, &DestroyPod<FreewheelingClutchComponent>, false, &s_FreewheelHandle)) return false;
    return true;
}

void UnregisterPowertrainState() noexcept {
    s_Nodes.clear();
    s_Edges.clear();
    s_Bindings.clear();
    s_PowerSourceHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_ClutchHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_GearboxHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_DiffHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_DriveshaftHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_ActuatorHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_FreewheelHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_Physics = nullptr;
    s_Runtime = nullptr;
    s_Owner = 0u;
}

Kite::SDK::ComponentTypeHandle GetPowerSourceHandle() noexcept { return s_PowerSourceHandle; }
Kite::SDK::ComponentTypeHandle GetClutchHandle() noexcept { return s_ClutchHandle; }
Kite::SDK::ComponentTypeHandle GetGearboxHandle() noexcept { return s_GearboxHandle; }
Kite::SDK::ComponentTypeHandle GetDifferentialHandle() noexcept { return s_DiffHandle; }
Kite::SDK::ComponentTypeHandle GetDriveshaftHandle() noexcept { return s_DriveshaftHandle; }
Kite::SDK::ComponentTypeHandle GetMechanicalActuatorHandle() noexcept { return s_ActuatorHandle; }
Kite::SDK::ComponentTypeHandle GetFreewheelingClutchHandle() noexcept { return s_FreewheelHandle; }

float ComputeRotorAntiTorqueReactionNm(float rotorAeroTorqueNm, float spinSign) noexcept {
    const float sgn = (spinSign >= 0.0f) ? 1.0f : -1.0f;
    return std::isfinite(rotorAeroTorqueNm) ? (-sgn * rotorAeroTorqueNm) : 0.0f;
}

} // namespace KiteVehicle
