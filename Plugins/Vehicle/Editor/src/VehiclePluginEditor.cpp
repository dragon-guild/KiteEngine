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

#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <vector>

namespace {

const Kite::SDK::EditorServices* s_Editor = nullptr;
const Kite::SDK::RuntimeServices* s_Runtime = nullptr;
const Kite::SDK::EditorPanelService* s_PanelService = nullptr;
std::uint64_t s_Owner = 0ull;
Kite::SDK::ComponentTypeHandle s_AssemblyHandle = Kite::SDK::kInvalidComponentTypeHandle;

constexpr const char* kTelemetryPanelId = "kite.vehicle/TelemetryPanel";
constexpr const char* kVehicleTemplateId = "kite.vehicle/VehicleTemplate";

void DrawTelemetryPanel(void*, const Kite::SDK::EditorPanelContextPOD* ctx) {
    if (!s_PanelService || s_Owner == 0ull || !ctx) return;

    const std::uint64_t sceneId = ctx->ActiveSceneId;
    const std::uint64_t targetUUID = ctx->PrimaryTargetEntityUUID;

    if (s_PanelService->TextColored) {
        s_PanelService->TextColored(
            s_PanelService->User, s_Owner,
            ctx->IsPlayMode != 0u ? Kite::SDK::EditorPanelTone::Accent : Kite::SDK::EditorPanelTone::Muted,
            ctx->IsPlayMode != 0u ? "Session: Play Mode (Live Physics)" : "Session: Edit Mode");
    }

    if (s_Runtime && s_Runtime->ResolveComponentType && s_AssemblyHandle == Kite::SDK::kInvalidComponentTypeHandle) {
        s_Runtime->ResolveComponentType(s_Runtime->User, s_Owner, KiteVehicle::kVehicleAssemblyTypeId, &s_AssemblyHandle);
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
                                        "No VehicleAssembly component found on the selected entity.");
        }
        return;
    }

    if (s_PanelService->FindEntitiesWithComponent && s_PanelService->SelectEntity) {
        std::array<std::uint64_t, 16> uuids{};
        std::uint32_t total = 0u;
        if (s_PanelService->FindEntitiesWithComponent(
                s_PanelService->User, s_Owner, sceneId, KiteVehicle::kVehicleAssemblyTypeId,
                uuids.data(), static_cast<std::uint32_t>(uuids.size()), &total) == Kite::SDK::EditorPanelStatus::Ok &&
            total > 1u) {
            const std::uint32_t count = std::min<std::uint32_t>(total, static_cast<std::uint32_t>(uuids.size()));
            std::int32_t currentIdx = 0;
            std::vector<std::string> labels(count);
            std::vector<const char*> ptrs(count);
            for (std::uint32_t i = 0u; i < count; ++i) {
                char buf[64]{};
                std::snprintf(buf, sizeof(buf), "Assembly #%llu", static_cast<unsigned long long>(uuids[i]));
                labels[i] = buf;
                ptrs[i] = labels[i].c_str();
                if (uuids[i] == targetUUID) currentIdx = static_cast<std::int32_t>(i);
            }
            if (s_PanelService->Combo &&
                s_PanelService->Combo(s_PanelService->User, s_Owner, "Target Vehicle", &currentIdx, ptrs.data(), count) &&
                currentIdx >= 0 && static_cast<std::uint32_t>(currentIdx) < count) {
                s_PanelService->SelectEntity(s_PanelService->User, s_Owner, sceneId,
                                             uuids[static_cast<std::uint32_t>(currentIdx)]);
            }
        }
    }

    if (s_PanelService->SectionHeader &&
        s_PanelService->SectionHeader(s_PanelService->User, s_Owner, "Assembly Summary", true)) {
        char buf[96]{};
        if (s_PanelService->Text) {
            std::snprintf(buf, sizeof(buf), "Total Mass: %.1f kg", assembly->TotalMassKg);
            s_PanelService->Text(s_PanelService->User, s_Owner, buf);
            std::snprintf(buf, sizeof(buf), "Bolted Parts: %u  (Rev %u)", assembly->PartCount, assembly->TopologyRevision);
            s_PanelService->Text(s_PanelService->User, s_Owner, buf);
            std::snprintf(buf, sizeof(buf), "CoM (local): [%.2f, %.2f, %.2f] m",
                          assembly->CenterOfMass[0], assembly->CenterOfMass[1], assembly->CenterOfMass[2]);
            s_PanelService->Text(s_PanelService->User, s_Owner, buf);
            std::snprintf(buf, sizeof(buf), "Realism Mode: %s (%u sub-steps)",
                          assembly->RealismMode == static_cast<std::uint32_t>(KiteVehicle::PowertrainRealismMode::FullMechanical)
                              ? "FullMechanical"
                              : "ArcadeAssist",
                          assembly->SubSteps);
            s_PanelService->Text(s_PanelService->User, s_Owner, buf);
        }
        if (s_PanelService->Spacing) s_PanelService->Spacing(s_PanelService->User, s_Owner);
        if (s_PanelService->Button && s_PanelService->Button(s_PanelService->User, s_Owner, "Rebuild Assembly")) {
            assembly->IsDirty = 1u;
        }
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
    if (s_Runtime && s_Runtime->ResolveComponentType) {
        (void)s_Runtime->ResolveComponentType(s_Runtime->User, s_Owner, KiteVehicle::kVehicleAssemblyTypeId, &s_AssemblyHandle);
    }

    s_PanelService = static_cast<const Kite::SDK::EditorPanelService*>(
        host->get_service(host->user_data, Kite::SDK::EditorPanelServiceId, sizeof(Kite::SDK::EditorPanelService)));
    if (s_PanelService && s_PanelService->RegisterIconFile) {
        (void)s_PanelService->RegisterIconFile(s_PanelService->User, s_Owner,
                                               "kite.vehicle/vehicle", "Resources/Icons/vehicle.svg");
    }
    if (s_PanelService && s_PanelService->RegisterPanel) {
        Kite::SDK::EditorPanelDescPOD panel{};
        panel.StructSize = sizeof(panel);
        panel.Version = Kite::SDK::Version;
        panel.PanelId = kTelemetryPanelId;
        panel.Title = "Vehicle Telemetry";
        panel.ShortLabel = "Vehicle";
        panel.IconName = "kite.vehicle/vehicle";
        panel.Tooltip = "Modular vehicle assembly telemetry & rebuild controls";
        panel.LinkedViewportToolId = nullptr;
        panel.TargetComponentTypeId = KiteVehicle::kVehicleAssemblyTypeId;
        panel.Kind = Kite::SDK::EditorPanelKind::UtilityPanel;
        panel.DefaultSlot = Kite::SDK::EditorPanelSlot::RightDock;
        panel.SortOrder = 200;
        panel.Draw = &DrawTelemetryPanel;
        (void)s_PanelService->RegisterPanel(s_PanelService->User, s_Owner, &panel);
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
        tmpl.ActivatePanelId = nullptr;
        tmpl.SortOrder = 40;
        (void)s_PanelService->RegisterEntityTemplate(s_PanelService->User, s_Owner, &tmpl);
    }
    return true;
}

KITE_PLUGIN_EXPORT void kite_plugin_stop() noexcept {
    if (s_PanelService && s_PanelService->UnregisterEntityTemplate && s_Owner != 0ull) {
        s_PanelService->UnregisterEntityTemplate(s_PanelService->User, s_Owner, kVehicleTemplateId);
    }
    if (s_PanelService && s_PanelService->UnregisterPanel && s_Owner != 0ull) {
        s_PanelService->UnregisterPanel(s_PanelService->User, s_Owner, kTelemetryPanelId);
    }
    if (s_PanelService && s_PanelService->UnregisterIcon && s_Owner != 0ull) {
        s_PanelService->UnregisterIcon(s_PanelService->User, s_Owner, "kite.vehicle/vehicle");
    }
    s_AssemblyHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_PanelService = nullptr;
    s_Runtime = nullptr;
    s_Editor = nullptr;
    s_Owner = 0ull;
}
