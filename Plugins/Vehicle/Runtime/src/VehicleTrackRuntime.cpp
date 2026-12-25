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

#include "KiteVehicle/VehicleTrackRuntime.hpp"
#include "KiteVehicle/VehicleTrackTypes.hpp"
#include "KiteVehicle/VehicleTrackSolver.hpp"
#include "KiteVehicle/VehicleTrackVisuals.hpp"
#include "KiteVehicle/VehicleModularTypes.hpp"
#include "KiteVehicle/VehicleWheelTypes.hpp"
#include "KiteVehicle/VehicleWheelRuntime.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace KiteVehicle {
namespace {

const Kite::SDK::RuntimeServices* s_Runtime = nullptr;
const Kite::SDK::PhysicsService* s_Physics = nullptr;
const Kite::SDK::ProceduralGeometryService* s_ProcGeo = nullptr;
std::uint64_t s_Owner = 0u;

Kite::SDK::ComponentTypeHandle s_CrossDriveHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_TrackHandle = Kite::SDK::kInvalidComponentTypeHandle;

// Pre-allocated static scratch arrays -> 0 steady-state heap allocations in Phase::FixedControls.
std::array<Kite::SDK::WheelCastRequestPOD, 32> s_Requests{};
std::array<Kite::SDK::WheelCastResultPOD, 32> s_Results{};
std::array<TrackHitSample, kMaxTrackRoadWheels> s_RoadHits{};
std::array<TrackHitSample, kMaxTrackRoadWheels> s_MidHits{};
std::array<float, kMaxTrackRoadWheels> s_Deflections{};
std::array<TrackMidSpanApex, kMaxTrackRoadWheels> s_Apexes{};
std::array<Kite::SDK::FoliageInstancePOD, kMaxTrackShoes> s_ShoeInstances{};
std::array<Kite::SDK::AssemblyImpactEventPOD, 32> s_ImpactEvents{};

constexpr std::uint32_t kEntityRefFlags = Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::EntityRef;

const Kite::SDK::PropertyFieldDescPOD kCrossDriveFields[] = {
    KITE_SDK_FIELD(CrossDriveGearboxComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(CrossDriveGearboxComponent, InputEntity, "InputEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(CrossDriveGearboxComponent, LeftTrackEntity, "LeftTrackEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(CrossDriveGearboxComponent, RightTrackEntity, "RightTrackEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(CrossDriveGearboxComponent, DriveRatio, "DriveRatio", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(CrossDriveGearboxComponent, SteerRatio, "SteerRatio", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(CrossDriveGearboxComponent, Efficiency, "Efficiency", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(CrossDriveGearboxComponent, MaxSteerAngularVel, "MaxSteerAngularVel", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(CrossDriveGearboxComponent, RotationalInertia, "RotationalInertia", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(CrossDriveGearboxComponent, SteerInput, "SteerInput", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(CrossDriveGearboxComponent, CurrentGear, "CurrentGear", Kite::SDK::PropertyKind::Int32, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(CrossDriveGearboxComponent, LeftSprocketOmega, "LeftSprocketOmega", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(CrossDriveGearboxComponent, RightSprocketOmega, "RightSprocketOmega", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(CrossDriveGearboxComponent, IsPivotTurning, "IsPivotTurning", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::ReadOnly),
};

const Kite::SDK::ComponentSchemaDescPOD kCrossDriveSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kTrackSchemaVersion,
    static_cast<std::uint32_t>(sizeof(CrossDriveGearboxComponent)),
    static_cast<std::uint32_t>(sizeof(kCrossDriveFields) / sizeof(kCrossDriveFields[0])),
    kCrossDriveFields
};

const Kite::SDK::PropertyFieldDescPOD kTrackFields[] = {
    KITE_SDK_FIELD(TrackBeltModuleComponent, AssemblyRootEntity, "AssemblyRootEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(TrackBeltModuleComponent, DriveInputEntity, "DriveInputEntity", Kite::SDK::PropertyKind::EntityUUID, kEntityRefFlags),
    KITE_SDK_FIELD(TrackBeltModuleComponent, SideSign, "SideSign", Kite::SDK::PropertyKind::Int32, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD_EX(TrackBeltModuleComponent, RoadWheelCount, "RoadWheelCount", "Road Wheel Count", "Track", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 2.0f, 12.0f, 1.0f, true),
    KITE_SDK_FIELD(TrackBeltModuleComponent, LocalTrackX, "LocalTrackX", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, SprocketLocalY, "SprocketLocalY", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, SprocketLocalZ, "SprocketLocalZ", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, SprocketRadius, "SprocketRadius", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, IdlerLocalY, "IdlerLocalY", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, IdlerLocalZ, "IdlerLocalZ", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, IdlerRadius, "IdlerRadius", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, RoadWheelStartZ, "RoadWheelStartZ", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, RoadWheelEndZ, "RoadWheelEndZ", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, RoadWheelMountY, "RoadWheelMountY", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, RoadWheelRadius, "RoadWheelRadius", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, SuspensionRestLength, "SuspensionRestLength", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, SuspensionMaxLength, "SuspensionMaxLength", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, SpringStiffness, "SpringStiffness", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, BumpDamping, "BumpDamping", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, ReboundDamping, "ReboundDamping", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, BeltWidthMeters, "BeltWidthMeters", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, BeltTotalLength, "BeltTotalLength", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD_EX(TrackBeltModuleComponent, ShoeCount, "ShoeCount", "Track Shoe Count", "Visuals", Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 32.0f, 128.0f, 1.0f, true),
    KITE_SDK_FIELD(TrackBeltModuleComponent, BeltTensionStiffness, "BeltTensionStiffness", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, GrouserLongitudinalMu, "GrouserLongitudinalMu", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, GrouserLateralMu, "GrouserLateralMu", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, DetrackImpulseThreshold, "DetrackImpulseThreshold", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, ReflectedInertia, "ReflectedInertia", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(TrackBeltModuleComponent, IsDetracked, "IsDetracked", Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Replicated),
    KITE_SDK_FIELD(TrackBeltModuleComponent, AverageGroundPressureKPa, "AverageGroundPressureKPa", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(TrackBeltModuleComponent, CurrentBeltTensionN, "CurrentBeltTensionN", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(TrackBeltModuleComponent, UpperSagAmplitude, "UpperSagAmplitude", Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(TrackBeltModuleComponent, ShoeMeshPath, "ShoeMeshPath", Kite::SDK::PropertyKind::AssetPath, Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::AssetRef),
    KITE_SDK_FIELD(TrackBeltModuleComponent, ShoeMaterialPath, "ShoeMaterialPath", Kite::SDK::PropertyKind::AssetPath, Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::AssetRef),
};

const Kite::SDK::ComponentSchemaDescPOD kTrackSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD), kTrackSchemaVersion,
    static_cast<std::uint32_t>(sizeof(TrackBeltModuleComponent)),
    static_cast<std::uint32_t>(sizeof(kTrackFields) / sizeof(kTrackFields[0])),
    kTrackFields
};

template <typename T>
void* CreatePod(void*, Kite::SDK::EntityRef, const char*, std::uint32_t) { return new T{}; }

template <typename T>
void DestroyPod(void*, void* ptr) { delete static_cast<T*>(ptr); }

void RotateVec(const float q[4], const float v[3], float out[3]) noexcept {
    const float w = q[0], x = q[1], y = q[2], z = q[3];
    const float tx = 2.0f * (y * v[2] - z * v[1]);
    const float ty = 2.0f * (z * v[0] - x * v[2]);
    const float tz = 2.0f * (x * v[1] - y * v[0]);
    out[0] = v[0] + w * tx + (y * tz - z * ty);
    out[1] = v[1] + w * ty + (z * tx - x * tz);
    out[2] = v[2] + w * tz + (x * ty - y * tx);
}

void UpdateTracksBatch(void*, void* const* instances, const Kite::SDK::EntityRef* entities,
                       std::uint32_t count, Kite::SDK::Phase phase, float dt) {
    if (phase != Kite::SDK::Phase::FixedControls || !s_Runtime || !instances || !entities || count == 0u) return;
    const std::uint64_t sceneId = entities[0].Scene;

    // Drain any high-impulse hits that could detrack a belt.
    std::uint32_t impactCount = 0u;
    if (s_Physics && s_Physics->DrainAssemblyImpactEvents) {
        (void)s_Physics->DrainAssemblyImpactEvents(
            s_Physics->User, s_Owner, sceneId, s_ImpactEvents.data(),
            static_cast<std::uint32_t>(s_ImpactEvents.size()), &impactCount);
    }

    for (std::uint32_t i = 0u; i < count; ++i) {
        auto* track = static_cast<TrackBeltModuleComponent*>(instances[i]);
        if (!track || track->AssemblyRootEntity == 0u) continue;
        const Kite::SDK::EntityRef rootRef{ sceneId, track->AssemblyRootEntity };

        for (std::uint32_t e = 0u; e < impactCount; ++e) {
            const auto& ev = s_ImpactEvents[e];
            if (ev.EntityA.Entity == track->AssemblyRootEntity || ev.EntityB.Entity == track->AssemblyRootEntity) {
                (void)HandleTrackDetrackImpact(*track, ev.NormalImpulse);
            }
        }

        Kite::SDK::Transform rootT{};
        if (!s_Runtime->GetTransform || !s_Runtime->GetTransform(s_Runtime->User, s_Owner, rootRef, &rootT)) continue;

        const std::uint32_t n = std::clamp<std::uint32_t>(track->RoadWheelCount, 2u, kMaxTrackRoadWheels);
        s_RoadHits.fill({});
        s_MidHits.fill({});
        TrackHitSample approachHit{};

        if (s_Physics && s_Physics->BatchWheelCast) {
            const std::uint32_t castCount = BuildTrackCastRequests(*track, rootT, rootRef, s_Requests.data(), static_cast<std::uint32_t>(s_Requests.size()));
            if (castCount > 0u &&
                s_Physics->BatchWheelCast(s_Physics->User, s_Owner, sceneId, s_Requests.data(), s_Results.data(), castCount) == Kite::SDK::PhysicsStatus::Ok) {
                for (std::uint32_t k = 0u; k < n && k < castCount; ++k) {
                    s_RoadHits[k].HasHit = (s_Results[k].HasHit != 0u);
                    s_RoadHits[k].Distance = s_Results[k].Distance;
                    s_RoadHits[k].SurfaceTagId = s_Results[k].SurfaceTagId;
                }
                if (track->SimulationLodTier == 0u) {
                    const std::uint32_t midBase = n;
                    for (std::uint32_t k = 0u; k + 1u < n && (midBase + k) < castCount; ++k) {
                        const auto& r = s_Results[midBase + k];
                        s_MidHits[k].HasHit = (r.HasHit != 0u);
                        s_MidHits[k].LocalPointY = r.Position[1] - rootT.Position[1];
                        s_MidHits[k].LocalPointZ = r.Position[2] - rootT.Position[2];
                    }
                    const std::uint32_t appIdx = n + (n - 1u);
                    if (appIdx < castCount) {
                        approachHit.HasHit = (s_Results[appIdx].HasHit != 0u);
                        approachHit.Distance = s_Results[appIdx].Distance;
                    }
                }
            }
        }

        float linVel[3]{}, angVel[3]{}, fLocal[3]{}, tLocal[3]{};
        if (s_Physics && s_Physics->GetLinearVelocity) {
            (void)s_Physics->GetLinearVelocity(s_Physics->User, s_Owner, rootRef, linVel);
        }
        if (s_Physics && s_Physics->GetAngularVelocity) {
            (void)s_Physics->GetAngularVelocity(s_Physics->User, s_Owner, rootRef, angVel);
        }

        SolveTrackedGroundContact(*track, s_RoadHits.data(), s_MidHits.data(), approachHit,
                                  linVel, angVel, 0.0f, 0.0f, 1.0f, dt,
                                  s_Deflections.data(), s_Apexes.data(), fLocal, tLocal);

        if (s_Physics && s_Physics->AddForceAtPosition) {
            float fWorld[3]{};
            RotateVec(rootT.Rotation, fLocal, fWorld);
            (void)s_Physics->AddForceAtPosition(s_Physics->User, s_Owner, rootRef, fWorld, rootT.Position);
        }
        if (s_Physics && s_Physics->AddTorque) {
            float tWorld[3]{};
            RotateVec(rootT.Rotation, tLocal, tWorld);
            (void)s_Physics->AddTorque(s_Physics->User, s_Owner, rootRef, tWorld);
        }

        const TrackHull2DResult hull = SolveTrackHull2D(*track, s_Deflections.data(), s_Apexes.data());
        UpdateTrackCatenarySag(*track, hull.TightPerimeter, 0.0f, dt);

        if (s_ProcGeo && s_ProcGeo->UpsertInstancedBatch && track->SimulationLodTier < 2u) {
            std::uint32_t instCount = 0u;
            GenerateTrackShoeInstances(*track, hull, rootT, dt, s_ShoeInstances.data(),
                                       static_cast<std::uint32_t>(s_ShoeInstances.size()), instCount);
            if (instCount > 0u) {
                const char* meshPaths[1] = { track->ShoeMeshPath[0] ? track->ShoeMeshPath : "" };
                const float lodDists[1] = { 180.0f };
                Kite::SDK::InstancedBatchDescPOD desc{};
                desc.StructSize = sizeof(desc);
                desc.Version = Kite::SDK::Version;
                desc.SpeciesId = "kite.vehicle/TrackShoes";
                desc.MaterialPath = track->ShoeMaterialPath[0] ? track->ShoeMaterialPath : nullptr;
                desc.MeshPaths = meshPaths;
                desc.LODDistances = lodDists;
                desc.LODCount = 1u;
                desc.ShadowPolicy = Kite::SDK::FoliageShadowPolicy::NearOnly;
                desc.Visible = 1u;
                desc.RenderFlags = Kite::SDK::kInstancedBatchFlagDisableNanite;
                desc.BoundsMin[0] = rootT.Position[0] - 4.0f; desc.BoundsMin[1] = rootT.Position[1] - 2.0f; desc.BoundsMin[2] = rootT.Position[2] - 4.0f;
                desc.BoundsMax[0] = rootT.Position[0] + 4.0f; desc.BoundsMax[1] = rootT.Position[1] + 2.0f; desc.BoundsMax[2] = rootT.Position[2] + 4.0f;
                desc.CullDistance = 220.0f;
                desc.ScaleToZeroStart = 200.0f;
                desc.DitherTransitionWidth = 10.0f;
                desc.Instances = s_ShoeInstances.data();
                desc.InstanceCount = instCount;
                (void)s_ProcGeo->UpsertInstancedBatch(s_ProcGeo->User, s_Owner, sceneId,
                                                      track->ProceduralBatchId, &desc, &track->ProceduralBatchId);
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
    desc.Schema = kTrackSchemaVersion;
    desc.Required = false;
    desc.ContainsEntityReferences = true;
    desc.Create = createFn;
    desc.Destroy = destroyFn;
    if (withBatch) desc.UpdateBatch = &UpdateTracksBatch;
    desc.PropertySchema = schema;
    desc.ExecutionOrder = kVehiclePhaseExecutionOrder;
    return s_Runtime->RegisterComponentEx(s_Runtime->User, s_Owner, &desc, outHandle);
}

} // namespace

bool RegisterTrackComponents(const Kite::SDK::RuntimeServices* runtime,
                             const Kite::SDK::PhysicsService* physics,
                             const Kite::SDK::ProceduralGeometryService* procGeo,
                             std::uint64_t owner) noexcept {
    if (!runtime || !runtime->RegisterComponentEx) return false;
    s_Runtime = runtime;
    s_Physics = physics;
    s_ProcGeo = procGeo;
    s_Owner = owner;

    if (!RegisterOne(kCrossDriveGearboxTypeId, &kCrossDriveSchema, &CreatePod<CrossDriveGearboxComponent>, &DestroyPod<CrossDriveGearboxComponent>, false, &s_CrossDriveHandle)) return false;
    if (!RegisterOne(kTrackBeltModuleTypeId, &kTrackSchema, &CreatePod<TrackBeltModuleComponent>, &DestroyPod<TrackBeltModuleComponent>, true, &s_TrackHandle)) return false;
    return true;
}

void UnregisterTrackState() noexcept {
    s_CrossDriveHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_TrackHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_ProcGeo = nullptr;
    s_Physics = nullptr;
    s_Runtime = nullptr;
    s_Owner = 0u;
}

Kite::SDK::ComponentTypeHandle GetCrossDriveGearboxHandle() noexcept { return s_CrossDriveHandle; }
Kite::SDK::ComponentTypeHandle GetTrackBeltModuleHandle() noexcept { return s_TrackHandle; }

} // namespace KiteVehicle
