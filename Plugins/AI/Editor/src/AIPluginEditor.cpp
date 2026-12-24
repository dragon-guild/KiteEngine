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

#include "AIEditorInternal.hpp"

namespace KiteAI::Editor {

const Kite::SDK::EditorServices* EditorSvc = nullptr;
const Kite::SDK::RuntimeServices* RuntimeSvc = nullptr;
const Kite::SDK::EditorPanelService* PanelSvc = nullptr;
const Kite::SDK::EditorViewportToolService* ViewportToolsSvc = nullptr;
std::uint64_t EditorOwner = 0u;
AIOverlayFlags OverlayFlags{};

} // namespace KiteAI::Editor

#if defined(KITE_PLUGIN_DESCRIPTOR) && defined(KITE_PLUGIN_ID) && defined(KITE_PLUGIN_MODULE_NAME)
KITE_PLUGIN_DESCRIPTOR(KITE_PLUGIN_ID, KITE_PLUGIN_MODULE_NAME)
#endif

KITE_PLUGIN_EXPORT bool kite_plugin_start(const Kite::PluginRuntime::PluginHostApi* host) noexcept {
    try {
        using namespace KiteAI::Editor;
        if (!host || host->struct_size != sizeof(*host) ||
            host->abi_version != Kite::PluginRuntime::kPluginAbiVersion || !host->get_service) {
            return false;
        }
        EditorOwner = host->owner_id;
        EditorSvc = static_cast<const Kite::SDK::EditorServices*>(
            host->get_service(host->user_data, Kite::SDK::EditorService, sizeof(Kite::SDK::EditorServices)));
        if (!EditorSvc || EditorSvc != KiteEditorHost_GetV1()) return false;

        if (!EditorSvc->RegisterInspector(EditorSvc->User, EditorOwner, "kite.ai/AIAgent", DrawAIAgentInspector, nullptr) ||
            !EditorSvc->RegisterInspector(EditorSvc->User, EditorOwner, "kite.ai/AIPerception", DrawAIPerceptionInspector, nullptr) ||
            !EditorSvc->RegisterInspector(EditorSvc->User, EditorOwner, "kite.ai/AIStimulusSource", DrawAIStimulusInspector, nullptr) ||
            !EditorSvc->RegisterInspector(EditorSvc->User, EditorOwner, "kite.ai/AIEnvironmentQuery", DrawAIEQSInspector, nullptr)) {
            return false;
        }

        RuntimeSvc = static_cast<const Kite::SDK::RuntimeServices*>(
            host->get_service(host->user_data, Kite::SDK::RuntimeService, sizeof(Kite::SDK::RuntimeServices)));
        PanelSvc = static_cast<const Kite::SDK::EditorPanelService*>(
            host->get_service(host->user_data, Kite::SDK::EditorPanelServiceId, sizeof(Kite::SDK::EditorPanelService)));
        ViewportToolsSvc = static_cast<const Kite::SDK::EditorViewportToolService*>(
            host->get_service(host->user_data, Kite::SDK::EditorViewportToolServiceId, sizeof(Kite::SDK::EditorViewportToolService)));

        if (PanelSvc && PanelSvc->RegisterIconFile) {
            (void)PanelSvc->RegisterIconFile(PanelSvc->User, EditorOwner, kAIIconName, kAIIconRelPath);
        }
        if (PanelSvc && PanelSvc->RegisterPanel) {
            Kite::SDK::EditorPanelDescPOD panel{};
            panel.StructSize = sizeof(panel);
            panel.Version = Kite::SDK::Version;
            panel.PanelId = kAIPanelId;
            panel.Title = "AI Debugger";
            panel.ShortLabel = "AI";
            panel.IconName = kAIIconName;
            panel.Tooltip = "Live Behavior Tree path, Blackboard, Perception threat, and default-off debug overlays";
            panel.TargetComponentTypeId = "kite.ai/AIAgent";
            panel.Kind = Kite::SDK::EditorPanelKind::UtilityPanel;
            panel.DefaultSlot = Kite::SDK::EditorPanelSlot::RightDock;
            panel.SortOrder = 40;
            panel.Draw = &DrawAIDebugPanel;
            (void)PanelSvc->RegisterPanel(PanelSvc->User, EditorOwner, &panel);
        }
        if (PanelSvc && PanelSvc->RegisterEntityTemplate) {
            Kite::SDK::EditorEntityTemplateDescPOD tmpl{};
            tmpl.StructSize = sizeof(tmpl);
            tmpl.Version = Kite::SDK::Version;
            tmpl.TemplateId = kAIAgentTemplateId;
            tmpl.DisplayName = "AI Agent";
            tmpl.IconName = kAIIconName;
            tmpl.ComponentTypeId = "kite.ai/AIAgent";
            tmpl.SortOrder = 40;
            (void)PanelSvc->RegisterEntityTemplate(PanelSvc->User, EditorOwner, &tmpl);
        }
        if (ViewportToolsSvc && ViewportToolsSvc->RegisterViewportTool) {
            Kite::SDK::ViewportToolCallbacksPOD tool{};
            tool.StructSize = sizeof(tool);
            tool.Version = Kite::SDK::Version;
            tool.ToolId = kAIOverlayToolId;
            tool.DisplayName = "AI Debug Overlay";
            tool.IsActive = &AIOverlayIsActive;
            tool.WantsCapture = &AIOverlayWantsCapture;
            tool.OnViewportEvent = &AIOverlayOnEvent;
            tool.OnDrawOverlay = &AIOverlayOnDraw;
            (void)ViewportToolsSvc->RegisterViewportTool(ViewportToolsSvc->User, EditorOwner, &tool);
        }
        return true;
    } catch (...) {
        return false;
    }
}

KITE_PLUGIN_EXPORT void kite_plugin_stop() noexcept {
    using namespace KiteAI::Editor;
    if (ViewportToolsSvc && ViewportToolsSvc->UnregisterViewportTool && EditorOwner != 0u) {
        ViewportToolsSvc->UnregisterViewportTool(ViewportToolsSvc->User, EditorOwner, kAIOverlayToolId);
    }
    if (PanelSvc && EditorOwner != 0u) {
        if (PanelSvc->UnregisterEntityTemplate) {
            PanelSvc->UnregisterEntityTemplate(PanelSvc->User, EditorOwner, kAIAgentTemplateId);
        }
        if (PanelSvc->UnregisterPanel) {
            PanelSvc->UnregisterPanel(PanelSvc->User, EditorOwner, kAIPanelId);
        }
        if (PanelSvc->UnregisterIcon) {
            PanelSvc->UnregisterIcon(PanelSvc->User, EditorOwner, kAIIconName);
        }
    }
    ViewportToolsSvc = nullptr;
    PanelSvc = nullptr;
    RuntimeSvc = nullptr;
    EditorSvc = nullptr;
    EditorOwner = 0u;
    OverlayFlags = {};
}
