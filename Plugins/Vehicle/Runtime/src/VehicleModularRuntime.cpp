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

#include "KiteVehicle/VehicleModularRuntime.hpp"
#include "KiteVehicle/VehicleModularTypes.hpp"
#include "KiteVehicle/VehicleAssemblySolver.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace KiteVehicle {
namespace {

const Kite::SDK::RuntimeServices* s_Runtime = nullptr;
const Kite::SDK::PhysicsService* s_Physics = nullptr;
std::uint64_t s_Owner = 0u;
Kite::SDK::ComponentTypeHandle s_AssemblyHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_PartHandle = Kite::SDK::kInvalidComponentTypeHandle;
std::vector<ModularPartComponent*> s_ScratchParts;
std::vector<Kite::SDK::EntityRef> s_ScratchPartRefs;

const Kite::SDK::PropertyFieldDescPOD kAssemblyFields[] = {
    KITE_SDK_FIELD(VehicleAssemblyComponent, AssemblyGroupId, "AssemblyGroupId",
                   Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD_EX(VehicleAssemblyComponent, RealismMode, "RealismMode", "Realism Mode", "Powertrain",
                      Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 0.0f, 1.0f, 1.0f, true),
    KITE_SDK_FIELD_EX(VehicleAssemblyComponent, SubSteps, "SubSteps", "Sub-Steps", "Powertrain",
                      Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 1.0f, 16.0f, 1.0f, true),
    KITE_SDK_FIELD(VehicleAssemblyComponent, ImpactShearEnabled, "ImpactShearEnabled",
                   Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(VehicleAssemblyComponent, TotalMassKg, "TotalMassKg",
                   Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(VehicleAssemblyComponent, CenterOfMass, "CenterOfMass",
                   Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(VehicleAssemblyComponent, PrincipalInertia, "PrincipalInertia",
                   Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(VehicleAssemblyComponent, PartCount, "PartCount",
                   Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(VehicleAssemblyComponent, TopologyRevision, "TopologyRevision",
                   Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD(VehicleAssemblyComponent, RootPartEntity, "RootPartEntity",
                   Kite::SDK::PropertyKind::EntityUUID,
                   Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::EntityRef),
};

const Kite::SDK::ComponentSchemaDescPOD kAssemblySchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD),
    kVehicleAssemblySchemaVersion,
    static_cast<std::uint32_t>(sizeof(VehicleAssemblyComponent)),
    static_cast<std::uint32_t>(sizeof(kAssemblyFields) / sizeof(kAssemblyFields[0])),
    kAssemblyFields
};

const Kite::SDK::PropertyFieldDescPOD kModularPartFields[] = {
    KITE_SDK_FIELD(ModularPartComponent, AssemblyRootEntity, "AssemblyRootEntity",
                   Kite::SDK::PropertyKind::EntityUUID,
                   Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::EntityRef),
    KITE_SDK_FIELD(ModularPartComponent, ParentPartEntity, "ParentPartEntity",
                   Kite::SDK::PropertyKind::EntityUUID,
                   Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::EntityRef),
    KITE_SDK_FIELD_EX(ModularPartComponent, PartRole, "PartRole", "Part Role", "Modular",
                      Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 0.0f, 11.0f, 1.0f, true),
    KITE_SDK_FIELD(ModularPartComponent, SubShapeIndex, "SubShapeIndex",
                   Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::ReadOnly),
    KITE_SDK_FIELD_EX(ModularPartComponent, ShapeKind, "ShapeKind", "Shape Kind", "Collider",
                      Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 0.0f, 3.0f, 1.0f, true),
    KITE_SDK_FIELD(ModularPartComponent, IsBolted, "IsBolted",
                   Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ModularPartComponent, IsRootPart, "IsRootPart",
                   Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ModularPartComponent, SocketIdHash, "SocketIdHash",
                   Kite::SDK::PropertyKind::UInt64, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD_EX(ModularPartComponent, MassKg, "MassKg", "Mass (kg)", "Physics",
                      Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default, 0.1f, 500000.0f, 1.0f, true),
    KITE_SDK_FIELD(ModularPartComponent, HalfExtents, "HalfExtents",
                   Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ModularPartComponent, LocalOffset, "LocalOffset",
                   Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ModularPartComponent, LocalRotationWxyz, "LocalRotation",
                   Kite::SDK::PropertyKind::QuatWxyz, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD_EX(ModularPartComponent, BreakImpulseThreshold, "BreakImpulseThreshold", "Break Impulse (N.s)", "Socket",
                      Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default, 10.0f, 1e7f, 100.0f, true),
    KITE_SDK_FIELD(ModularPartComponent, Friction, "Friction",
                   Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(ModularPartComponent, Restitution, "Restitution",
                   Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
};

const Kite::SDK::ComponentSchemaDescPOD kModularPartSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD),
    kModularPartSchemaVersion,
    static_cast<std::uint32_t>(sizeof(ModularPartComponent)),
    static_cast<std::uint32_t>(sizeof(kModularPartFields) / sizeof(kModularPartFields[0])),
    kModularPartFields
};

template <typename T>
void* CreatePod(void*, Kite::SDK::EntityRef, const char*, std::uint32_t) {
    return new T{};
}

template <typename T>
void DestroyPod(void*, void* ptr) {
    delete static_cast<T*>(ptr);
}

void ValidateAssemblyPod(void*, void* ptr) {
    auto* a = static_cast<VehicleAssemblyComponent*>(ptr);
    if (!a) return;
    a->SubSteps = std::clamp<std::uint32_t>(a->SubSteps, 1u, 16u);
    if (a->RealismMode > 1u) a->RealismMode = 0u;
    if (!std::isfinite(a->TotalMassKg) || a->TotalMassKg <= 0.0f) a->TotalMassKg = 1000.0f;
}

void ValidateModularPartPod(void*, void* ptr) {
    auto* p = static_cast<ModularPartComponent*>(ptr);
    if (!p) return;
    if (!std::isfinite(p->MassKg) || p->MassKg <= 0.0f) p->MassKg = 50.0f;
    for (float& v : p->HalfExtents) {
        if (!std::isfinite(v) || v <= 0.01f) v = 0.25f;
    }
    if (!std::isfinite(p->BreakImpulseThreshold) || p->BreakImpulseThreshold < 0.0f) {
        p->BreakImpulseThreshold = 15000.0f;
    }
}

void UpdateAssembliesBatch(void*, void* const* instances, const Kite::SDK::EntityRef* entities,
                           std::uint32_t count, Kite::SDK::Phase phase, float) {
    if (phase != Kite::SDK::Phase::FixedControls || !s_Runtime || !s_Physics || !instances || !entities || count == 0u) {
        return;
    }
    const std::uint64_t sceneId = entities[0].Scene;
    ProcessAssemblyImpacts(s_Physics, s_Owner, sceneId, s_Runtime, s_AssemblyHandle, s_PartHandle);

    Kite::SDK::ComponentBucketViewPOD partView{};
    if (!s_Runtime->GetComponentBucketView ||
        !s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_PartHandle, &partView)) {
        return;
    }

    for (std::uint32_t i = 0u; i < count; ++i) {
        auto* assembly = static_cast<VehicleAssemblyComponent*>(instances[i]);
        if (!assembly || !assembly->IsDirty) continue;
        s_ScratchParts.clear();
        s_ScratchPartRefs.clear();
        for (std::uint32_t p = 0u; p < partView.TotalCount; ++p) {
            auto* part = static_cast<ModularPartComponent*>(partView.Instances[p]);
            if (part && part->IsBolted && part->AssemblyRootEntity == entities[i].Entity) {
                s_ScratchParts.push_back(part);
                s_ScratchPartRefs.push_back(partView.Entities[p]);
            }
        }
        if (!s_ScratchParts.empty()) {
            RebuildAssemblyCompound(s_Physics, s_Owner, entities[i], *assembly,
                                    s_ScratchParts.data(), s_ScratchPartRefs.data(),
                                    static_cast<std::uint32_t>(s_ScratchParts.size()));
        }
    }
}

} // namespace

bool RegisterModularVehicleComponents(const Kite::SDK::RuntimeServices* runtime,
                                      const Kite::SDK::PhysicsService* physics,
                                      std::uint64_t owner) noexcept {
    if (!runtime || !runtime->RegisterComponentEx) return false;
    s_Runtime = runtime;
    s_Physics = physics;
    s_Owner = owner;

    Kite::SDK::ComponentType assemblyType{};
    assemblyType.StructSize = Kite::SDK::kComponentTypeV2Size;
    assemblyType.TypeId = kVehicleAssemblyTypeId;
    assemblyType.Schema = kVehicleAssemblySchemaVersion;
    assemblyType.Required = false;
    assemblyType.ContainsEntityReferences = true;
    assemblyType.Create = &CreatePod<VehicleAssemblyComponent>;
    assemblyType.Destroy = &DestroyPod<VehicleAssemblyComponent>;
    assemblyType.UpdateBatch = &UpdateAssembliesBatch;
    assemblyType.PropertySchema = &kAssemblySchema;
    assemblyType.ExecutionOrder = kVehiclePhaseExecutionOrder;
    assemblyType.PostDeserializeValidate = &ValidateAssemblyPod;
    if (!runtime->RegisterComponentEx(runtime->User, owner, &assemblyType, &s_AssemblyHandle)) {
        return false;
    }

    Kite::SDK::ComponentType partType{};
    partType.StructSize = Kite::SDK::kComponentTypeV2Size;
    partType.TypeId = kModularPartTypeId;
    partType.Schema = kModularPartSchemaVersion;
    partType.Required = false;
    partType.ContainsEntityReferences = true;
    partType.Create = &CreatePod<ModularPartComponent>;
    partType.Destroy = &DestroyPod<ModularPartComponent>;
    partType.PropertySchema = &kModularPartSchema;
    partType.ExecutionOrder = kVehiclePhaseExecutionOrder;
    partType.PostDeserializeValidate = &ValidateModularPartPod;
    if (!runtime->RegisterComponentEx(runtime->User, owner, &partType, &s_PartHandle)) {
        return false;
    }
    return true;
}

void UnregisterModularVehicleState() noexcept {
    s_ScratchParts.clear();
    s_ScratchPartRefs.clear();
    s_AssemblyHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_PartHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_Physics = nullptr;
    s_Runtime = nullptr;
    s_Owner = 0u;
}

Kite::SDK::ComponentTypeHandle GetVehicleAssemblyHandle() noexcept { return s_AssemblyHandle; }
Kite::SDK::ComponentTypeHandle GetModularPartHandle() noexcept { return s_PartHandle; }

} // namespace KiteVehicle
