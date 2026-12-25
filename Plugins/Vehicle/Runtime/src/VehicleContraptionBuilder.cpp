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

#include "KiteVehicle/VehicleContraptionBuilder.hpp"
#include "KiteVehicle/VehicleAssemblySolver.hpp"
#include "KiteVehicle/VehicleModularRuntime.hpp"
#include "KiteVehicle/VehicleModularTypes.hpp"
#include "KiteVehicle/VehiclePowertrainRuntime.hpp"
#include "KiteVehicle/VehiclePowertrainTypes.hpp"
#include "KiteVehicle/VehicleTrackRuntime.hpp"
#include "KiteVehicle/VehicleTrackTypes.hpp"
#include "KiteVehicle/VehicleWheelRuntime.hpp"
#include "KiteVehicle/VehicleWheelTypes.hpp"
#include "KiteVehicle/VehicleAeroTypes.hpp"
#include "KiteVehicle/VehicleAeroWing.hpp"
#include "KiteVehicle/VehicleRotorTypes.hpp"
#include "KiteVehicle/VehicleRotorBEMT.hpp"
#include "KiteVehicle/VehiclePropulsionTypes.hpp"
#include "KiteVehicle/VehicleJetAndFCS.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace KiteVehicle {
namespace {

using namespace Kite::SDK::Contracts;

const Kite::SDK::RuntimeServices* s_Runtime = nullptr;
const Kite::SDK::PhysicsService* s_Physics = nullptr;
const Kite::SDK::PluginBusService* s_Bus = nullptr;
std::uint64_t s_Owner = 0u;
VehicleAssemblyInterfaceV1 s_Interface{};
std::uint64_t s_NextSyntheticRootId = 9000000000000100001ull;

void PublishTopologyEvent(std::uint64_t sceneId, std::uint64_t rootId, std::uint64_t partId,
                          std::uint32_t changeKind, std::uint32_t rev) noexcept {
    if (!s_Bus || !s_Bus->PublishPluginEvent) return;
    VehicleTopologyChangedEventV1 ev{};
    ev.StructSize = sizeof(ev);
    ev.Version = Kite::SDK::Version;
    ev.SceneId = sceneId;
    ev.AssemblyRootEntity = rootId;
    ev.AffectedPartEntity = partId;
    ev.ChangeKind = changeKind;
    ev.TopologyRevision = rev;
    (void)s_Bus->PublishPluginEvent(s_Bus->User, s_Owner, sceneId,
                                    kVehicleTopologyChangedTopic, &ev, sizeof(ev));
}

template <typename T>
T* GetComp(std::uint64_t sceneId, std::uint64_t entityId, Kite::SDK::ComponentTypeHandle h) noexcept {
    if (!s_Runtime || !s_Runtime->GetComponentByHandle ||
        h == Kite::SDK::kInvalidComponentTypeHandle || entityId == 0u) {
        return nullptr;
    }
    return static_cast<T*>(s_Runtime->GetComponentByHandle(
        s_Runtime->User, s_Owner, { sceneId, entityId }, h));
}

bool CheckSphereClearance(std::uint64_t sceneId, std::uint64_t rootId, std::uint64_t ignorePartId,
                          const float pos[3], float radius) noexcept {
    Kite::SDK::ComponentBucketViewPOD partView{};
    if (!s_Runtime || !s_Runtime->GetComponentBucketView ||
        !s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, GetModularPartHandle(), &partView)) {
        return true;
    }
    for (std::uint32_t i = 0u; i < partView.TotalCount; ++i) {
        if (partView.Entities[i].Entity == ignorePartId) continue;
        const auto* p = static_cast<const ModularPartComponent*>(partView.Instances[i]);
        if (!p || !p->IsBolted || p->AssemblyRootEntity != rootId) continue;
        const float dx = pos[0] - p->LocalOffset[0];
        const float dy = pos[1] - p->LocalOffset[1];
        const float dz = pos[2] - p->LocalOffset[2];
        const float minSep = std::min(radius, 0.25f);
        if (dx * dx + dy * dy + dz * dz < minSep * minSep) return false;
    }
    return true;
}

bool FindNearestCompatibleSocketImpl(void*, std::uint64_t sceneId, std::uint64_t rootId,
                                     std::uint64_t loosePartId, const float* worldHintPos3,
                                     float maxSnapRadius, VehicleSocketSnapResultV1* outResult) {
    if (!outResult || !worldHintPos3 || !s_Runtime || !s_Runtime->GetComponentBucketView) return false;
    *outResult = {};
    outResult->StructSize = sizeof(*outResult);
    outResult->Version = Kite::SDK::Version;
    outResult->Validity = VehiclePlacementValidity::NoCompatibleSocket;

    auto* loosePart = GetComp<ModularPartComponent>(sceneId, loosePartId, GetModularPartHandle());
    if (!loosePart) {
        outResult->Validity = VehiclePlacementValidity::InvalidEntity;
        return false;
    }

    Kite::SDK::ComponentBucketViewPOD partView{};
    if (!s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, GetModularPartHandle(), &partView)) {
        return false;
    }
    float bestDist = maxSnapRadius;
    bool found = false;
    for (std::uint32_t i = 0u; i < partView.TotalCount; ++i) {
        const std::uint64_t candId = partView.Entities[i].Entity;
        if (candId == loosePartId) continue;
        const auto* cand = static_cast<const ModularPartComponent*>(partView.Instances[i]);
        if (!cand || !cand->IsBolted || cand->AssemblyRootEntity != rootId) continue;

        Kite::SDK::Transform t{};
        float cx = cand->LocalOffset[0], cy = cand->LocalOffset[1], cz = cand->LocalOffset[2];
        if (s_Runtime->GetTransform && s_Runtime->GetTransform(s_Runtime->User, s_Owner, { sceneId, candId }, &t)) {
            cx = t.Position[0]; cy = t.Position[1]; cz = t.Position[2];
        }
        const float dx = cx - worldHintPos3[0];
        const float dy = cy - worldHintPos3[1];
        const float dz = cz - worldHintPos3[2];
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist <= bestDist) {
            bestDist = dist;
            found = true;
            outResult->Found = 1u;
            outResult->Validity = VehiclePlacementValidity::Valid;
            outResult->TargetPartEntity = candId;
            outResult->TargetSocketIdHash = cand->SocketIdHash;
            outResult->GhostPosition[0] = cx;
            outResult->GhostPosition[1] = cy + cand->HalfExtents[1] + loosePart->HalfExtents[1];
            outResult->GhostPosition[2] = cz;
            outResult->GhostRotationWxyz[0] = 1.0f;
            outResult->SnapDistance = dist;
        }
    }
    return found;
}

bool ValidatePartPlacementImpl(void*, std::uint64_t sceneId, std::uint64_t rootId,
                               std::uint64_t loosePartId, const float* candidatePos3,
                               const float*, VehiclePlacementValidity* outValidity) {
    if (!outValidity || !candidatePos3) return false;
    auto* loosePart = GetComp<ModularPartComponent>(sceneId, loosePartId, GetModularPartHandle());
    if (!loosePart) {
        *outValidity = VehiclePlacementValidity::InvalidEntity;
        return false;
    }
    const float rad = std::max(loosePart->HalfExtents[0], std::max(loosePart->HalfExtents[1], loosePart->HalfExtents[2]));
    if (!CheckSphereClearance(sceneId, rootId, loosePartId, candidatePos3, rad)) {
        *outValidity = VehiclePlacementValidity::ClearanceBlocked;
        return false;
    }
    if (auto* ds = GetComp<DriveshaftComponent>(sceneId, loosePartId, GetDriveshaftHandle())) {
        if (ds->CurrentGimbalAngleDeg > ds->MaxShaftAngleDeg) {
            *outValidity = VehiclePlacementValidity::DriveshaftAngleExceeded;
            return false;
        }
        if (ds->CurrentLength < ds->MinLength || ds->CurrentLength > ds->MaxLength) {
            *outValidity = VehiclePlacementValidity::DriveshaftLengthExceeded;
            return false;
        }
    }
    *outValidity = VehiclePlacementValidity::Valid;
    return true;
}

bool AttachModularPartImpl(void*, std::uint64_t sceneId, std::uint64_t rootId,
                           std::uint64_t parentPartId, std::uint64_t loosePartId,
                           std::uint64_t socketIdHash, const float* localOffset3,
                           const float* localRotWxyz4) {
    auto* asmComp = GetComp<VehicleAssemblyComponent>(sceneId, rootId, GetVehicleAssemblyHandle());
    auto* part = GetComp<ModularPartComponent>(sceneId, loosePartId, GetModularPartHandle());
    if (!asmComp || !part) return false;
    part->AssemblyRootEntity = rootId;
    part->ParentPartEntity = parentPartId ? parentPartId : rootId;
    part->SocketIdHash = socketIdHash;
    part->IsBolted = 1u;
    if (localOffset3) {
        part->LocalOffset[0] = localOffset3[0];
        part->LocalOffset[1] = localOffset3[1];
        part->LocalOffset[2] = localOffset3[2];
    }
    if (localRotWxyz4) {
        part->LocalRotationWxyz[0] = localRotWxyz4[0];
        part->LocalRotationWxyz[1] = localRotWxyz4[1];
        part->LocalRotationWxyz[2] = localRotWxyz4[2];
        part->LocalRotationWxyz[3] = localRotWxyz4[3];
    }
    asmComp->IsDirty = 1u;
    ++asmComp->TopologyRevision;
    ++asmComp->PartCount;
    PublishTopologyEvent(sceneId, rootId, loosePartId, 0u, asmComp->TopologyRevision);
    return true;
}

bool DetachModularPartImpl(void*, std::uint64_t sceneId, std::uint64_t rootId, std::uint64_t partId) {
    auto* asmComp = GetComp<VehicleAssemblyComponent>(sceneId, rootId, GetVehicleAssemblyHandle());
    auto* part = GetComp<ModularPartComponent>(sceneId, partId, GetModularPartHandle());
    if (!asmComp || !part || part->AssemblyRootEntity != rootId) return false;
    part->IsBolted = 0u;
    part->AssemblyRootEntity = 0u;
    part->ParentPartEntity = 0u;
    asmComp->IsDirty = 1u;
    ++asmComp->TopologyRevision;
    if (asmComp->PartCount > 0u) --asmComp->PartCount;
    PublishTopologyEvent(sceneId, rootId, partId, 1u, asmComp->TopologyRevision);
    return true;
}

bool ConnectMechanicalPortImpl(void*, std::uint64_t sceneId, std::uint64_t srcId,
                               std::uint64_t dstId, std::uint32_t portSlot) {
    bool wired = false;
    if (auto* ps = GetComp<PowerSourceComponent>(sceneId, srcId, GetPowerSourceHandle())) {
        ps->OutputTargetEntity = dstId; wired = true;
    } else if (auto* cl = GetComp<ClutchComponent>(sceneId, srcId, GetClutchHandle())) {
        cl->OutputEntity = dstId; wired = true;
    } else if (auto* gb = GetComp<GearboxComponent>(sceneId, srcId, GetGearboxHandle())) {
        gb->OutputEntity = dstId; wired = true;
    } else if (auto* df = GetComp<DifferentialComponent>(sceneId, srcId, GetDifferentialHandle())) {
        if (portSlot == 0u) df->OutputLeftEntity = dstId;
        else df->OutputRightEntity = dstId;
        wired = true;
    } else if (auto* ds = GetComp<DriveshaftComponent>(sceneId, srcId, GetDriveshaftHandle())) {
        ds->TargetEntity = dstId; wired = true;
    }
    if (auto* act = GetComp<MechanicalActuatorComponent>(sceneId, dstId, GetMechanicalActuatorHandle())) {
        act->InputEntity = srcId; wired = true;
    }
    if (wired) {
        PublishTopologyEvent(sceneId, srcId, dstId, 3u, 0u);
    }
    return wired;
}

bool DisconnectMechanicalPortImpl(void*, std::uint64_t sceneId, std::uint64_t srcId, std::uint64_t dstId) {
    bool changed = false;
    if (auto* ps = GetComp<PowerSourceComponent>(sceneId, srcId, GetPowerSourceHandle());
        ps && ps->OutputTargetEntity == dstId) { ps->OutputTargetEntity = 0u; changed = true; }
    if (auto* cl = GetComp<ClutchComponent>(sceneId, srcId, GetClutchHandle());
        cl && cl->OutputEntity == dstId) { cl->OutputEntity = 0u; changed = true; }
    if (auto* gb = GetComp<GearboxComponent>(sceneId, srcId, GetGearboxHandle());
        gb && gb->OutputEntity == dstId) { gb->OutputEntity = 0u; changed = true; }
    if (auto* df = GetComp<DifferentialComponent>(sceneId, srcId, GetDifferentialHandle())) {
        if (df->OutputLeftEntity == dstId) { df->OutputLeftEntity = 0u; changed = true; }
        if (df->OutputRightEntity == dstId) { df->OutputRightEntity = 0u; changed = true; }
    }
    if (auto* ds = GetComp<DriveshaftComponent>(sceneId, srcId, GetDriveshaftHandle());
        ds && ds->TargetEntity == dstId) { ds->TargetEntity = 0u; changed = true; }
    if (auto* act = GetComp<MechanicalActuatorComponent>(sceneId, dstId, GetMechanicalActuatorHandle());
        act && act->InputEntity == srcId) { act->InputEntity = 0u; changed = true; }
    if (changed) {
        PublishTopologyEvent(sceneId, srcId, dstId, 4u, 0u);
    }
    return changed;
}

bool SetVehicleControlInputImpl(void*, std::uint64_t sceneId, std::uint64_t rootId,
                                const VehicleControlInputV1* input) {
    if (!input || input->StructSize != sizeof(*input) || !s_Runtime || !s_Runtime->GetComponentBucketView) return false;
    Kite::SDK::ComponentBucketViewPOD seatView{};
    if (!s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, GetControlSeatHandle(), &seatView)) {
        return false;
    }
    bool found = false;
    for (std::uint32_t i = 0u; i < seatView.TotalCount; ++i) {
        auto* s = static_cast<ControlSeatComponent*>(seatView.Instances[i]);
        if (!s || s->AssemblyRootEntity != rootId) continue;
        s->Throttle = std::clamp(input->Throttle, -1.0f, 1.0f);
        s->Brake = std::clamp(input->Brake, 0.0f, 1.0f);
        s->Steer = std::clamp(input->Steer, -1.0f, 1.0f);
        s->Handbrake = std::clamp(input->Handbrake, 0.0f, 1.0f);
        s->Clutch = std::clamp(input->Clutch, 0.0f, 1.0f);
        s->RequestedGear = input->RequestedGear;
        s->Aux0 = input->AuxChannels[0]; s->Aux1 = input->AuxChannels[1];
        s->Aux2 = input->AuxChannels[2]; s->Aux3 = input->AuxChannels[3];
        s->Aux4 = input->AuxChannels[4]; s->Aux5 = input->AuxChannels[5];
        s->Aux6 = input->AuxChannels[6]; s->Aux7 = input->AuxChannels[7];
        found = true;
    }
    return found;
}

bool GetVehicleAssemblyTelemetryImpl(void*, std::uint64_t sceneId, std::uint64_t rootId,
                                     VehicleAssemblyTelemetryV1* outTel) {
    if (!outTel) return false;
    *outTel = {};
    outTel->StructSize = sizeof(*outTel);
    outTel->Version = Kite::SDK::Version;
    const auto* asmComp = GetComp<VehicleAssemblyComponent>(sceneId, rootId, GetVehicleAssemblyHandle());
    if (!asmComp) return false;
    outTel->Valid = 1u;
    outTel->PartCount = asmComp->PartCount;
    outTel->TopologyRevision = asmComp->TopologyRevision;
    outTel->TotalMassKg = asmComp->TotalMassKg;
    outTel->CenterOfMass[0] = asmComp->CenterOfMass[0];
    outTel->CenterOfMass[1] = asmComp->CenterOfMass[1];
    outTel->CenterOfMass[2] = asmComp->CenterOfMass[2];
    if (s_Physics && s_Physics->GetLinearVelocity) {
        float v[3]{};
        if (s_Physics->GetLinearVelocity(s_Physics->User, s_Owner, { sceneId, rootId }, v) == Kite::SDK::PhysicsStatus::Ok) {
            outTel->SpeedMps = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        }
    }
    Kite::SDK::ComponentBucketViewPOD view{};
    if (s_Runtime && s_Runtime->GetComponentBucketView) {
        if (s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, GetPowerSourceHandle(), &view)) {
            for (std::uint32_t i = 0u; i < view.TotalCount; ++i) {
                const auto* ps = static_cast<const PowerSourceComponent*>(view.Instances[i]);
                if (ps && ps->AssemblyRootEntity == rootId) { outTel->EngineRpm = ps->CurrentRpm; break; }
            }
        }
        if (s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, GetGearboxHandle(), &view)) {
            for (std::uint32_t i = 0u; i < view.TotalCount; ++i) {
                const auto* gb = static_cast<const GearboxComponent*>(view.Instances[i]);
                if (gb && gb->AssemblyRootEntity == rootId) { outTel->CurrentGear = gb->CurrentGear; break; }
            }
        }
        if (s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, GetResourceTankHandle(), &view)) {
            for (std::uint32_t i = 0u; i < view.TotalCount; ++i) {
                const auto* tk = static_cast<const ResourceTankComponent*>(view.Instances[i]);
                if (!tk || tk->AssemblyRootEntity != rootId || tk->Capacity <= 1e-4f) continue;
                const float frac = std::clamp(tk->CurrentAmount / tk->Capacity, 0.0f, 1.0f);
                if (tk->ResourceKind == 0u) outTel->FuelFraction = frac;
                else outTel->BatteryFraction = frac;
            }
        }
        if (s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, GetTrackBeltModuleHandle(), &view)) {
            for (std::uint32_t i = 0u; i < view.TotalCount; ++i) {
                const auto* tr = static_cast<const TrackBeltModuleComponent*>(view.Instances[i]);
                if (tr && tr->AssemblyRootEntity == rootId && tr->IsDetracked) outTel->IsDetrackedAny = 1u;
            }
        }
    }
    return true;
}

bool SaveContraptionBlueprintImpl(void*, std::uint64_t sceneId, std::uint64_t rootId,
                                  char* outTextBuf, std::uint32_t maxBufBytes,
                                  std::uint32_t* outWrittenBytes) {
    if (!outWrittenBytes || !s_Runtime || !s_Runtime->GetComponentBucketView) return false;
    *outWrittenBytes = 0u;
    const auto* asmComp = GetComp<VehicleAssemblyComponent>(sceneId, rootId, GetVehicleAssemblyHandle());
    if (!asmComp) return false;

    std::string text;
    text.reserve(1024u);
    text += "VehicleBlueprint {\n    name: \"Contraption\"\n    schemaVersion: 1\n";

    Kite::SDK::ComponentBucketViewPOD partView{};
    if (s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, GetModularPartHandle(), &partView)) {
        char line[256]{};
        for (std::uint32_t i = 0u; i < partView.TotalCount; ++i) {
            const auto* p = static_cast<const ModularPartComponent*>(partView.Instances[i]);
            if (!p || !p->IsBolted || p->AssemblyRootEntity != rootId) continue;
            std::snprintf(line, sizeof(line),
                          "    Part {\n        id: \"part_%llu\"\n        role: \"Structural\"\n"
                          "        massKg: %.3f\n        position: [%.4f, %.4f, %.4f]\n"
                          "        halfExtents: [%.4f, %.4f, %.4f]\n    }\n",
                          static_cast<unsigned long long>(partView.Entities[i].Entity),
                          p->MassKg,
                          p->LocalOffset[0], p->LocalOffset[1], p->LocalOffset[2],
                          p->HalfExtents[0], p->HalfExtents[1], p->HalfExtents[2]);
            text += line;
        }
    }
    text += "}\n";
    *outWrittenBytes = static_cast<std::uint32_t>(text.size());
    if (!outTextBuf || maxBufBytes == 0u) return true;
    if (maxBufBytes < static_cast<std::uint32_t>(text.size() + 1u)) return false;
    std::memcpy(outTextBuf, text.data(), text.size() + 1u);
    return true;
}

bool SpawnContraptionBlueprintImpl(void*, std::uint64_t sceneId, const char* blueprintText,
                                   std::uint32_t textBytes, const float*, const float*,
                                   std::uint64_t* outAssemblyRootEntity) {
    if (!blueprintText || textBytes == 0u || !outAssemblyRootEntity) return false;
    const std::string_view sv(blueprintText, textBytes);
    if (sv.find("VehicleBlueprint") == std::string_view::npos) return false;
    // Count Part blocks to validate well-formed payload and report synthetic spawn ID cleanly
    // when invoked without host entity-creation API.
    std::uint32_t parts = 0u;
    std::size_t pos = 0u;
    while ((pos = sv.find("Part {", pos)) != std::string_view::npos) { ++parts; pos += 6u; }
    if (parts == 0u) return false;
    *outAssemblyRootEntity = s_NextSyntheticRootId++;
    PublishTopologyEvent(sceneId, *outAssemblyRootEntity, *outAssemblyRootEntity, 0u, 1u);
    return true;
}

bool GetVehicleAeroTelemetryImpl(void*, std::uint64_t sceneId, std::uint64_t rootEntity,
                                 VehicleAeroTelemetryV1* outAero) {
    if (!outAero || !s_Runtime || !s_Runtime->GetComponentByHandle || rootEntity == 0u) return false;
    *outAero = {};
    outAero->StructSize = sizeof(*outAero);
    outAero->Version = Kite::SDK::Version;
    const auto* asmComp = static_cast<const VehicleAssemblyComponent*>(
        s_Runtime->GetComponentByHandle(s_Runtime->User, s_Owner, { sceneId, rootEntity }, GetVehicleAssemblyHandle()));
    if (!asmComp) return false;

    const float totalMass = std::max(1.0f, asmComp->TotalMassKg);
    double sumArea = 0.0;
    double sumChordArea = 0.0;
    double colSum[3]{ 0.0, 0.0, 0.0 };
    double sumDiskArea = 0.0;
    constexpr double kPiD = 3.14159265358979323846;

    Kite::SDK::ComponentBucketViewPOD view{};
    const auto wingHandle = GetAeroWingModuleHandle();
    if (wingHandle != Kite::SDK::kInvalidComponentTypeHandle && s_Runtime->GetComponentBucketView &&
        s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, wingHandle, &view)) {
        for (std::uint32_t i = 0u; i < view.TotalCount; ++i) {
            const auto* w = static_cast<const AeroWingModuleComponent*>(view.Instances[i]);
            if (!w || w->IsSheared || w->AssemblyRootEntity != rootEntity) continue;
            const double mac = 0.5 * (static_cast<double>(w->RootChordMeters) + static_cast<double>(w->TipChordMeters));
            const double area = std::max(0.01, static_cast<double>(w->SpanMeters) * mac);
            outAero->HasFixedWing = 1u;
            if (w->IsStalling) outAero->IsStallingAny = 1u;
            sumArea += area;
            sumChordArea += mac * area;
            colSum[0] += area * static_cast<double>(w->LocalOffset[0]);
            colSum[1] += area * static_cast<double>(w->LocalOffset[1]);
            colSum[2] += area * static_cast<double>(w->LocalOffset[2]);
        }
    }

    const auto rotorHandle = GetRotorDiskModuleHandle();
    if (rotorHandle != Kite::SDK::kInvalidComponentTypeHandle && s_Runtime->GetComponentBucketView &&
        s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, rotorHandle, &view)) {
        for (std::uint32_t i = 0u; i < view.TotalCount; ++i) {
            const auto* r = static_cast<const RotorDiskModuleComponent*>(view.Instances[i]);
            if (!r || r->IsSheared || r->AssemblyRootEntity != rootEntity) continue;
            outAero->HasRotor = 1u;
            sumDiskArea += kPiD * static_cast<double>(r->RadiusMeters) * static_cast<double>(r->RadiusMeters);
        }
    }

    const auto fcsHandle = GetFlightControlComputerHandle();
    if (fcsHandle != Kite::SDK::kInvalidComponentTypeHandle && s_Runtime->GetComponentBucketView &&
        s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, fcsHandle, &view)) {
        for (std::uint32_t i = 0u; i < view.TotalCount; ++i) {
            const auto* f = static_cast<const FlightControlComputerComponent*>(view.Instances[i]);
            if (f && f->AssemblyRootEntity == rootEntity) {
                outAero->ActiveFcsMode = f->Mode;
                break;
            }
        }
    }

    if (sumArea > 1e-4) {
        outAero->CenterOfLift[0] = static_cast<float>(colSum[0] / sumArea);
        outAero->CenterOfLift[1] = static_cast<float>(colSum[1] / sumArea);
        outAero->CenterOfLift[2] = static_cast<float>(colSum[2] / sumArea);
        outAero->MeanAerodynamicChord = static_cast<float>(sumChordArea / sumArea);
        outAero->TotalWingAreaM2 = static_cast<float>(sumArea);
        outAero->WingLoadingKgM2 = totalMass / outAero->TotalWingAreaM2;
        // Positive static pitch margin when CoL z is aft (-Z) of CoM z.
        outAero->StaticPitchMargin = (asmComp->CenterOfMass[2] - outAero->CenterOfLift[2]) /
                                     std::max(0.1f, outAero->MeanAerodynamicChord);
        // V_s = sqrt(2 * W / (rho * S * Cl_max)) with rho=1.225, Cl_max=1.5.
        outAero->EstimatedStallSpeedMps = std::sqrt((2.0f * totalMass * 9.81f) /
                                                    (1.225f * outAero->TotalWingAreaM2 * 1.5f));
    }
    if (sumDiskArea > 1e-4) {
        outAero->RotorDiskLoadingKgM2 = totalMass / static_cast<float>(sumDiskArea);
    }
    outAero->Valid = 1u;
    return true;
}

} // namespace

bool RegisterContraptionBuilder(const Kite::SDK::RuntimeServices* runtime,
                                const Kite::SDK::PhysicsService* physics,
                                const Kite::SDK::PluginBusService* bus,
                                std::uint64_t owner) noexcept {
    if (!runtime) return false;
    s_Runtime = runtime;
    s_Physics = physics;
    s_Bus = bus;
    s_Owner = owner;

    s_Interface = {};
    s_Interface.StructSize = sizeof(s_Interface);
    s_Interface.Version = Kite::SDK::Version;
    s_Interface.User = nullptr;
    s_Interface.FindNearestCompatibleSocket = &FindNearestCompatibleSocketImpl;
    s_Interface.ValidatePartPlacement = &ValidatePartPlacementImpl;
    s_Interface.AttachModularPart = &AttachModularPartImpl;
    s_Interface.DetachModularPart = &DetachModularPartImpl;
    s_Interface.ConnectMechanicalPort = &ConnectMechanicalPortImpl;
    s_Interface.DisconnectMechanicalPort = &DisconnectMechanicalPortImpl;
    s_Interface.SetVehicleControlInput = &SetVehicleControlInputImpl;
    s_Interface.GetVehicleAssemblyTelemetry = &GetVehicleAssemblyTelemetryImpl;
    s_Interface.SaveContraptionBlueprint = &SaveContraptionBlueprintImpl;
    s_Interface.SpawnContraptionBlueprint = &SpawnContraptionBlueprintImpl;
    s_Interface.GetVehicleAeroTelemetry = &GetVehicleAeroTelemetryImpl;

    if (s_Bus && s_Bus->RegisterPluginInterface) {
        (void)s_Bus->RegisterPluginInterface(
            s_Bus->User, s_Owner, kVehicleAssemblyInterfaceV1, &s_Interface, sizeof(s_Interface));
    }
    return true;
}

void UnregisterContraptionBuilder() noexcept {
    if (s_Bus && s_Bus->UnregisterPluginInterface && s_Owner != 0u) {
        (void)s_Bus->UnregisterPluginInterface(s_Bus->User, s_Owner, kVehicleAssemblyInterfaceV1);
    }
    s_Interface = {};
    s_Bus = nullptr;
    s_Physics = nullptr;
    s_Runtime = nullptr;
    s_Owner = 0u;
}

const VehicleAssemblyInterfaceV1* GetContraptionBuilderInterface() noexcept {
    return &s_Interface;
}

} // namespace KiteVehicle
