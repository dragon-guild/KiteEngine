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

#include "Kite/EditorWidgets.hpp"
#include "Kite/EditorIcons.hpp"
#include "Kite/EditorTheme.hpp"
#include "Kite/ImGuiLayer.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Kite::EditorWidgets {

    namespace {
        struct SeverityColors {
            ImVec4 Accent;
            ImVec4 Fill;
            EditorIconId Icon;
        };

        SeverityColors GetSeverityColors(ValidationSeverity severity) {
            switch (severity) {
                case ValidationSeverity::Warning:
                    return { EditorTheme::WarningAmber, EditorTheme::WarningAmberSoft, EditorIconId::Warning };
                case ValidationSeverity::Error:
                    return { EditorTheme::ErrorRed, EditorTheme::ErrorRedSoft, EditorIconId::Error };
                case ValidationSeverity::Success:
                    return { EditorTheme::PlayGreen, EditorTheme::PlayGreenSoft, EditorIconId::Info };
                case ValidationSeverity::Info:
                default:
                    return { EditorTheme::InfoBlue, EditorTheme::InfoBlueSoft, EditorIconId::Info };
            }
        }
    } // namespace

    void TooltipIfHovered(const char* text, const char* shortcut, bool allowWhenDisabled) {
        if ((!text || !*text) && (!shortcut || !*shortcut)) return;
        ImGuiHoveredFlags flags = ImGuiHoveredFlags_DelayShort;
        if (allowWhenDisabled) {
            flags |= ImGuiHoveredFlags_AllowWhenDisabled;
        }
        if (!ImGui::IsItemHovered(flags)) return;

        ImGui::BeginTooltip();
        if (text && *text) {
            ImGui::TextUnformatted(text);
        }
        if (shortcut && *shortcut) {
            if (text && *text) {
                ImGui::SameLine();
            }
            ImGui::TextColored(EditorTheme::TextMuted, "(%s)", shortcut);
        }
        ImGui::EndTooltip();
    }

    bool BeginWorkspaceBar(const char* id, float height) {
        const float barH = (height > 0.0f) ? height : EditorTheme::WorkspaceBarH;
        const float padY = std::max(2.0f, (barH - ImGui::GetFrameHeight()) * 0.5f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(EditorTheme::SpaceLg, padY));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(EditorTheme::SpaceMd, EditorTheme::SpaceSm));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, EditorTheme::RoundingNone);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorTheme::BgVoid);

        const bool open = ImGui::BeginChild(id ? id : "##WorkspaceBar",
                                            ImVec2(0.0f, barH),
                                            ImGuiChildFlags_None,
                                            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        if (open) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 winMin = ImGui::GetWindowPos();
            const ImVec2 winSize = ImGui::GetWindowSize();
            const ImVec2 winMax(winMin.x + winSize.x, winMin.y + winSize.y);
            dl->AddRectFilledMultiColor(
                winMin, winMax,
                EditorTheme::ToU32(EditorTheme::BgToolbarTop),
                EditorTheme::ToU32(EditorTheme::BgToolbarTop),
                EditorTheme::ToU32(EditorTheme::BgToolbarBottom),
                EditorTheme::ToU32(EditorTheme::BgToolbarBottom));
            dl->AddLine(
                ImVec2(winMin.x, winMax.y - 1.0f),
                ImVec2(winMax.x, winMax.y - 1.0f),
                EditorTheme::ToU32(EditorTheme::BorderSubtle), 1.0f);
        }
        return open;
    }

    void EndWorkspaceBar() {
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(4);
    }

    bool IconButton(const char* id, EditorIconId iconId, const IconButtonOptions& options) {
        ImGui::PushID(id ? id : "##IconBtn");
        const float logicalIcon = (options.IconSize > 0.0f)
            ? options.IconSize
            : std::max(12.0f, std::floor(std::min(options.Size.x, options.Size.y) * 0.65f));

        if (options.Disabled) {
            ImGui::BeginDisabled(true);
        }

        const auto& meta = GetEditorIconMetadata(iconId);
        const char* effectiveLabel = (options.AccessibleLabel && *options.AccessibleLabel)
            ? options.AccessibleLabel
            : meta.DisplayLabel;
        const char* effectiveTooltip = (options.Tooltip && *options.Tooltip)
            ? options.Tooltip
            : ((options.AccessibleLabel && *options.AccessibleLabel) ? options.AccessibleLabel : meta.DefaultTooltip);

        std::string hiddenLabel = std::string("##") + (effectiveLabel ? effectiveLabel : "");
        const bool clicked = ImGui::InvisibleButton(hiddenLabel.c_str(), options.Size);
        const bool hovered = !options.Disabled && ImGui::IsItemHovered();
        const bool held = !options.Disabled && ImGui::IsItemActive();
        const bool focused = ImGui::IsItemFocused();

        const ImVec2 mn = ImGui::GetItemRectMin();
        const ImVec2 mx = ImGui::GetItemRectMax();
        const ImVec2 center((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f);
        ImDrawList* dl = ImGui::GetWindowDrawList();

        ImVec4 bg = EditorTheme::BgElevated;
        ImVec4 border = EditorTheme::BorderSubtle;
        if (options.Disabled) {
            bg = EditorTheme::BgDisabled;
            border = EditorTheme::BorderSubtle;
        } else if (options.Active) {
            bg = held ? EditorTheme::WithAlpha(EditorTheme::AccentPrimary, 0.34f)
                      : (hovered ? EditorTheme::WithAlpha(EditorTheme::AccentPrimary, 0.28f)
                                 : EditorTheme::WithAlpha(EditorTheme::AccentPrimary, 0.22f));
            border = EditorTheme::WithAlpha(EditorTheme::AccentPrimary, 0.72f);
        } else if (held) {
            bg = EditorTheme::BgActive;
            border = EditorTheme::BorderStrong;
        } else if (hovered) {
            bg = EditorTheme::BgHover;
            border = EditorTheme::BorderStrong;
        }
        DrawElevatedSurface(dl, mn, mx, bg, EditorTheme::RoundingMd, false, options.Active || hovered, &border);

        EditorIconState iconState = EditorIconState::Normal;
        if (options.Disabled) {
            iconState = EditorIconState::Disabled;
        } else if (options.Active) {
            iconState = EditorIconState::Active;
        } else if (hovered) {
            iconState = EditorIconState::Hovered;
        }
        const ImVec4 iconTint = (options.CustomTint && !options.Disabled)
            ? *options.CustomTint
            : GetEditorIconTint(iconId, iconState);
        EditorIconAtlas::Get().DrawCentered(dl, center, logicalIcon, iconId, EditorTheme::ToU32(iconTint));

        if (focused && !options.Disabled) {
            dl->AddRect(
                ImVec2(mn.x - 1.0f, mn.y - 1.0f),
                ImVec2(mx.x + 1.0f, mx.y + 1.0f),
                EditorTheme::ToU32(EditorTheme::FocusRing),
                EditorTheme::RoundingMd + 1.0f, 0, 1.5f);
        }

        if (options.Disabled) {
            ImGui::EndDisabled();
        }

        TooltipIfHovered(effectiveTooltip, options.Shortcut, true);
        ImGui::PopID();
        return !options.Disabled && clicked;
    }

    bool SectionHeader(const char* id,
                       const char* title,
                       bool defaultOpen,
                       EditorIconId iconId,
                       const char* badgeText) {
        ImGuiWindow* win = ImGui::GetCurrentWindow();
        if (!win || win->SkipItems) return false;

        ImGui::PushID(id ? id : (title ? title : "##Section"));
        const ImGuiID openId = win->GetID("##sec_open");
        ImGuiStorage* storage = ImGui::GetStateStorage();
        bool isOpen = storage->GetBool(openId, defaultOpen);

        const float availW = std::max(60.0f, ImGui::GetContentRegionAvail().x);
        const float headerH = 24.0f;
        const ImVec2 mn = ImGui::GetCursorScreenPos();
        const ImVec2 mx(mn.x + availW, mn.y + headerH);

        const bool clicked = ImGui::InvisibleButton("##sec_btn", ImVec2(availW, headerH));
        const bool hovered = ImGui::IsItemHovered();
        const bool held = ImGui::IsItemActive();
        const bool focused = ImGui::IsItemFocused();
        if (clicked) {
            isOpen = !isOpen;
            storage->SetBool(openId, isOpen);
        }

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec4 bg = held ? EditorTheme::BgActive : (hovered ? EditorTheme::BgHover : EditorTheme::BgHeader);
        DrawElevatedSurface(dl, mn, mx, bg, EditorTheme::RoundingSm, false, true,
                            focused ? &EditorTheme::FocusRing : nullptr);

        float curX = mn.x + EditorTheme::SpaceLg;
        const float midY = mn.y + headerH * 0.5f;
        ImFont* regular = ImGuiLayer::GetRegularFont() ? ImGuiLayer::GetRegularFont() : ImGui::GetFont();
        const char* chev = isOpen ? KITE_ICON_CHEVRON_DOWN : KITE_ICON_CHEVRON_RIGHT;
        const ImVec2 chevSize = ImGui::CalcTextSize(chev);
        dl->AddText(regular, ImGui::GetFontSize(), ImVec2(curX, midY - chevSize.y * 0.5f),
                    EditorTheme::ToU32(isOpen ? EditorTheme::TextSecondary : EditorTheme::TextMuted), chev);
        curX += std::max(14.0f, chevSize.x) + EditorTheme::SpaceSm;

        if (iconId != EditorIconId::Count) {
            const float iconSize = EditorTheme::IconInline;
            if (EditorIconAtlas::Get().Draw(dl, ImVec2(curX, midY - iconSize * 0.5f), iconSize, iconId,
                                            EditorTheme::ToU32(GetEditorIconSemanticColor(iconId)))) {
                curX += iconSize + EditorTheme::SpaceMd;
            }
        }

        ImFont* bold = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();
        const ImVec2 titleSize = bold->CalcTextSizeA(fontSize, FLT_MAX, -1.0f, title ? title : "");
        dl->AddText(bold, fontSize, ImVec2(curX, midY - titleSize.y * 0.5f),
                    EditorTheme::ToU32(EditorTheme::TextPrimary), title ? title : "");

        if (badgeText && *badgeText) {
            ImFont* small = ImGuiLayer::GetSmallFont() ? ImGuiLayer::GetSmallFont() : ImGui::GetFont();
            const float smallSize = fontSize * EditorTheme::FontScaleSmall;
            const ImVec2 bSize = small->CalcTextSizeA(smallSize, FLT_MAX, -1.0f, badgeText);
            const ImVec2 bMax(mx.x - EditorTheme::SpaceMd, midY + bSize.y * 0.5f + 2.0f);
            const ImVec2 bMin(bMax.x - bSize.x - 10.0f, midY - bSize.y * 0.5f - 2.0f);
            dl->AddRectFilled(bMin, bMax, EditorTheme::ToU32(EditorTheme::BgElevated), EditorTheme::RoundingXs);
            dl->AddRect(bMin, bMax, EditorTheme::ToU32(EditorTheme::BorderSubtle), EditorTheme::RoundingXs, 0, 1.0f);
            dl->AddText(small, smallSize, ImVec2(bMin.x + 5.0f, bMin.y + 2.0f),
                        EditorTheme::ToU32(EditorTheme::TextSecondary), badgeText);
        }

        ImGui::SetCursorScreenPos(ImVec2(mn.x, mx.y));
        ImGui::Dummy(ImVec2(availW, isOpen ? EditorTheme::SpaceXs : 1.0f));
        ImGui::PopID();
        return isOpen;
    }

    bool DrawValidationBadge(const char* id,
                             ValidationSeverity severity,
                             const char* message,
                             const char* actionLabel) {
        if (!message || !*message) return false;
        const SeverityColors sev = GetSeverityColors(severity);
        bool actionClicked = false;

        ImGui::PushID(id ? id : "##ValBadge");
        ImGui::PushStyleColor(ImGuiCol_ChildBg, sev.Fill);
        ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::WithAlpha(sev.Accent, 0.55f));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, EditorTheme::RoundingMd);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(EditorTheme::SpaceLg, EditorTheme::SpaceSm));

        const float actionReserve = (actionLabel && *actionLabel) ? 92.0f : 0.0f;
        const float wrapW = std::max(80.0f, ImGui::GetContentRegionAvail().x - 36.0f - actionReserve);
        const ImVec2 msgSize = ImGui::CalcTextSize(message, nullptr, false, wrapW);
        const float badgeH = std::max(28.0f, msgSize.y + EditorTheme::SpaceSm * 2.0f + 4.0f);

        if (ImGui::BeginChild("##val_box", ImVec2(0.0f, badgeH), ImGuiChildFlags_Borders,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 cur = ImGui::GetCursorScreenPos();
            const float iconSize = EditorTheme::IconInline;
            EditorIconAtlas::Get().Draw(dl,
                                        ImVec2(cur.x, cur.y + (badgeH - EditorTheme::SpaceSm * 2.0f - iconSize) * 0.5f),
                                        iconSize, sev.Icon, EditorTheme::ToU32(sev.Accent));
            ImGui::SetCursorScreenPos(ImVec2(cur.x + iconSize + EditorTheme::SpaceMd, cur.y + 1.0f));
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapW);
            ImGui::TextColored(EditorTheme::TextPrimary, "%s", message);
            ImGui::PopTextWrapPos();

            if (actionLabel && *actionLabel) {
                const float btnW = ImGui::CalcTextSize(actionLabel).x + 14.0f;
                ImGui::SameLine(std::max(0.0f, ImGui::GetWindowContentRegionMax().x - btnW));
                actionClicked = AccentButton(actionLabel, sev.Accent, ImVec2(btnW, 0.0f));
            }
        }
        ImGui::EndChild();

        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(2);
        ImGui::PopID();
        return actionClicked;
    }

    bool DrawEmptyStateWithAction(EditorIconId iconId,
                                  const char* title,
                                  const char* subtitle,
                                  const char* actionLabel) {
        DrawEmptyState(iconId, title, subtitle);
        if (!actionLabel || !*actionLabel) return false;

        const float btnW = std::max(100.0f, ImGui::CalcTextSize(actionLabel).x + 24.0f);
        const float availW = ImGui::GetContentRegionAvail().x;
        const float offsetX = std::max(0.0f, (availW - btnW) * 0.5f);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + offsetX);
        ImGui::Dummy(ImVec2(0.0f, EditorTheme::SpaceSm));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + offsetX);
        return AccentButton(actionLabel, EditorTheme::AccentPrimary, ImVec2(btnW, 0.0f));
    }

    bool SegmentedTextButton(const char* id,
                             const EditorIconId* optIcon,
                             const char* label,
                             bool active,
                             const char* tooltip,
                             float width,
                             bool hasChevron,
                             bool disabled,
                             const ImVec4* customActiveFill) {
        const float btnH = EditorTheme::ViewportButtonH;
        const ImVec2 rawMin = ImGui::GetCursorScreenPos();
        const ImVec2 pMin(std::floor(rawMin.x), std::floor(rawMin.y));
        const ImVec2 pMax(pMin.x + std::floor(width), pMin.y + btnH);

        if (disabled) ImGui::BeginDisabled(true);
        const bool clicked = ImGui::InvisibleButton(id ? id : "##SegTextBtn", ImVec2(width, btnH));
        const bool hovered = ImGui::IsItemHovered();
        const bool held = ImGui::IsItemActive();
        const bool focused = ImGui::IsItemFocused();

        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (!disabled && active) {
            const ImVec4 baseFill = customActiveFill ? *customActiveFill : EditorTheme::AccentPrimary;
            const ImVec4 bg = held ? EditorTheme::WithAlpha(baseFill, 0.34f)
                                   : (hovered ? EditorTheme::WithAlpha(baseFill, 0.28f)
                                              : EditorTheme::WithAlpha(baseFill, 0.22f));
            const ImVec4 border = EditorTheme::WithAlpha(baseFill, 0.72f);
            DrawElevatedSurface(dl, pMin, pMax, bg, 3.5f, false, true, &border);
        } else if (!disabled && held) {
            dl->AddRectFilled(pMin, pMax, EditorTheme::ToU32(EditorTheme::BgActive), 3.5f);
        } else if (!disabled && hovered) {
            dl->AddRectFilled(pMin, pMax, EditorTheme::ToU32(EditorTheme::BgHover), 3.5f);
            if ((pMax.x - pMin.x) > 8.0f) {
                dl->AddLine(ImVec2(pMin.x + 3.0f, pMin.y + 1.0f), ImVec2(pMax.x - 3.0f, pMin.y + 1.0f),
                            EditorTheme::ToU32(EditorTheme::HighlightTop), 1.0f);
            }
        }

        const float midY = (pMin.y + pMax.y) * 0.5f;
        const float iconSize = EditorTheme::IconViewport;
        const ImVec2 textSz = (label && *label) ? ImGui::CalcTextSize(label) : ImVec2(0.0f, 0.0f);
        const float chevW = hasChevron ? (ImGui::CalcTextSize(KITE_ICON_CHEVRON_DOWN).x + 4.0f) : 0.0f;
        const float iconSlot = optIcon ? EditorTheme::IconSlot : 0.0f;
        const float contentW = iconSlot + (optIcon && label && *label ? 4.0f : 0.0f) + textSz.x + chevW;
        float curX = pMin.x + std::max(5.0f, (width - contentW) * 0.5f);

        const ImVec4 fgCol = disabled
            ? EditorTheme::TextDisabled
            : (active ? (customActiveFill ? EditorTheme::TextPrimary : EditorTheme::AccentPrimaryHover)
                      : (hovered ? EditorTheme::TextPrimary : EditorTheme::IconNeutral));
        if (optIcon) {
            EditorIconState iconState = disabled ? EditorIconState::Disabled
                : (active ? EditorIconState::Active : (hovered ? EditorIconState::Hovered : EditorIconState::Normal));
            const ImVec4 iconTint = (active && customActiveFill) ? EditorTheme::TextPrimary
                : GetEditorIconTint(*optIcon, iconState);
            const float iconX = std::floor(curX + (iconSlot - iconSize) * 0.5f);
            const float iconY = std::floor(midY - iconSize * 0.5f);
            EditorIconAtlas::Get().Draw(dl, ImVec2(iconX, iconY), iconSize,
                                        *optIcon, EditorTheme::ToU32(iconTint));
            curX += iconSlot + (label && *label ? 4.0f : 0.0f);
        }
        if (label && *label) {
            const float textY = std::floor(midY - textSz.y * 0.5f);
            dl->AddText(ImVec2(curX, textY), EditorTheme::ToU32(fgCol), label);
        }
        if (hasChevron) {
            const ImVec2 chevSz = ImGui::CalcTextSize(KITE_ICON_CHEVRON_DOWN);
            const float chevY = std::floor(midY - chevSz.y * 0.5f);
            dl->AddText(ImVec2(pMax.x - chevSz.x - 5.0f, chevY),
                        EditorTheme::ToU32(disabled ? EditorTheme::TextDisabled : EditorTheme::TextMuted),
                        KITE_ICON_CHEVRON_DOWN);
        }
        if (focused && !disabled) {
            dl->AddRect(ImVec2(pMin.x - 1.0f, pMin.y - 1.0f), ImVec2(pMax.x + 1.0f, pMax.y + 1.0f),
                        EditorTheme::ToU32(EditorTheme::FocusRing), EditorTheme::RoundingMd, 0, 1.5f);
        }

        if (disabled) ImGui::EndDisabled();
        TooltipIfHovered(tooltip, nullptr, true);
        return !disabled && clicked;
    }

    bool CommandSearchTrigger(const char* id,
                              const char* placeholder,
                              const char* shortcut,
                              float width,
                              float height) {
        const float h = (height > 0.0f) ? height : EditorTheme::ViewportButtonH;
        const ImVec2 rawMin = ImGui::GetCursorScreenPos();
        const ImVec2 pMin(std::floor(rawMin.x), std::floor(rawMin.y));
        const ImVec2 pMax(pMin.x + std::floor(width), pMin.y + std::floor(h));
        const bool clicked = ImGui::InvisibleButton(id ? id : "##CmdSearchTrigger", ImVec2(width, h));
        const bool hovered = ImGui::IsItemHovered();
        const bool focused = ImGui::IsItemFocused();

        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawRecessedWell(dl, pMin, pMax, EditorTheme::RoundingMd + 1.0f, focused, hovered);

        const float midY = (pMin.y + pMax.y) * 0.5f;
        const float iconSz = EditorTheme::IconInline;
        EditorIconAtlas::Get().Draw(dl, ImVec2(std::floor(pMin.x + 8.0f), std::floor(midY - iconSz * 0.5f)),
                                    iconSz, EditorIconId::Search,
                                    EditorTheme::ToU32(hovered ? EditorTheme::TextSecondary : EditorTheme::IconMuted));

        const char* hintText = (placeholder && *placeholder) ? placeholder : "Search commands...";
        const ImVec2 hintSz = ImGui::CalcTextSize(hintText);
        dl->AddText(ImVec2(std::floor(pMin.x + 8.0f + iconSz + 6.0f), std::floor(midY - hintSz.y * 0.5f)),
                    EditorTheme::ToU32(hovered ? EditorTheme::TextSecondary : EditorTheme::TextMuted), hintText);

        if (shortcut && *shortcut) {
            ImFont* small = ImGuiLayer::GetSmallFont() ? ImGuiLayer::GetSmallFont() : ImGui::GetFont();
            const float smallSz = ImGui::GetFontSize() * EditorTheme::FontScaleSmall;
            const ImVec2 sSz = small->CalcTextSizeA(smallSz, FLT_MAX, -1.0f, shortcut);
            const ImVec2 bMax(pMax.x - 5.0f, midY + sSz.y * 0.5f + 2.0f);
            const ImVec2 bMin(bMax.x - sSz.x - 8.0f, midY - sSz.y * 0.5f - 2.0f);
            dl->AddRectFilled(bMin, bMax, EditorTheme::ToU32(EditorTheme::BgElevated), EditorTheme::RoundingXs);
            dl->AddRect(bMin, bMax, EditorTheme::ToU32(EditorTheme::BorderSubtle), EditorTheme::RoundingXs, 0, 1.0f);
            dl->AddText(small, smallSz, ImVec2(bMin.x + 4.0f, bMin.y + 2.0f),
                        EditorTheme::ToU32(EditorTheme::TextSecondary), shortcut);
        }

        TooltipIfHovered("Open Command Palette", shortcut, true);
        return clicked;
    }

} // namespace Kite::EditorWidgets
