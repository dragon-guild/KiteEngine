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

#include "Services/PluginPanelHost.hpp"
#include <string>
#include <vector>

namespace Kite {

void PluginPanelHost::RenderUtilityPanels(PluginServiceSession& services,
                                          ImGuiID rightDockId,
                                          ImGuiID bottomDockId,
                                          std::uint64_t sceneId,
                                          std::uint64_t selectedUUID,
                                          bool isPlayMode) {
    std::vector<RegisteredEditorPanelInfo> panels;
    services.GetRegisteredEditorPanels(panels);
    for (const auto& panel : panels) {
        if (!panel.Open ||
            panel.Kind != SDK::EditorPanelKind::UtilityPanel ||
            panel.DefaultSlot == SDK::EditorPanelSlot::ViewportToolbar) {
            continue;
        }

        ImGuiID targetDock = rightDockId;
        if (panel.DefaultSlot == SDK::EditorPanelSlot::BottomDock && bottomDockId != 0) {
            targetDock = bottomDockId;
        }

        if (targetDock != 0 && !m_DockedOnce.contains(panel.PanelId)) {
            ImGui::SetNextWindowDockID(targetDock, ImGuiCond_FirstUseEver);
            m_DockedOnce.insert(panel.PanelId);
        }

        ImGui::SetNextWindowSize(ImVec2(300.0f, 420.0f), ImGuiCond_FirstUseEver);
        const std::string windowLabel = panel.Title + "###PluginPanel_" + panel.PanelId;
        bool open = panel.Open;
        if (ImGui::Begin(windowLabel.c_str(), &open)) {
            services.DrawRegisteredEditorPanel(panel.PanelId.c_str(), sceneId, selectedUUID, isPlayMode);
        }
        ImGui::End();

        if (!open) {
            services.SetEditorPanelOpen(panel.PanelId.c_str(), false);
        }
    }
}

void PluginPanelHost::DrawWindowMenuItems(PluginServiceSession& services,
                                          std::uint64_t sceneId,
                                          std::uint64_t selectedUUID,
                                          bool isPlayMode) {
    std::vector<RegisteredEditorPanelInfo> panels;
    services.GetRegisteredEditorPanels(panels);
    if (panels.empty()) return;

    if (ImGui::BeginMenu("Plugin Tools")) {
        const std::string activeModeId = services.GetActiveViewportModePanelId();
        if (ImGui::MenuItem("Select Mode (None)", "Esc", activeModeId.empty())) {
            services.SetActiveViewportModePanel(nullptr, sceneId, selectedUUID, isPlayMode);
        }
        ImGui::Separator();
        for (const auto& p : panels) {
            const bool checked = (p.Kind == SDK::EditorPanelKind::ViewportMode) ? (activeModeId == p.PanelId) : p.Open;
            if (ImGui::MenuItem(p.Title.c_str(), nullptr, checked)) {
                if (p.Kind == SDK::EditorPanelKind::ViewportMode) {
                    services.SetActiveViewportModePanel(checked ? nullptr : p.PanelId.c_str(),
                                                        sceneId, selectedUUID, isPlayMode);
                } else {
                    services.SetEditorPanelOpen(p.PanelId.c_str(), !checked);
                }
            }
        }
        ImGui::EndMenu();
    }
}

} // namespace Kite
