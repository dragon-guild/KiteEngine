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

#include "PluginServicesInternal.hpp"
#include "PluginSDKConfig.hpp"
#include <Kite/JobSystem.hpp>
#include <algorithm>

namespace Kite::PluginServicesDetail {
namespace {

bool ValidateWidgetAccess(void* user,
                          std::uint64_t owner,
                          PluginServiceSession::State*& outState) {
    auto* state = static_cast<PluginServiceSession::State*>(user);
    if (!state || !state->Alive) return false;
    if (state->Thread != std::this_thread::get_id() || JobSystem::GetActiveTaskDepth() != 0) return false;
    if (!state->Access(owner)) return false;
    if (!state->EditorPanelHost.CanDraw || !state->EditorPanelHost.CanDraw(state->EditorPanelHost.User)) {
        return false;
    }
    outState = state;
    return true;
}

bool SectionHeaderImpl(void* user, std::uint64_t owner, const char* label, bool defaultOpen) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !label || !state->EditorPanelHost.SectionHeader) return false;
    return Checked([&] { return state->EditorPanelHost.SectionHeader(state->EditorPanelHost.User, label, defaultOpen); });
}

void SeparatorImpl(void* user, std::uint64_t owner) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !state->EditorPanelHost.Separator) return;
    Checked([&] { state->EditorPanelHost.Separator(state->EditorPanelHost.User); return true; });
}

void SameLineImpl(void* user, std::uint64_t owner, float spacing) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !state->EditorPanelHost.SameLine) return;
    Checked([&] { state->EditorPanelHost.SameLine(state->EditorPanelHost.User, spacing); return true; });
}

void SpacingImpl(void* user, std::uint64_t owner) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !state->EditorPanelHost.Spacing) return;
    Checked([&] { state->EditorPanelHost.Spacing(state->EditorPanelHost.User); return true; });
}

void BeginDisabledImpl(void* user, std::uint64_t owner, bool disabled) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !state->EditorPanelHost.BeginDisabled) return;
    Checked([&] { state->EditorPanelHost.BeginDisabled(state->EditorPanelHost.User, disabled); return true; });
}

void EndDisabledImpl(void* user, std::uint64_t owner) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !state->EditorPanelHost.EndDisabled) return;
    Checked([&] { state->EditorPanelHost.EndDisabled(state->EditorPanelHost.User); return true; });
}

bool BeginTabBarImpl(void* user, std::uint64_t owner, const char* id) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !id || !state->EditorPanelHost.BeginTabBar) return false;
    return Checked([&] { return state->EditorPanelHost.BeginTabBar(state->EditorPanelHost.User, id); });
}

bool BeginTabItemImpl(void* user, std::uint64_t owner, const char* label) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !label || !state->EditorPanelHost.BeginTabItem) return false;
    return Checked([&] { return state->EditorPanelHost.BeginTabItem(state->EditorPanelHost.User, label); });
}

void EndTabItemImpl(void* user, std::uint64_t owner) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !state->EditorPanelHost.EndTabItem) return;
    Checked([&] { state->EditorPanelHost.EndTabItem(state->EditorPanelHost.User); return true; });
}

void EndTabBarImpl(void* user, std::uint64_t owner) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !state->EditorPanelHost.EndTabBar) return;
    Checked([&] { state->EditorPanelHost.EndTabBar(state->EditorPanelHost.User); return true; });
}

void TextImpl(void* user, std::uint64_t owner, const char* text) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !text || !state->EditorPanelHost.Text) return;
    Checked([&] { state->EditorPanelHost.Text(state->EditorPanelHost.User, text); return true; });
}

void TextColoredImpl(void* user, std::uint64_t owner, SDK::EditorPanelTone tone, const char* text) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !text || !state->EditorPanelHost.TextColored) return;
    Checked([&] { state->EditorPanelHost.TextColored(state->EditorPanelHost.User, tone, text); return true; });
}

void TooltipImpl(void* user, std::uint64_t owner, const char* text) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !text || !state->EditorPanelHost.Tooltip) return;
    Checked([&] { state->EditorPanelHost.Tooltip(state->EditorPanelHost.User, text); return true; });
}

bool ButtonImpl(void* user, std::uint64_t owner, const char* label) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !label || !state->EditorPanelHost.Button) return false;
    return Checked([&] { return state->EditorPanelHost.Button(state->EditorPanelHost.User, label); });
}

bool ToggleButtonImpl(void* user, std::uint64_t owner, const char* label, std::uint8_t* inOutActive) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !label || !inOutActive || !state->EditorPanelHost.ToggleButton) {
        return false;
    }
    return Checked([&] { return state->EditorPanelHost.ToggleButton(state->EditorPanelHost.User, label, inOutActive); });
}

bool CheckboxImpl(void* user, std::uint64_t owner, const char* label, std::uint8_t* inOutValue) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !label || !inOutValue || !state->EditorPanelHost.Checkbox) {
        return false;
    }
    return Checked([&] { return state->EditorPanelHost.Checkbox(state->EditorPanelHost.User, label, inOutValue); });
}

bool DragFloatImpl(void* user, std::uint64_t owner, const char* label, float* value, float speed) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !label || !value || !state->EditorPanelHost.DragFloat) {
        return false;
    }
    return Checked([&] { return state->EditorPanelHost.DragFloat(state->EditorPanelHost.User, label, value, speed); });
}

bool DragIntImpl(void* user,
                 std::uint64_t owner,
                 const char* label,
                 std::int32_t* value,
                 float speed,
                 std::int32_t minVal,
                 std::int32_t maxVal) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !label || !value || !state->EditorPanelHost.DragInt) return false;
    return Checked([&] {
        return state->EditorPanelHost.DragInt(state->EditorPanelHost.User, label, value, speed, minVal, maxVal);
    });
}

bool SliderFloatImpl(void* user, std::uint64_t owner, const char* label, float* value, float minVal, float maxVal) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !label || !value || !state->EditorPanelHost.SliderFloat) {
        return false;
    }
    return Checked([&] {
        return state->EditorPanelHost.SliderFloat(state->EditorPanelHost.User, label, value, minVal, maxVal);
    });
}

bool SliderIntImpl(void* user,
                   std::uint64_t owner,
                   const char* label,
                   std::int32_t* value,
                   std::int32_t minVal,
                   std::int32_t maxVal) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !label || !value || !state->EditorPanelHost.SliderInt) return false;
    return Checked([&] {
        return state->EditorPanelHost.SliderInt(state->EditorPanelHost.User, label, value, minVal, maxVal);
    });
}

bool ComboImpl(void* user,
               std::uint64_t owner,
               const char* label,
               std::int32_t* currentItem,
               const char* const* items,
               std::uint32_t itemCount) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !label || !currentItem || !items || itemCount == 0u ||
        !state->EditorPanelHost.Combo) {
        return false;
    }
    return Checked([&] {
        return state->EditorPanelHost.Combo(state->EditorPanelHost.User, label, currentItem, items, itemCount);
    });
}

bool SegmentedButtonsImpl(void* user,
                          std::uint64_t owner,
                          const char* id,
                          std::int32_t* inOutCurrentIndex,
                          const char* const* labels,
                          std::uint32_t count,
                          std::uint32_t columns) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !id || !inOutCurrentIndex || !labels || count == 0u ||
        !state->EditorPanelHost.SegmentedButtons) {
        return false;
    }
    return Checked([&] {
        return state->EditorPanelHost.SegmentedButtons(
            state->EditorPanelHost.User, id, inOutCurrentIndex, labels, count, columns);
    });
}

bool ColorEdit4Impl(void* user, std::uint64_t owner, const char* label, float* rgba4) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !label || !rgba4 || !state->EditorPanelHost.ColorEdit4) {
        return false;
    }
    return Checked([&] { return state->EditorPanelHost.ColorEdit4(state->EditorPanelHost.User, label, rgba4); });
}

bool InputTextImpl(void* user, std::uint64_t owner, const char* label, char* buffer, std::uint32_t bufferBytes) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !label || !buffer || bufferBytes == 0u ||
        !state->EditorPanelHost.InputText) {
        return false;
    }
    return Checked([&] {
        return state->EditorPanelHost.InputText(state->EditorPanelHost.User, label, buffer, bufferBytes);
    });
}

bool AssetDropPickerImpl(void* user,
                         std::uint64_t owner,
                         const char* label,
                         char* pathBuffer,
                         std::uint32_t bufferBytes,
                         const char* extensionFilter) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !label || !pathBuffer || bufferBytes == 0u ||
        !state->EditorPanelHost.AssetDropPicker) {
        return false;
    }
    return Checked([&] {
        return state->EditorPanelHost.AssetDropPicker(
            state->EditorPanelHost.User, label, pathBuffer, bufferBytes, extensionFilter);
    });
}

bool ViewportToolIconButtonImpl(void* user,
                                std::uint64_t owner,
                                const char* id,
                                const char* iconName,
                                const char* shortLabel,
                                const char* tooltip,
                                bool active) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !id || id[0] == '\0' ||
        !state->EditorPanelHost.ViewportToolIconButton) {
        return false;
    }
    return Checked([&] {
        return state->EditorPanelHost.ViewportToolIconButton(
            state->EditorPanelHost.User, id, iconName, shortLabel, tooltip, active);
    });
}

void OpenToolPopoverImpl(void* user, std::uint64_t owner, const char* id) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !id || id[0] == '\0' ||
        !state->EditorPanelHost.OpenToolPopover) {
        return;
    }
    Checked([&] {
        state->EditorPanelHost.OpenToolPopover(state->EditorPanelHost.User, id);
        return true;
    });
}

bool BeginToolPopoverImpl(void* user, std::uint64_t owner, const char* id) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !id || id[0] == '\0' ||
        !state->EditorPanelHost.BeginToolPopover) {
        return false;
    }
    return Checked([&] {
        return state->EditorPanelHost.BeginToolPopover(state->EditorPanelHost.User, id);
    });
}

void EndToolPopoverImpl(void* user, std::uint64_t owner) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !state->EditorPanelHost.EndToolPopover) {
        return;
    }
    Checked([&] {
        state->EditorPanelHost.EndToolPopover(state->EditorPanelHost.User);
        return true;
    });
}

bool CompactSliderFloatImpl(void* user,
                            std::uint64_t owner,
                            const char* label,
                            float* value,
                            float minVal,
                            float maxVal,
                            float width,
                            const char* format) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !label || !value ||
        !state->EditorPanelHost.CompactSliderFloat) {
        return false;
    }
    return Checked([&] {
        return state->EditorPanelHost.CompactSliderFloat(
            state->EditorPanelHost.User, label, value, minVal, maxVal, width, format);
    });
}

bool CompactSliderIntImpl(void* user,
                          std::uint64_t owner,
                          const char* label,
                          std::int32_t* value,
                          std::int32_t minVal,
                          std::int32_t maxVal,
                          float width) {
    PluginServiceSession::State* state = nullptr;
    if (!ValidateWidgetAccess(user, owner, state) || !label || !value ||
        !state->EditorPanelHost.CompactSliderInt) {
        return false;
    }
    return Checked([&] {
        return state->EditorPanelHost.CompactSliderInt(
            state->EditorPanelHost.User, label, value, minVal, maxVal, width);
    });
}

} // namespace

void InitEditorPanelWidgetCallbacks(PluginServiceSession::State& state) {
    state.EditorPanelApi.SectionHeader = &SectionHeaderImpl;
    state.EditorPanelApi.Separator = &SeparatorImpl;
    state.EditorPanelApi.SameLine = &SameLineImpl;
    state.EditorPanelApi.Spacing = &SpacingImpl;
    state.EditorPanelApi.BeginDisabled = &BeginDisabledImpl;
    state.EditorPanelApi.EndDisabled = &EndDisabledImpl;
    state.EditorPanelApi.BeginTabBar = &BeginTabBarImpl;
    state.EditorPanelApi.BeginTabItem = &BeginTabItemImpl;
    state.EditorPanelApi.EndTabItem = &EndTabItemImpl;
    state.EditorPanelApi.EndTabBar = &EndTabBarImpl;
    state.EditorPanelApi.Text = &TextImpl;
    state.EditorPanelApi.TextColored = &TextColoredImpl;
    state.EditorPanelApi.Tooltip = &TooltipImpl;
    state.EditorPanelApi.Button = &ButtonImpl;
    state.EditorPanelApi.ToggleButton = &ToggleButtonImpl;
    state.EditorPanelApi.Checkbox = &CheckboxImpl;
    state.EditorPanelApi.DragFloat = &DragFloatImpl;
    state.EditorPanelApi.DragInt = &DragIntImpl;
    state.EditorPanelApi.SliderFloat = &SliderFloatImpl;
    state.EditorPanelApi.SliderInt = &SliderIntImpl;
    state.EditorPanelApi.Combo = &ComboImpl;
    state.EditorPanelApi.SegmentedButtons = &SegmentedButtonsImpl;
    state.EditorPanelApi.ColorEdit4 = &ColorEdit4Impl;
    state.EditorPanelApi.InputText = &InputTextImpl;
    state.EditorPanelApi.AssetDropPicker = &AssetDropPickerImpl;
    state.EditorPanelApi.ViewportToolIconButton = &ViewportToolIconButtonImpl;
    state.EditorPanelApi.OpenToolPopover = &OpenToolPopoverImpl;
    state.EditorPanelApi.BeginToolPopover = &BeginToolPopoverImpl;
    state.EditorPanelApi.EndToolPopover = &EndToolPopoverImpl;
    state.EditorPanelApi.CompactSliderFloat = &CompactSliderFloatImpl;
    state.EditorPanelApi.CompactSliderInt = &CompactSliderIntImpl;
}

} // namespace Kite::PluginServicesDetail

namespace Kite {
using namespace Kite::PluginServicesDetail;

void PluginServiceSession::SetEditorPanelHost(const EditorPanelHostCallbacks* host, std::shared_ptr<void> lifetime) {
    if (!m_State || m_State->Thread != std::this_thread::get_id()) return;
    if (host) {
        m_State->EditorPanelHost = *host;
        m_State->EditorPanelHostLifetime = std::move(lifetime);
        if (m_State->EditorPanelHost.RegisterPluginIconSvg) {
            for (const auto& [name, icon] : m_State->PluginIcons) {
                if (!icon || !icon->Active || !m_State->Access(icon->Owner)) continue;
                Checked([&] {
                    return m_State->EditorPanelHost.RegisterPluginIconSvg(
                        m_State->EditorPanelHost.User, name.c_str(), icon->SvgContent.c_str());
                });
            }
        }
    } else {
        m_State->EditorPanelHost = {};
        m_State->EditorPanelHostLifetime.reset();
    }
}

void PluginServiceSession::GetRegisteredEditorPanels(std::vector<RegisteredEditorPanelInfo>& outPanels) const {
    outPanels.clear();
    if (!m_State || !m_State->Alive || m_State->Thread != std::this_thread::get_id()) return;
    outPanels.reserve(m_State->EditorPanels.size());
    for (const auto& [id, panel] : m_State->EditorPanels) {
        if (!panel || !panel->Active || !m_State->Access(panel->Owner)) continue;
        RegisteredEditorPanelInfo info{};
        info.PanelId = id;
        info.Title = panel->Title;
        info.ShortLabel = panel->ShortLabel;
        info.IconName = panel->IconName;
        info.Tooltip = panel->Tooltip;
        info.LinkedViewportToolId = panel->LinkedViewportToolId;
        info.TargetComponentTypeId = panel->TargetComponentTypeId;
        info.Kind = panel->Desc.Kind;
        info.DefaultSlot = panel->Desc.DefaultSlot;
        info.SortOrder = panel->Desc.SortOrder;
        info.Owner = panel->Owner;
        info.ActiveMode = (info.Kind == SDK::EditorPanelKind::ViewportMode) &&
                          (m_State->ActiveViewportModePanelId == id);
        info.Open = (info.Kind == SDK::EditorPanelKind::ViewportMode) ? (info.ActiveMode && panel->Open) : panel->Open;
        info.HasViewportBottomBar = (panel->Desc.DrawViewportBottomBar != nullptr);
        outPanels.push_back(std::move(info));
    }
    std::sort(outPanels.begin(), outPanels.end(), [](const RegisteredEditorPanelInfo& a, const RegisteredEditorPanelInfo& b) {
        if (a.SortOrder != b.SortOrder) return a.SortOrder < b.SortOrder;
        return a.PanelId < b.PanelId;
    });
}

std::string PluginServiceSession::GetActiveViewportModePanelId() const {
    if (!m_State || !m_State->Alive || m_State->Thread != std::this_thread::get_id()) return {};
    return m_State->ActiveViewportModePanelId;
}

std::string PluginServiceSession::GetActiveViewportModeTitle() const {
    if (!m_State || !m_State->Alive || m_State->Thread != std::this_thread::get_id() ||
        m_State->ActiveViewportModePanelId.empty()) {
        return {};
    }
    const auto it = m_State->EditorPanels.find(m_State->ActiveViewportModePanelId);
    if (it == m_State->EditorPanels.end() || !it->second || !it->second->Active) return {};
    return it->second->Title;
}

bool PluginServiceSession::SetActiveViewportModePanel(const char* panelId,
                                                      std::uint64_t sceneId,
                                                      std::uint64_t selectedEntityUUID,
                                                      bool isPlayMode) {
    if (!m_State || !m_State->Alive || m_State->Thread != std::this_thread::get_id() ||
        JobSystem::GetActiveTaskDepth() != 0) {
        return false;
    }
    if (panelId && panelId[0] != '\0') {
        const auto it = m_State->EditorPanels.find(panelId);
        if (it == m_State->EditorPanels.end() || !it->second || !it->second->Active ||
            it->second->Desc.Kind != SDK::EditorPanelKind::ViewportMode) {
            return false;
        }
    }

    if (!m_State->ActiveViewportModePanelId.empty() &&
        (!panelId || m_State->ActiveViewportModePanelId != panelId)) {
        if (const auto prevIt = m_State->EditorPanels.find(m_State->ActiveViewportModePanelId);
            prevIt != m_State->EditorPanels.end() && prevIt->second && prevIt->second->Active) {
            if (prevIt->second->Desc.OnDeactivated && m_State->Access(prevIt->second->Owner)) {
                const auto ctx = BuildEditorPanelContext(*m_State, *prevIt->second, sceneId, selectedEntityUUID, isPlayMode);
                Checked([&] { prevIt->second->Desc.OnDeactivated(prevIt->second->Desc.User, &ctx); return true; });
            }
            if (!prevIt->second->LinkedViewportToolId.empty() &&
                m_State->ExplicitActiveViewportToolId == prevIt->second->LinkedViewportToolId) {
                m_State->ExplicitActiveViewportToolId.clear();
            }
        }
        m_State->ActiveViewportModePanelId.clear();
        m_State->ViewportModeSuspendedForPlay = false;
    }

    if (!panelId || panelId[0] == '\0') {
        return true;
    }

    const auto nextIt = m_State->EditorPanels.find(panelId);
    if (nextIt == m_State->EditorPanels.end() || !nextIt->second || !nextIt->second->Active) return false;
    auto& nextPanel = *nextIt->second;
    const bool changing = (m_State->ActiveViewportModePanelId != nextPanel.PanelId);
    m_State->ActiveViewportModePanelId = nextPanel.PanelId;
    m_State->ViewportModeSuspendedForPlay = isPlayMode;
    nextPanel.Open = true;
    if (!nextPanel.LinkedViewportToolId.empty()) {
        m_State->ExplicitActiveViewportToolId = nextPanel.LinkedViewportToolId;
    } else {
        m_State->ExplicitActiveViewportToolId.clear();
    }
    if (changing && !isPlayMode && nextPanel.Desc.OnActivated && m_State->Access(nextPanel.Owner)) {
        const auto ctx = BuildEditorPanelContext(*m_State, nextPanel, sceneId, selectedEntityUUID, isPlayMode);
        Checked([&] { nextPanel.Desc.OnActivated(nextPanel.Desc.User, &ctx); return true; });
    }
    return true;
}

bool PluginServiceSession::SetEditorPanelOpen(const char* panelId, bool open) {
    if (!m_State || !m_State->Alive || m_State->Thread != std::this_thread::get_id() ||
        !panelId || panelId[0] == '\0') {
        return false;
    }
    const auto it = m_State->EditorPanels.find(panelId);
    if (it == m_State->EditorPanels.end() || !it->second || !it->second->Active) return false;
    if (it->second->Desc.Kind == SDK::EditorPanelKind::ViewportMode) {
        return open ? SetActiveViewportModePanel(panelId, 0ull, 0ull, false)
                    : (m_State->ActiveViewportModePanelId == panelId
                           ? SetActiveViewportModePanel(nullptr, 0ull, 0ull, false)
                           : true);
    }
    it->second->Open = open;
    return true;
}

bool PluginServiceSession::IsEditorPanelOpen(const char* panelId) const {
    if (!m_State || !m_State->Alive || m_State->Thread != std::this_thread::get_id() ||
        !panelId || panelId[0] == '\0') {
        return false;
    }
    const auto it = m_State->EditorPanels.find(panelId);
    if (it == m_State->EditorPanels.end() || !it->second || !it->second->Active) return false;
    if (it->second->Desc.Kind == SDK::EditorPanelKind::ViewportMode) {
        return m_State->ActiveViewportModePanelId == panelId && it->second->Open;
    }
    return it->second->Open;
}

void PluginServiceSession::SetViewportModeSuspendedForPlay(bool suspended,
                                                           std::uint64_t sceneId,
                                                           std::uint64_t selectedEntityUUID) {
    if (!m_State || !m_State->Alive || m_State->Thread != std::this_thread::get_id() ||
        m_State->ViewportModeSuspendedForPlay == suspended) {
        return;
    }
    m_State->ViewportModeSuspendedForPlay = suspended;
    if (m_State->ActiveViewportModePanelId.empty()) return;
    const auto it = m_State->EditorPanels.find(m_State->ActiveViewportModePanelId);
    if (it == m_State->EditorPanels.end() || !it->second || !it->second->Active ||
        !m_State->Access(it->second->Owner)) {
        return;
    }
    if (suspended) {
        if (it->second->Desc.OnDeactivated) {
            const auto ctx = BuildEditorPanelContext(*m_State, *it->second, sceneId, selectedEntityUUID, true);
            Checked([&] { it->second->Desc.OnDeactivated(it->second->Desc.User, &ctx); return true; });
        }
    } else {
        if (it->second->Desc.OnActivated) {
            const auto ctx = BuildEditorPanelContext(*m_State, *it->second, sceneId, selectedEntityUUID, false);
            Checked([&] { it->second->Desc.OnActivated(it->second->Desc.User, &ctx); return true; });
        }
    }
}

bool PluginServiceSession::IsViewportModeSuspendedForPlay() const {
    return m_State && m_State->ViewportModeSuspendedForPlay;
}

std::uint64_t PluginServiceSession::ResolveActiveModeTargetEntity(std::uint64_t sceneId,
                                                                  std::uint64_t selectedEntityUUID) const {
    if (!m_State || !m_State->Alive || m_State->Thread != std::this_thread::get_id() ||
        m_State->ActiveViewportModePanelId.empty()) {
        return selectedEntityUUID;
    }
    const auto it = m_State->EditorPanels.find(m_State->ActiveViewportModePanelId);
    if (it == m_State->EditorPanels.end() || !it->second || !it->second->Active) {
        return selectedEntityUUID;
    }
    return ResolveEditorPanelTargetEntity(*m_State, *it->second, sceneId, selectedEntityUUID);
}

bool PluginServiceSession::DrawRegisteredEditorPanel(const char* panelId,
                                                     std::uint64_t sceneId,
                                                     std::uint64_t selectedEntityUUID,
                                                     bool isPlayMode) {
    if (!m_State || !m_State->Alive || m_State->Thread != std::this_thread::get_id() ||
        JobSystem::GetActiveTaskDepth() != 0 || !panelId || panelId[0] == '\0') {
        return false;
    }
    const auto it = m_State->EditorPanels.find(panelId);
    if (it == m_State->EditorPanels.end() || !it->second || !it->second->Active ||
        !m_State->Access(it->second->Owner) || !it->second->Desc.Draw) {
        return false;
    }
    auto panel = it->second;
    const auto ctx = BuildEditorPanelContext(*m_State, *panel, sceneId, selectedEntityUUID, isPlayMode);

    const std::uint64_t prevOwner = m_State->ActivePanelDrawingOwner;
    m_State->ActivePanelDrawingOwner = panel->Owner;
    if (m_State->EditorPanelHost.BeginPanelDrawScope) {
        Checked([&] {
            m_State->EditorPanelHost.BeginPanelDrawScope(m_State->EditorPanelHost.User, panel->Owner);
            return true;
        });
    }
    Checked([&] {
        panel->Desc.Draw(panel->Desc.User, &ctx);
        return true;
    });
    if (m_State->EditorPanelHost.EndPanelDrawScope) {
        Checked([&] {
            m_State->EditorPanelHost.EndPanelDrawScope(m_State->EditorPanelHost.User);
            return true;
        });
    }
    m_State->ActivePanelDrawingOwner = prevOwner;
    return true;
}

bool PluginServiceSession::DrawRegisteredEditorPanelBottomBar(const char* panelId,
                                                               std::uint64_t sceneId,
                                                               std::uint64_t selectedEntityUUID,
                                                               bool isPlayMode) {
    if (!m_State || !m_State->Alive || m_State->Thread != std::this_thread::get_id() ||
        JobSystem::GetActiveTaskDepth() != 0 || !panelId || panelId[0] == '\0') {
        return false;
    }
    const auto it = m_State->EditorPanels.find(panelId);
    if (it == m_State->EditorPanels.end() || !it->second || !it->second->Active ||
        !m_State->Access(it->second->Owner) || !it->second->Desc.DrawViewportBottomBar) {
        return false;
    }
    auto panel = it->second;
    const auto ctx = BuildEditorPanelContext(*m_State, *panel, sceneId, selectedEntityUUID, isPlayMode);

    const std::uint64_t prevOwner = m_State->ActivePanelDrawingOwner;
    m_State->ActivePanelDrawingOwner = panel->Owner;
    if (m_State->EditorPanelHost.BeginPanelDrawScope) {
        Checked([&] {
            m_State->EditorPanelHost.BeginPanelDrawScope(m_State->EditorPanelHost.User, panel->Owner);
            return true;
        });
    }
    Checked([&] {
        panel->Desc.DrawViewportBottomBar(panel->Desc.User, &ctx);
        return true;
    });
    if (m_State->EditorPanelHost.EndPanelDrawScope) {
        Checked([&] {
            m_State->EditorPanelHost.EndPanelDrawScope(m_State->EditorPanelHost.User);
            return true;
        });
    }
    m_State->ActivePanelDrawingOwner = prevOwner;
    return true;
}

void PluginServiceSession::GetRegisteredEntityTemplates(std::vector<RegisteredEntityTemplateInfo>& outTemplates) const {
    outTemplates.clear();
    if (!m_State || !m_State->Alive || m_State->Thread != std::this_thread::get_id()) return;
    outTemplates.reserve(m_State->EntityTemplates.size());
    for (const auto& [id, tmpl] : m_State->EntityTemplates) {
        if (!tmpl || !tmpl->Active || !m_State->Access(tmpl->Owner)) continue;
        RegisteredEntityTemplateInfo info{};
        info.TemplateId = id;
        info.DisplayName = tmpl->DisplayName;
        info.Category = tmpl->Category;
        info.IconName = tmpl->IconName;
        info.ComponentTypeId = tmpl->ComponentTypeId;
        info.ActivatePanelId = tmpl->ActivatePanelId;
        info.DefaultPosition = tmpl->DefaultPosition;
        info.SortOrder = tmpl->SortOrder;
        info.Owner = tmpl->Owner;
        outTemplates.push_back(std::move(info));
    }
    std::sort(outTemplates.begin(), outTemplates.end(), [](const RegisteredEntityTemplateInfo& a, const RegisteredEntityTemplateInfo& b) {
        if (a.SortOrder != b.SortOrder) return a.SortOrder < b.SortOrder;
        if (a.DisplayName != b.DisplayName) return a.DisplayName < b.DisplayName;
        return a.TemplateId < b.TemplateId;
    });
}

void PluginServiceSession::GetRegisteredPluginIcons(std::vector<RegisteredPluginIconInfo>& outIcons) const {
    outIcons.clear();
    if (!m_State || !m_State->Alive || m_State->Thread != std::this_thread::get_id()) return;
    outIcons.reserve(m_State->PluginIcons.size());
    for (const auto& [name, icon] : m_State->PluginIcons) {
        if (!icon || !icon->Active || !m_State->Access(icon->Owner)) continue;
        RegisteredPluginIconInfo info{};
        info.IconName = name;
        info.SvgContent = icon->SvgContent;
        info.Owner = icon->Owner;
        outIcons.push_back(std::move(info));
    }
}

bool PluginServiceSession::HasComponentOnEntity(std::uint64_t sceneId,
                                                std::uint64_t entityUUID,
                                                const char* typeId) const {
    if (!m_State || !m_State->Alive || m_State->Thread != std::this_thread::get_id() ||
        sceneId == 0ull || entityUUID == 0ull || !typeId || typeId[0] == '\0') {
        return false;
    }
    PluginScene* scene = FindPluginScene(*m_State, sceneId);
    if (!scene) return false;
    const auto bIt = scene->Buckets.find(typeId);
    if (bIt == scene->Buckets.end() || !bIt->second) return false;
    const Entity ent = scene->Scene.GetEntityByUUID(UUID(entityUUID));
    if (!ent) return false;
    return bIt->second->EntityToSlot.contains(static_cast<entt::entity>(ent));
}

} // namespace Kite
