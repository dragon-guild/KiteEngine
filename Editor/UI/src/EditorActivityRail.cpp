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

#include <Kite/EditorActivityRail.hpp>
#include <Kite/EditorTheme.hpp>
#include <Kite/EditorWidgets.hpp>

#include <algorithm>
#include <cmath>

namespace Kite {

    ActivityRailResult DrawActivityRail(const char* windowId,
                                        const ImVec2& pos,
                                        float height,
                                        const std::vector<ActivityRailItem>& items) {
        ActivityRailResult result{};
        if (items.empty() || height <= 8.0f) {
            return result;
        }

        const float railW = EditorTheme::ActivityRailW;
        result.RailWidth = railW;

        ImGui::SetNextWindowPos(pos);
        ImGui::SetNextWindowSize(ImVec2(railW, height));
        if (const ImGuiViewport* vp = ImGui::GetMainViewport()) {
            ImGui::SetNextWindowViewport(vp->ID);
        }

        constexpr ImGuiWindowFlags kFlags =
            ImGuiWindowFlags_NoDocking |
            ImGuiWindowFlags_NoTitleBar |
            ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, EditorTheme::RoundingNone);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f, 6.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 4.0f));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, EditorTheme::BgVoid);

        if (ImGui::Begin(windowId ? windowId : "##EditorActivityRail", nullptr, kFlags)) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 wMin = ImGui::GetWindowPos();
            const ImVec2 wMax(wMin.x + railW, wMin.y + height);
            dl->AddLine(ImVec2(wMax.x - 1.0f, wMin.y), ImVec2(wMax.x - 1.0f, wMax.y),
                        EditorTheme::ToU32(EditorTheme::BorderSubtle), 1.0f);

            const float btnSize = railW - 8.0f;
            const float iconSize = EditorTheme::IconViewport;

            for (size_t i = 0; i < items.size(); ++i) {
                const auto& item = items[i];
                if (item.SeparatorBefore && i > 0) {
                    const ImVec2 sepPos = ImGui::GetCursorScreenPos();
                    ImGui::Dummy(ImVec2(btnSize, 6.0f));
                    dl->AddLine(ImVec2(sepPos.x + 5.0f, sepPos.y + 3.0f),
                                ImVec2(sepPos.x + btnSize - 5.0f, sepPos.y + 3.0f),
                                EditorTheme::ToU32(EditorTheme::BorderStrong), 1.0f);
                }

                ImGui::PushID(item.Id.c_str());
                if (item.Disabled) ImGui::BeginDisabled(true);

                const ImVec2 mn = ImGui::GetCursorScreenPos();
                const ImVec2 mx(mn.x + btnSize, mn.y + btnSize);
                const bool clicked = ImGui::InvisibleButton("##rail_btn", ImVec2(btnSize, btnSize));
                const bool hovered = ImGui::IsItemHovered();
                const bool held = ImGui::IsItemActive();
                const bool focused = ImGui::IsItemFocused();

                if (item.Active || hovered || held) {
                    const ImVec4 bg = item.Active
                        ? (held ? EditorTheme::WithAlpha(EditorTheme::AccentPrimary, 0.34f)
                                : EditorTheme::AccentPrimarySoft)
                        : (held ? EditorTheme::BgActive : EditorTheme::BgHover);
                    const ImVec4 border = item.Active
                        ? EditorTheme::WithAlpha(EditorTheme::AccentPrimary, 0.55f)
                        : EditorTheme::BorderSubtle;
                    EditorWidgets::DrawElevatedSurface(dl, mn, mx, bg, EditorTheme::RoundingMd, false, true, &border);
                }

                if (item.Active) {
                    dl->AddRectFilled(
                        ImVec2(wMin.x, mn.y + 5.0f),
                        ImVec2(wMin.x + 3.0f, mx.y - 5.0f),
                        EditorTheme::ToU32(EditorTheme::AccentPrimary),
                        EditorTheme::RoundingXs);
                }

                const ImVec2 center((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f);
                const EditorIconState state = item.Disabled
                    ? EditorIconState::Disabled
                    : (item.Active ? EditorIconState::Active
                                   : (hovered ? EditorIconState::Hovered : EditorIconState::Normal));
                const ImVec4 tint = GetEditorIconTint(item.CoreIcon, state);
                const ImU32 tintU32 = EditorTheme::ToU32(tint);

                bool drew = false;
                if (!item.DynamicIconName.empty()) {
                    drew = EditorIconAtlas::Get().DrawCenteredByName(dl, center, iconSize, item.DynamicIconName, tintU32);
                }
                if (!drew) {
                    EditorIconAtlas::Get().DrawCentered(dl, center, iconSize, item.CoreIcon, tintU32);
                }

                if (focused && !item.Disabled) {
                    dl->AddRect(ImVec2(mn.x - 1.0f, mn.y - 1.0f), ImVec2(mx.x + 1.0f, mx.y + 1.0f),
                                EditorTheme::ToU32(EditorTheme::FocusRing), EditorTheme::RoundingMd, 0, 1.5f);
                }

                if (item.Disabled) ImGui::EndDisabled();

                const char* tip = !item.Tooltip.empty() ? item.Tooltip.c_str() : item.Label.c_str();
                EditorWidgets::TooltipIfHovered(tip, item.Shortcut.empty() ? nullptr : item.Shortcut.c_str(), true);

                if (!item.Disabled && clicked && result.ClickedId.empty()) {
                    result.ClickedId = item.Id;
                }
                ImGui::PopID();
            }
        }
        ImGui::End();

        ImGui::PopStyleColor();
        ImGui::PopStyleVar(4);
        return result;
    }

} // namespace Kite
