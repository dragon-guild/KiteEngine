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

#pragma once

#include <Kite/EditorIconAtlas.hpp>
#include <imgui.h>
#include <cstddef>
#include <functional>
#include <string>

namespace Kite::EditorWidgets {

    using VectorIconFn = std::function<void(ImDrawList*, ImVec2, float)>;
    using ColoredVectorIconFn = std::function<void(ImDrawList*, ImVec2, float, ImU32)>;

    /**
     * @brief Draws a matte elevated surface with optional soft drop shadow, subtle top-edge
     *        highlight bevel, and clean hairline border.
     */
    void DrawElevatedSurface(ImDrawList* dl,
                             ImVec2 min,
                             ImVec2 max,
                             const ImVec4& bg,
                             float rounding = 4.0f,
                             bool drawShadow = true,
                             bool drawTopHighlight = true,
                             const ImVec4* borderOverride = nullptr);

    /**
     * @brief Draws a recessed input/search well with subtle inner top shadow and state-aware rim.
     */
    void DrawRecessedWell(ImDrawList* dl,
                          ImVec2 min,
                          ImVec2 max,
                          float rounding = 4.0f,
                          bool active = false,
                          bool hovered = false);

    /**
     * @brief Cohesive segmented pill container (replaces scattered standalone toolbar buttons).
     */
    void BeginSegmentedGroup(ImDrawListSplitter& splitter, ImVec2 padding = ImVec2(2.0f, 2.0f));
    void EndSegmentedGroup(ImDrawListSplitter& splitter,
                           ImVec2 padding = ImVec2(2.0f, 2.0f),
                           float rounding = 5.0f);

    /**
     * @brief Compact segmented icon button rendered from EditorIconAtlas with Warm Amber active highlight.
     */
    bool SegmentedIconButton(const char* id,
                             EditorIconId iconId,
                             bool active,
                             const char* tooltip = nullptr,
                             ImVec2 size = ImVec2(26.0f, 22.0f),
                             const ImVec4* customIconTint = nullptr);

    /**
     * @brief Minimal centered empty-state placeholder (muted SVG icon + title + optional subtitle).
     */
    void DrawEmptyState(EditorIconId iconId,
                        const char* title,
                        const char* subtitle = nullptr);

    /**
     * @brief Renders a recessed search input pill with embedded SVG search icon, non-overlapping hint,
     *        and a right-side clear ('X') button when non-empty.
     */
    bool SearchInput(const char* id, char* buf, size_t bufSize, const char* hint = "Search...", float width = -1.0f);
    bool SearchInput(const char* id, std::string& text, const char* hint = "Search...", float width = -1.0f);
    bool SearchFilterInput(const char* id, ImGuiTextFilter& filter, const char* hint = "Search...", float width = -1.0f);

    /**
     * @brief Renders a collapsible component card header with chevron, optional crisp vector icon,
     *        bold title, optional right-aligned context ('...') button, and optional active toggle checkbox.
     *        Always pair a true return value with EndComponentCard().
     */
    bool BeginComponentCard(const char* id,
                            const std::string& title,
                            bool defaultOpen = true,
                            const VectorIconFn& iconDrawer = {},
                            bool* outContextMenuClicked = nullptr,
                            bool* inOutEnabledToggle = nullptr);
    bool BeginComponentCardSvg(const char* id,
                               const std::string& title,
                               EditorIconId iconId,
                               bool defaultOpen = true,
                               bool* outContextMenuClicked = nullptr,
                               bool* inOutEnabledToggle = nullptr);
    void EndComponentCard();

    /**
     * @brief 2-column Details property grid (left label, right control + optional reset arrow).
     */
    bool BeginPropertyGrid(const char* id, float labelRatio = 0.38f);
    void PropertyRow(const char* label,
                     const char* tooltip = nullptr,
                     bool isModified = false,
                     bool* outResetClicked = nullptr);
    void EndPropertyGrid();

    /**
     * @brief Draws an RGB color-coded Vec3 editor (X red pill, Y green pill, Z blue pill)
     *        with optional uniform scale lock and Reset-to-Default arrow.
     */
    bool DrawVec3Control(const char* id,
                         float values[3],
                         float resetValue = 0.0f,
                         float speed = 0.05f,
                         bool allowScaleLock = false,
                         bool* inOutScaleLocked = nullptr,
                         bool* outResetClicked = nullptr);

    bool DrawVec2Control(const char* id,
                         float values[2],
                         float resetValue = 0.0f,
                         float speed = 0.05f,
                         bool* outResetClicked = nullptr);

    /**
     * @brief Minimal track slider with numeric readout pill beside the track so the thumb
     *        never covers digits.
     */
    bool CleanSliderFloat(const char* id,
                          float* value,
                          float minVal,
                          float maxVal,
                          const char* format = "%.2f",
                          float width = -1.0f);

    /**
     * @brief Floating translucent pill container for Viewport HUD clusters using ImDrawListSplitter.
     */
    void BeginFloatingHudPill(ImDrawListSplitter& splitter, ImVec2 padding = ImVec2(6.0f, 4.0f));
    void EndFloatingHudPill(ImDrawListSplitter& splitter,
                            ImVec2 padding = ImVec2(6.0f, 4.0f),
                            float rounding = 6.0f);

    /**
     * @brief Compact square/pill button with centered icon font glyph, vector drawer, or SVG icon
     *        and Warm Amber active state.
     */
    bool HudIconButton(const char* id,
                       const char* iconGlyphOrLabel,
                       bool active,
                       const char* tooltip = nullptr,
                       const ColoredVectorIconFn& vectorIcon = {},
                       ImVec2 size = ImVec2(26.0f, 24.0f));
    bool HudSvgButton(const char* id,
                      EditorIconId iconId,
                      bool active,
                      const char* tooltip = nullptr,
                      ImVec2 size = ImVec2(26.0f, 24.0f),
                      const ImVec4* customIconTint = nullptr);

    /**
     * @brief Crisp small colored category/status badge pill.
     */
    void CategoryBadge(const char* label, const ImVec4& accentColor, bool filled = false);

    /**
     * @brief Crisp vertical hairline toolbar divider respecting ItemSpacing.
     */
    void ToolbarSeparator(float height = 18.0f);

    /**
     * @brief Subtle 1px hairline vertical divider centered inside a segmented capsule.
     */
    void SegmentedDivider(float height = 14.0f);

    /**
     * @brief Helper to render a subdued tinted accent button cleanly.
     */
    bool AccentButton(const char* label, const ImVec4& accentColor, ImVec2 size = ImVec2(0.0f, 0.0f));

    /**
     * @brief Semantic diagnostic severity for inline validation badges.
     */
    enum class ValidationSeverity : uint8_t {
        Info = 0,
        Warning = 1,
        Error = 2,
        Success = 3
    };

    /**
     * @brief Unified options for focusable, disabled-aware icon buttons.
     */
    struct IconButtonOptions {
        bool Active = false;
        bool Disabled = false;
        const char* Tooltip = nullptr;
        const char* Shortcut = nullptr;
        const char* AccessibleLabel = nullptr;
        ImVec2 Size = ImVec2(26.0f, 24.0f);
        float IconSize = 0.0f;
        const ImVec4* CustomTint = nullptr;
    };

    /**
     * @brief Calm horizontal workspace bar container (top app bar, studio toolbar, viewport header).
     *        Always pair with EndWorkspaceBar().
     */
    bool BeginWorkspaceBar(const char* id, float height = 0.0f);
    void EndWorkspaceBar();

    /**
     * @brief Standardized icon button with hover/active/disabled states, keyboard focus ring,
     *        and accessible tooltip/shortcut hint.
     */
    bool IconButton(const char* id, EditorIconId iconId, const IconButtonOptions& options = {});

    /**
     * @brief Collapsible section header using EditorTheme tokens with optional SVG icon and right badge.
     */
    bool SectionHeader(const char* id,
                       const char* title,
                       bool defaultOpen = true,
                       EditorIconId iconId = EditorIconId::Count,
                       const char* badgeText = nullptr);

    /**
     * @brief Inline semantic validation pill with optional clickable recovery action link.
     *        Returns true when the action button is clicked.
     */
    bool DrawValidationBadge(const char* id,
                             ValidationSeverity severity,
                             const char* message,
                             const char* actionLabel = nullptr);

    /**
     * @brief Standardized tooltip helper with delay, optional shortcut hint, and disabled-item support.
     */
    void TooltipIfHovered(const char* text, const char* shortcut = nullptr, bool allowWhenDisabled = true);

    /**
     * @brief Centered empty state with optional primary recovery/create action button.
     *        Returns true when the action button is clicked.
     */
    bool DrawEmptyStateWithAction(EditorIconId iconId,
                                  const char* title,
                                  const char* subtitle,
                                  const char* actionLabel);

    /**
     * @brief Shared segmented pill button with optional SVG icon, text label, chevron,
     *        disabled state, focus ring, and standardized tooltip.
     */
    bool SegmentedTextButton(const char* id,
                             const EditorIconId* optIcon,
                             const char* label,
                             bool active,
                             const char* tooltip,
                             float width,
                             bool hasChevron = false,
                             bool disabled = false,
                             const ImVec4* customActiveFill = nullptr);

    /**
     * @brief Recessed command-search trigger pill ("Search commands..." + shortcut badge).
     */
    bool CommandSearchTrigger(const char* id,
                              const char* placeholder = "Search commands...",
                              const char* shortcut = "Ctrl+K",
                              float width = 210.0f,
                              float height = 0.0f);

    /**
     * @brief Draws the official 4-quadrant concave KiteEngine brand mark (normalized from 256x256 SVG).
     */
    void DrawKiteLogo(ImDrawList* dl,
                      ImVec2 pos,
                      float size,
                      bool monochrome = false,
                      float alpha = 1.0f);

} // namespace Kite::EditorWidgets
