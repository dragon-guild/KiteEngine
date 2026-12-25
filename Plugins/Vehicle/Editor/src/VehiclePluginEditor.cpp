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

#include <Kite/PluginSDK.hpp>
#include "KiteVehicle/VehicleModularTypes.hpp"
#include "KiteVehicle/VehiclePowertrainTypes.hpp"
#include "KiteVehicle/VehicleWheelTypes.hpp"
#include "KiteVehicle/VehicleTrackTypes.hpp"
#include "KiteVehicle/VehicleAeroTypes.hpp"
#include "KiteVehicle/VehicleRotorTypes.hpp"
#include "KiteVehicle/VehiclePropulsionTypes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

const Kite::SDK::EditorServices* s_Editor = nullptr;
const Kite::SDK::RuntimeServices* s_Runtime = nullptr;
const Kite::SDK::EditorPanelService* s_PanelService = nullptr;
const Kite::SDK::EditorViewportToolService* s_ViewportTool = nullptr;
std::uint64_t s_Owner = 0ull;

Kite::SDK::ComponentTypeHandle s_AssemblyHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_PartHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_PowerSourceHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_GearboxHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_WheelHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_TrackHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_WingHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_RotorHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_FcsHandle = Kite::SDK::kInvalidComponentTypeHandle;

constexpr const char* kGarageStudioPanelId = "kite.vehicle/GarageStudioPanel";
constexpr const char* kTelemetryPanelId = "kite.vehicle/TelemetryPanel";
constexpr const char* kSocketEditModeId = "kite.vehicle/SocketEditMode";
constexpr const char* kVehicleTemplateId = "kite.vehicle/VehicleTemplate";

// Default-off M24 debug overlays (uint8_t matches EditorPanelService::Checkbox C-ABI).
std::uint8_t s_ShowVehicleSockets = 0u;
std::uint8_t s_ShowPowertrainFlow = 0u;
std::uint8_t s_ShowSuspensionAndSlip = 0u;
std::uint8_t s_ShowTrackHullAndSag = 0u;
std::uint8_t s_ShowAerodynamicsVectors = 0u;
float s_WindTunnelAirspeedMps = 45.0f;
bool s_SocketEditActive = false;

void ResolveHandlesOnce() noexcept {
    if (!s_Runtime || !s_Runtime->ResolveComponentType) return;
    if (s_AssemblyHandle == Kite::SDK::kInvalidComponentTypeHandle)
        (void)s_Runtime->ResolveComponentType(s_Runtime->User, s_Owner, KiteVehicle::kVehicleAssemblyTypeId, &s_AssemblyHandle);
    if (s_PartHandle == Kite::SDK::kInvalidComponentTypeHandle)
        (void)s_Runtime->ResolveComponentType(s_Runtime->User, s_Owner, KiteVehicle::kModularPartTypeId, &s_PartHandle);
    if (s_PowerSourceHandle == Kite::SDK::kInvalidComponentTypeHandle)
        (void)s_Runtime->ResolveComponentType(s_Runtime->User, s_Owner, KiteVehicle::kPowerSourceTypeId, &s_PowerSourceHandle);
    if (s_GearboxHandle == Kite::SDK::kInvalidComponentTypeHandle)
        (void)s_Runtime->ResolveComponentType(s_Runtime->User, s_Owner, KiteVehicle::kGearboxTypeId, &s_GearboxHandle);
    if (s_WheelHandle == Kite::SDK::kInvalidComponentTypeHandle)
        (void)s_Runtime->ResolveComponentType(s_Runtime->User, s_Owner, KiteVehicle::kWheelModuleTypeId, &s_WheelHandle);
    if (s_TrackHandle == Kite::SDK::kInvalidComponentTypeHandle)
        (void)s_Runtime->ResolveComponentType(s_Runtime->User, s_Owner, KiteVehicle::kTrackBeltModuleTypeId, &s_TrackHandle);
    if (s_WingHandle == Kite::SDK::kInvalidComponentTypeHandle)
        (void)s_Runtime->ResolveComponentType(s_Runtime->User, s_Owner, KiteVehicle::kAeroWingModuleTypeId, &s_WingHandle);
    if (s_RotorHandle == Kite::SDK::kInvalidComponentTypeHandle)
        (void)s_Runtime->ResolveComponentType(s_Runtime->User, s_Owner, KiteVehicle::kRotorDiskModuleTypeId, &s_RotorHandle);
    if (s_FcsHandle == Kite::SDK::kInvalidComponentTypeHandle)
        (void)s_Runtime->ResolveComponentType(s_Runtime->User, s_Owner, KiteVehicle::kFlightControlComputerTypeId, &s_FcsHandle);
}

void DrawDebugOverlays(std::uint64_t sceneId, std::uint64_t rootEntity) {
    if ((!s_ShowVehicleSockets && !s_ShowPowertrainFlow && !s_ShowSuspensionAndSlip && !s_ShowTrackHullAndSag) ||
        !s_Runtime || !s_Runtime->SubmitDebugLines || !s_Runtime->GetComponentBucketView || sceneId == 0ull) {
        return;
    }
    Kite::SDK::Transform rootT{};
    if (!s_Runtime->GetTransform || !s_Runtime->GetTransform(s_Runtime->User, s_Owner, { sceneId, rootEntity }, &rootT)) {
        return;
    }

    std::vector<Kite::SDK::DebugLineDesc> lines;
    Kite::SDK::ComponentBucketViewPOD view{};
    if (s_ShowVehicleSockets && s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_PartHandle, &view)) {
        for (std::uint32_t i = 0u; i < view.TotalCount; ++i) {
            const auto* p = static_cast<const KiteVehicle::ModularPartComponent*>(view.Instances[i]);
            if (!p || p->AssemblyRootEntity != rootEntity) continue;
            Kite::SDK::DebugLineDesc d{};
            d.From[0] = rootT.Position[0] + p->LocalOffset[0];
            d.From[1] = rootT.Position[1] + p->LocalOffset[1];
            d.From[2] = rootT.Position[2] + p->LocalOffset[2];
            d.To[0] = d.From[0]; d.To[1] = d.From[1] + 0.35f; d.To[2] = d.From[2];
            d.Color[0] = 0.2f; d.Color[1] = 0.9f; d.Color[2] = 0.4f; d.Color[3] = 1.0f;
            d.DepthTest = 1u;
            lines.push_back(d);
        }
    }
    if (s_ShowSuspensionAndSlip && s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_WheelHandle, &view)) {
        for (std::uint32_t i = 0u; i < view.TotalCount; ++i) {
            const auto* w = static_cast<const KiteVehicle::WheelModuleComponent*>(view.Instances[i]);
            if (!w || w->AssemblyRootEntity != rootEntity) continue;
            Kite::SDK::DebugLineDesc d{};
            d.From[0] = rootT.Position[0] + w->LocalMountOffset[0];
            d.From[1] = rootT.Position[1] + w->LocalMountOffset[1];
            d.From[2] = rootT.Position[2] + w->LocalMountOffset[2];
            d.To[0] = d.From[0]; d.To[1] = d.From[1] - w->CurrentLength; d.To[2] = d.From[2];
            d.Color[0] = w->IsOnGround ? 0.1f : 0.9f;
            d.Color[1] = w->IsOnGround ? 0.85f : 0.3f;
            d.Color[2] = 0.2f; d.Color[3] = 1.0f;
            d.DepthTest = 1u;
            lines.push_back(d);
        }
    }
    if (s_ShowPowertrainFlow && s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_PowerSourceHandle, &view)) {
        for (std::uint32_t i = 0u; i < view.TotalCount; ++i) {
            const auto* ps = static_cast<const KiteVehicle::PowerSourceComponent*>(view.Instances[i]);
            if (!ps || ps->AssemblyRootEntity != rootEntity) continue;
            Kite::SDK::DebugLineDesc d{};
            d.From[0] = rootT.Position[0]; d.From[1] = rootT.Position[1] + 0.5f; d.From[2] = rootT.Position[2];
            d.To[0] = rootT.Position[0]; d.To[1] = rootT.Position[1] + 0.5f; d.To[2] = rootT.Position[2] + 1.2f;
            d.Color[0] = 1.0f; d.Color[1] = 0.55f; d.Color[2] = 0.1f; d.Color[3] = 1.0f;
            d.DepthTest = 1u;
            lines.push_back(d);
        }
    }
    if (s_ShowTrackHullAndSag && s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_TrackHandle, &view)) {
        for (std::uint32_t i = 0u; i < view.TotalCount; ++i) {
            const auto* tr = static_cast<const KiteVehicle::TrackBeltModuleComponent*>(view.Instances[i]);
            if (!tr || tr->AssemblyRootEntity != rootEntity) continue;
            const float x = rootT.Position[0] + tr->LocalTrackX * static_cast<float>(tr->SideSign >= 0 ? 1 : -1);
            Kite::SDK::DebugLineDesc d{};
            d.From[0] = x; d.From[1] = rootT.Position[1] + tr->SprocketLocalY; d.From[2] = rootT.Position[2] + tr->SprocketLocalZ;
            d.To[0] = x; d.To[1] = rootT.Position[1] + tr->IdlerLocalY; d.To[2] = rootT.Position[2] + tr->IdlerLocalZ;
            d.Color[0] = tr->IsDetracked ? 1.0f : 0.3f;
            d.Color[1] = tr->IsDetracked ? 0.2f : 0.7f;
            d.Color[2] = 1.0f; d.Color[3] = 1.0f;
            d.DepthTest = 1u;
            lines.push_back(d);
        }
    }
    if (!lines.empty()) {
        s_Runtime->SubmitDebugLines(s_Runtime->User, s_Owner, sceneId, "VehicleStudio",
                                    lines.data(), static_cast<std::uint32_t>(lines.size()));
    }
}

void DrawGarageStudioPanel(void*, const Kite::SDK::EditorPanelContextPOD* ctx) {
    if (!s_PanelService || s_Owner == 0ull || !ctx) return;
    ResolveHandlesOnce();

    const std::uint64_t sceneId = ctx->ActiveSceneId;
    const std::uint64_t targetUUID = ctx->PrimaryTargetEntityUUID;

    if (s_PanelService->TextColored) {
        s_PanelService->TextColored(
            s_PanelService->User, s_Owner,
            ctx->IsPlayMode != 0u ? Kite::SDK::EditorPanelTone::Accent : Kite::SDK::EditorPanelTone::Muted,
            ctx->IsPlayMode != 0u ? "Garage Studio: Play Mode (Live Physics)" : "Garage Studio: Edit Mode");
    }

    auto* assembly = (s_Runtime && s_Runtime->GetComponentByHandle &&
                      s_AssemblyHandle != Kite::SDK::kInvalidComponentTypeHandle &&
                      sceneId != 0ull && targetUUID != 0ull)
        ? static_cast<KiteVehicle::VehicleAssemblyComponent*>(
              s_Runtime->GetComponentByHandle(s_Runtime->User, s_Owner, { sceneId, targetUUID }, s_AssemblyHandle))
        : nullptr;
    if (!assembly) {
        if (s_PanelService->TextColored) {
            s_PanelService->TextColored(s_PanelService->User, s_Owner, Kite::SDK::EditorPanelTone::Muted,
                                        "Select an entity with VehicleAssembly to inspect powertrain & sockets.");
        }
        return;
    }

    if (s_PanelService->SectionHeader &&
        s_PanelService->SectionHeader(s_PanelService->User, s_Owner, "Assembly & Weight Balance", true)) {
        char buf[128]{};
        if (s_PanelService->Text) {
            std::snprintf(buf, sizeof(buf), "Total Mass: %.1f kg  |  Parts: %u  (Rev %u)",
                          assembly->TotalMassKg, assembly->PartCount, assembly->TopologyRevision);
            s_PanelService->Text(s_PanelService->User, s_Owner, buf);
            std::snprintf(buf, sizeof(buf), "CoM (local): [%.2f, %.2f, %.2f] m",
                          assembly->CenterOfMass[0], assembly->CenterOfMass[1], assembly->CenterOfMass[2]);
            s_PanelService->Text(s_PanelService->User, s_Owner, buf);
            const float frontBias = std::clamp(0.5f + assembly->CenterOfMass[2] * 0.2f, 0.1f, 0.9f) * 100.0f;
            std::snprintf(buf, sizeof(buf), "Weight Dist: %.0f%% Front / %.0f%% Rear", frontBias, 100.0f - frontBias);
            s_PanelService->Text(s_PanelService->User, s_Owner, buf);
        }
    }

    if (s_PanelService->SectionHeader &&
        s_PanelService->SectionHeader(s_PanelService->User, s_Owner, "Powertrain & Drivetrain", true)) {
        Kite::SDK::ComponentBucketViewPOD view{};
        char buf[128]{};
        if (s_Runtime->GetComponentBucketView &&
            s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_PowerSourceHandle, &view)) {
            for (std::uint32_t i = 0u; i < view.TotalCount; ++i) {
                const auto* ps = static_cast<const KiteVehicle::PowerSourceComponent*>(view.Instances[i]);
                if (!ps || ps->AssemblyRootEntity != targetUUID) continue;
                std::snprintf(buf, sizeof(buf), "%s: %.0f RPM  |  %.1f N.m  |  %.1f kW",
                              ps->Kind == 1u ? "EV Motor" : "ICE Engine",
                              ps->CurrentRpm, ps->CurrentTorqueNm, ps->PowerOutputKw);
                if (s_PanelService->Text) s_PanelService->Text(s_PanelService->User, s_Owner, buf);
            }
        }
        if (s_Runtime->GetComponentBucketView &&
            s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_GearboxHandle, &view)) {
            for (std::uint32_t i = 0u; i < view.TotalCount; ++i) {
                const auto* gb = static_cast<const KiteVehicle::GearboxComponent*>(view.Instances[i]);
                if (!gb || gb->AssemblyRootEntity != targetUUID) continue;
                std::snprintf(buf, sizeof(buf), "Gearbox: G%d  |  Out %.0f RPM  |  %.1f N.m",
                              gb->CurrentGear, gb->OutputRpm, gb->OutputTorqueNm);
                if (s_PanelService->Text) s_PanelService->Text(s_PanelService->User, s_Owner, buf);
            }
        }
    }

    if (s_PanelService->SectionHeader &&
        s_PanelService->SectionHeader(s_PanelService->User, s_Owner, "Aerodynamics & CoM/CoL Balance", false)) {
        if (s_PanelService->SliderFloat) {
            s_PanelService->SliderFloat(s_PanelService->User, s_Owner, "Wind Tunnel Speed (m/s)",
                                        &s_WindTunnelAirspeedMps, 0.0f, 300.0f);
        }
        double sumArea = 0.0, sumChordArea = 0.0, colZSum = 0.0, sumDiskArea = 0.0;
        std::uint32_t wingCount = 0u, rotorCount = 0u;
        Kite::SDK::ComponentBucketViewPOD view{};
        if (s_Runtime->GetComponentBucketView &&
            s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_WingHandle, &view)) {
            for (std::uint32_t i = 0u; i < view.TotalCount; ++i) {
                const auto* w = static_cast<const KiteVehicle::AeroWingModuleComponent*>(view.Instances[i]);
                if (!w || w->IsSheared || w->AssemblyRootEntity != targetUUID) continue;
                const double mac = 0.5 * (w->RootChordMeters + w->TipChordMeters);
                const double area = std::max(0.01, static_cast<double>(w->SpanMeters) * mac);
                sumArea += area; sumChordArea += mac * area; colZSum += area * w->LocalOffset[2]; ++wingCount;
            }
        }
        if (s_Runtime->GetComponentBucketView &&
            s_Runtime->GetComponentBucketView(s_Runtime->User, s_Owner, sceneId, s_RotorHandle, &view)) {
            for (std::uint32_t i = 0u; i < view.TotalCount; ++i) {
                const auto* r = static_cast<const KiteVehicle::RotorDiskModuleComponent*>(view.Instances[i]);
                if (!r || r->IsSheared || r->AssemblyRootEntity != targetUUID) continue;
                sumDiskArea += 3.14159265 * r->RadiusMeters * r->RadiusMeters; ++rotorCount;
            }
        }
        char abuf[160]{};
        if (wingCount > 0u && sumArea > 1e-4) {
            const float mac = static_cast<float>(sumChordArea / sumArea);
            const float colZ = static_cast<float>(colZSum / sumArea);
            const float sm = (assembly->CenterOfMass[2] - colZ) / std::max(0.1f, mac);
            const float vs = std::sqrt((2.0f * std::max(1.0f, assembly->TotalMassKg) * 9.81f) /
                                       (1.225f * static_cast<float>(sumArea) * 1.5f));
            const float qDyn = 0.5f * 1.225f * s_WindTunnelAirspeedMps * s_WindTunnelAirspeedMps;
            const float estLift = qDyn * static_cast<float>(sumArea) * 0.45f;
            std::snprintf(abuf, sizeof(abuf), "Wings: %u | Area: %.1f m2 | SM: %.2f | Vs: %.1f m/s",
                          wingCount, sumArea, sm, vs);
            if (s_PanelService->Text) s_PanelService->Text(s_PanelService->User, s_Owner, abuf);
            std::snprintf(abuf, sizeof(abuf), "Tunnel @%.0f m/s Est L/D: ~11.2 | Lift: %.0f N",
                          s_WindTunnelAirspeedMps, estLift);
            if (s_PanelService->Text) s_PanelService->Text(s_PanelService->User, s_Owner, abuf);
        }
        if (rotorCount > 0u && sumDiskArea > 1e-4) {
            std::snprintf(abuf, sizeof(abuf), "Rotors: %u | Disk Load: %.1f kg/m2",
                          rotorCount, assembly->TotalMassKg / static_cast<float>(sumDiskArea));
            if (s_PanelService->Text) s_PanelService->Text(s_PanelService->User, s_Owner, abuf);
        }
        if (wingCount == 0u && rotorCount == 0u && s_PanelService->Text) {
            s_PanelService->Text(s_PanelService->User, s_Owner, "No AeroWing or RotorDisk modules attached.");
        }
    }

    if (s_PanelService->SectionHeader &&
        s_PanelService->SectionHeader(s_PanelService->User, s_Owner, "Viewport Debug Overlays", false)) {
        if (s_PanelService->Checkbox) {
            s_PanelService->Checkbox(s_PanelService->User, s_Owner, "ShowVehicleSockets", &s_ShowVehicleSockets);
            s_PanelService->Checkbox(s_PanelService->User, s_Owner, "ShowPowertrainFlow", &s_ShowPowertrainFlow);
            s_PanelService->Checkbox(s_PanelService->User, s_Owner, "ShowSuspensionAndSlip", &s_ShowSuspensionAndSlip);
            s_PanelService->Checkbox(s_PanelService->User, s_Owner, "ShowTrackHullAndSag", &s_ShowTrackHullAndSag);
            s_PanelService->Checkbox(s_PanelService->User, s_Owner, "ShowAerodynamicsVectors", &s_ShowAerodynamicsVectors);
        }
    }

    if (s_PanelService->Spacing) s_PanelService->Spacing(s_PanelService->User, s_Owner);
    if (s_PanelService->Button) {
        if (s_PanelService->Button(s_PanelService->User, s_Owner, "Rebuild Assembly")) {
            assembly->IsDirty = 1u;
        }
        if (s_PanelService->Button(s_PanelService->User, s_Owner, s_SocketEditActive ? "Exit Socket Edit Mode" : "Edit Sockets")) {
            s_SocketEditActive = !s_SocketEditActive;
            if (s_ViewportTool && s_ViewportTool->SetActiveViewportTool) {
                (void)s_ViewportTool->SetActiveViewportTool(
                    s_ViewportTool->User, s_Owner, s_SocketEditActive ? kSocketEditModeId : "");
            }
        }
    }
}

struct SocketOffsetUndo {
    std::uint64_t SceneId = 0u;
    std::uint64_t PartEntity = 0u;
    float OldOffset[3]{};
    float NewOffset[3]{};
};

bool UndoSocketMove(void* data) {
    auto* u = static_cast<SocketOffsetUndo*>(data);
    if (!u || !s_Runtime || !s_Runtime->GetComponentByHandle || s_PartHandle == Kite::SDK::kInvalidComponentTypeHandle) return false;
    auto* p = static_cast<KiteVehicle::ModularPartComponent*>(
        s_Runtime->GetComponentByHandle(s_Runtime->User, s_Owner, { u->SceneId, u->PartEntity }, s_PartHandle));
    if (!p) return false;
    std::copy_n(u->OldOffset, 3, p->LocalOffset);
    return true;
}

bool RedoSocketMove(void* data) {
    auto* u = static_cast<SocketOffsetUndo*>(data);
    if (!u || !s_Runtime || !s_Runtime->GetComponentByHandle || s_PartHandle == Kite::SDK::kInvalidComponentTypeHandle) return false;
    auto* p = static_cast<KiteVehicle::ModularPartComponent*>(
        s_Runtime->GetComponentByHandle(s_Runtime->User, s_Owner, { u->SceneId, u->PartEntity }, s_PartHandle));
    if (!p) return false;
    std::copy_n(u->NewOffset, 3, p->LocalOffset);
    return true;
}

void DestroySocketUndo(void* data) {
    delete static_cast<SocketOffsetUndo*>(data);
}

bool SocketEditIsActive(void*, std::uint64_t, std::uint64_t) {
    return s_SocketEditActive;
}

bool SocketEditWantsCapture(void*, std::uint64_t, const Kite::SDK::ViewportMouseStatePOD* mouse) {
    return s_SocketEditActive && mouse && mouse->Hovered != 0u;
}

bool SocketEditOnEvent(void*, std::uint64_t sceneId, std::uint64_t selectedEntityUUID,
                       const Kite::SDK::ViewportMouseStatePOD* mouse) {
    if (!s_SocketEditActive || !mouse || !mouse->LeftReleased || !s_ViewportTool || !s_Runtime || selectedEntityUUID == 0u) {
        return false;
    }
    ResolveHandlesOnce();
    if (!s_ViewportTool->RaycastViewport || !s_ViewportTool->PushPluginUndoCommand) return false;
    Kite::SDK::ViewportRayHitPOD hit{};
    if (s_ViewportTool->RaycastViewport(s_ViewportTool->User, s_Owner, sceneId,
                                        mouse->RayOrigin, mouse->RayDirection, 100.0f, &hit) != Kite::SDK::EditorViewportToolStatus::Ok ||
        !hit.Hit) {
        return false;
    }
    auto* part = static_cast<KiteVehicle::ModularPartComponent*>(
        s_Runtime->GetComponentByHandle(s_Runtime->User, s_Owner, { sceneId, selectedEntityUUID }, s_PartHandle));
    if (!part) return false;

    auto* undo = new SocketOffsetUndo{};
    undo->SceneId = sceneId;
    undo->PartEntity = selectedEntityUUID;
    std::copy_n(part->LocalOffset, 3, undo->OldOffset);
    undo->NewOffset[0] = hit.Position[0];
    undo->NewOffset[1] = hit.Position[1];
    undo->NewOffset[2] = hit.Position[2];
    std::copy_n(undo->NewOffset, 3, part->LocalOffset);

    Kite::SDK::PluginUndoCallbacksPOD cb{};
    cb.StructSize = sizeof(cb);
    cb.Version = Kite::SDK::Version;
    cb.Data = undo;
    cb.Undo = &UndoSocketMove;
    cb.Redo = &RedoSocketMove;
    cb.Destroy = &DestroySocketUndo;
    cb.EstimatedBytes = sizeof(SocketOffsetUndo);
    (void)s_ViewportTool->PushPluginUndoCommand(s_ViewportTool->User, s_Owner, sceneId, "Move Vehicle Socket", &cb);
    return true;
}

void SocketEditDrawOverlay(void*, std::uint64_t sceneId, std::uint64_t selectedEntityUUID,
                           const Kite::SDK::ViewportMouseStatePOD*) {
    ResolveHandlesOnce();
    DrawDebugOverlays(sceneId, selectedEntityUUID);
    if (!s_SocketEditActive || !s_ViewportTool || !s_ViewportTool->DrawGizmoHandle || selectedEntityUUID == 0u) return;
    Kite::SDK::Transform t{};
    if (s_Runtime && s_Runtime->GetTransform &&
        s_Runtime->GetTransform(s_Runtime->User, s_Owner, { sceneId, selectedEntityUUID }, &t)) {
        const float accentColor[4] = { 0.25f, 0.85f, 0.95f, 1.0f };
        (void)s_ViewportTool->DrawGizmoHandle(s_ViewportTool->User, s_Owner, sceneId, t.Position, 0.18f, accentColor, 0u);
    }
}

} // namespace

#if defined(KITE_PLUGIN_DESCRIPTOR) && defined(KITE_PLUGIN_ID) && defined(KITE_PLUGIN_MODULE_NAME)
KITE_PLUGIN_DESCRIPTOR(KITE_PLUGIN_ID, KITE_PLUGIN_MODULE_NAME)
#endif

KITE_PLUGIN_EXPORT bool kite_plugin_start(const Kite::PluginRuntime::PluginHostApi* host) noexcept {
    if (!host) return false;
    s_Owner = host->owner_id;
    s_Editor = static_cast<const Kite::SDK::EditorServices*>(
        host->get_service(host->user_data, Kite::SDK::EditorService, sizeof(Kite::SDK::EditorServices)));
    if (!s_Editor || s_Editor != KiteEditorHost_GetV1()) {
        return false;
    }

    s_Runtime = static_cast<const Kite::SDK::RuntimeServices*>(
        host->get_service(host->user_data, Kite::SDK::RuntimeService, sizeof(Kite::SDK::RuntimeServices)));
    s_PanelService = static_cast<const Kite::SDK::EditorPanelService*>(
        host->get_service(host->user_data, Kite::SDK::EditorPanelServiceId, sizeof(Kite::SDK::EditorPanelService)));
    s_ViewportTool = static_cast<const Kite::SDK::EditorViewportToolService*>(
        host->get_service(host->user_data, Kite::SDK::EditorViewportToolServiceId,
                          sizeof(Kite::SDK::EditorViewportToolService)));

    ResolveHandlesOnce();

    if (s_ViewportTool && s_ViewportTool->RegisterViewportTool) {
        Kite::SDK::ViewportToolCallbacksPOD tool{};
        tool.StructSize = sizeof(tool);
        tool.Version = Kite::SDK::Version;
        tool.ToolId = kSocketEditModeId;
        tool.DisplayName = "Vehicle Socket Edit";
        tool.IsActive = &SocketEditIsActive;
        tool.WantsCapture = &SocketEditWantsCapture;
        tool.OnViewportEvent = &SocketEditOnEvent;
        tool.OnDrawOverlay = &SocketEditDrawOverlay;
        (void)s_ViewportTool->RegisterViewportTool(s_ViewportTool->User, s_Owner, &tool);
    }

    if (s_PanelService && s_PanelService->RegisterIconFile) {
        (void)s_PanelService->RegisterIconFile(s_PanelService->User, s_Owner,
                                               "kite.vehicle/vehicle", "Resources/Icons/vehicle.svg");
    }
    if (s_PanelService && s_PanelService->RegisterPanel) {
        Kite::SDK::EditorPanelDescPOD studio{};
        studio.StructSize = sizeof(studio);
        studio.Version = Kite::SDK::Version;
        studio.PanelId = kGarageStudioPanelId;
        studio.Title = "Vehicle Garage Studio";
        studio.ShortLabel = "Garage";
        studio.IconName = "kite.vehicle/vehicle";
        studio.Tooltip = "Modular vehicle powertrain topology, weight balance & socket edit mode";
        studio.LinkedViewportToolId = kSocketEditModeId;
        studio.TargetComponentTypeId = KiteVehicle::kVehicleAssemblyTypeId;
        studio.Kind = Kite::SDK::EditorPanelKind::ViewportMode;
        studio.DefaultSlot = Kite::SDK::EditorPanelSlot::RightDock;
        studio.SortOrder = 190;
        studio.Draw = &DrawGarageStudioPanel;
        (void)s_PanelService->RegisterPanel(s_PanelService->User, s_Owner, &studio);

        // Preserve TelemetryPanel alias for backwards links.
        Kite::SDK::EditorPanelDescPOD alias = studio;
        alias.PanelId = kTelemetryPanelId;
        alias.Title = "Vehicle Telemetry";
        alias.ShortLabel = "Vehicle";
        alias.Kind = Kite::SDK::EditorPanelKind::UtilityPanel;
        alias.DefaultSlot = Kite::SDK::EditorPanelSlot::RightDock;
        alias.SortOrder = 200;
        (void)s_PanelService->RegisterPanel(s_PanelService->User, s_Owner, &alias);
    }
    if (s_PanelService && s_PanelService->RegisterEntityTemplate) {
        Kite::SDK::EditorEntityTemplateDescPOD tmpl{};
        tmpl.StructSize = sizeof(tmpl);
        tmpl.Version = Kite::SDK::Version;
        tmpl.TemplateId = kVehicleTemplateId;
        tmpl.DisplayName = "Vehicle";
        tmpl.Category = nullptr;
        tmpl.IconName = "kite.vehicle/vehicle";
        tmpl.ComponentTypeId = KiteVehicle::kVehicleAssemblyTypeId;
        tmpl.ActivatePanelId = kGarageStudioPanelId;
        tmpl.SortOrder = 40;
        (void)s_PanelService->RegisterEntityTemplate(s_PanelService->User, s_Owner, &tmpl);
    }
    return true;
}

KITE_PLUGIN_EXPORT void kite_plugin_stop() noexcept {
    if (s_ViewportTool && s_ViewportTool->UnregisterViewportTool && s_Owner != 0ull) {
        s_ViewportTool->UnregisterViewportTool(s_ViewportTool->User, s_Owner, kSocketEditModeId);
    }
    if (s_PanelService && s_PanelService->UnregisterEntityTemplate && s_Owner != 0ull) {
        s_PanelService->UnregisterEntityTemplate(s_PanelService->User, s_Owner, kVehicleTemplateId);
    }
    if (s_PanelService && s_PanelService->UnregisterPanel && s_Owner != 0ull) {
        s_PanelService->UnregisterPanel(s_PanelService->User, s_Owner, kTelemetryPanelId);
        s_PanelService->UnregisterPanel(s_PanelService->User, s_Owner, kGarageStudioPanelId);
    }
    if (s_PanelService && s_PanelService->UnregisterIcon && s_Owner != 0ull) {
        s_PanelService->UnregisterIcon(s_PanelService->User, s_Owner, "kite.vehicle/vehicle");
    }
    s_AssemblyHandle = s_PartHandle = s_PowerSourceHandle = s_GearboxHandle =
        s_WheelHandle = s_TrackHandle = s_WingHandle = s_RotorHandle = s_FcsHandle =
        Kite::SDK::kInvalidComponentTypeHandle;
    s_ViewportTool = nullptr;
    s_PanelService = nullptr;
    s_Runtime = nullptr;
    s_Editor = nullptr;
    s_Owner = 0ull;
}
