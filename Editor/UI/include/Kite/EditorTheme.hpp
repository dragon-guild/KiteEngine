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

#include <imgui.h>
#include <cstdint>
#include <string>
#include <vector>

namespace Kite {

    /**
     * @brief Matte Graphite & Warm Amber design palette, typography metrics, and semantic accent system.
     *        Centralizes achromatic surface hierarchy (Void -> Recessed -> Panel -> Elevated -> Header),
     *        top-edge bevel highlights, warm amber active accents, and asset category colors across KiteEditor.
     */
    namespace EditorTheme {

        enum class EditorDensity : uint8_t {
            Compact = 0,
            Comfortable = 1
        };

        struct ThemeValidationIssue {
            std::string TokenName;
            std::string Reason;
        };

        // 5-tier Neutral Matte Graphite surfaces (achromatic R == G == B, zero purple/indigo cast)
        inline constexpr ImVec4 BgVoid          = ImVec4(0.047f, 0.047f, 0.047f, 1.00f); // #0C0C0C Dockspace / outer frame
        inline constexpr ImVec4 BgInput         = ImVec4(0.067f, 0.067f, 0.067f, 1.00f); // #111111 Recessed input & search wells
        inline constexpr ImVec4 BgRecessed      = BgInput;
        inline constexpr ImVec4 BgPanel         = ImVec4(0.094f, 0.094f, 0.094f, 1.00f); // #181818 Docked panel bodies
        inline constexpr ImVec4 BgElevated      = ImVec4(0.125f, 0.125f, 0.125f, 1.00f); // #202020 Toolbars, pills, cards, menus
        inline constexpr ImVec4 BgHeader        = ImVec4(0.149f, 0.149f, 0.149f, 1.00f); // #262626 Section / table headers
        inline constexpr ImVec4 BgHover         = ImVec4(0.180f, 0.180f, 0.180f, 1.00f); // #2E2E2E Hovered interactive control
        inline constexpr ImVec4 BgActive        = ImVec4(0.212f, 0.212f, 0.212f, 1.00f); // #363636 Pressed / active neutral control
        inline constexpr ImVec4 BgFloatingHud   = ImVec4(0.105f, 0.105f, 0.105f, 0.96f); // Raised viewport and transport pills
        inline constexpr ImVec4 BgCardThumb     = ImVec4(0.082f, 0.082f, 0.082f, 1.00f); // #151515 Asset card preview well
        inline constexpr ImVec4 BgToolbarTop    = ImVec4(0.165f, 0.165f, 0.165f, 1.00f); // Raised chrome top edge
        inline constexpr ImVec4 BgToolbarBottom = ImVec4(0.115f, 0.115f, 0.115f, 1.00f); // Receding chrome lower edge
        inline constexpr ImVec4 BgViewportHud   = ImVec4(0.105f, 0.105f, 0.105f, 0.96f); // Floating viewport header
        inline constexpr ImVec4 BgDisabled      = ImVec4(0.082f, 0.082f, 0.082f, 0.65f); // Disabled interactive surface

        // Chrome, scrollbar, table & modal detail tokens
        inline constexpr ImVec4 ScrollbarGrab       = ImVec4(0.220f, 0.220f, 0.220f, 1.00f);
        inline constexpr ImVec4 ScrollbarGrabHover  = ImVec4(0.300f, 0.300f, 0.300f, 1.00f);
        inline constexpr ImVec4 ScrollbarGrabActive = ImVec4(0.400f, 0.400f, 0.400f, 1.00f);
        inline constexpr ImVec4 ResizeGrip          = ImVec4(0.260f, 0.260f, 0.260f, 0.35f);
        inline constexpr ImVec4 TabDimmedSelected   = ImVec4(0.115f, 0.115f, 0.115f, 1.00f);
        inline constexpr ImVec4 TableRowAlt         = ImVec4(1.000f, 1.000f, 1.000f, 0.015f);
        inline constexpr ImVec4 NavWindowDim        = ImVec4(0.020f, 0.020f, 0.020f, 0.55f);
        inline constexpr ImVec4 ModalDim            = ImVec4(0.020f, 0.020f, 0.020f, 0.65f);
        inline constexpr ImVec4 InnerShadowTop      = ImVec4(0.000f, 0.000f, 0.000f, 0.275f);
        inline constexpr ImVec4 TextOnAccent        = ImVec4(0.960f, 0.960f, 0.960f, 1.00f);

        // Hairline borders, bevel highlights & drop shadows
        inline constexpr ImVec4 BorderSubtle    = ImVec4(0.168f, 0.168f, 0.168f, 1.00f); // #2B2B2B
        inline constexpr ImVec4 BorderStrong    = ImVec4(0.231f, 0.231f, 0.231f, 1.00f); // #3B3B3B
        inline constexpr ImVec4 BorderHud       = ImVec4(1.000f, 1.000f, 1.000f, 0.08f); // Subtle glass rim
        inline constexpr ImVec4 HighlightTop    = ImVec4(1.000f, 1.000f, 1.000f, 0.065f);// Micro-bevel top edge highlight
        inline constexpr ImVec4 ShadowDrop      = ImVec4(0.000f, 0.000f, 0.000f, 0.52f); // Soft drop shadow
        inline constexpr ImVec4 SeparatorLine   = ImVec4(0.133f, 0.133f, 0.133f, 1.00f); // #222222

        // Typography hierarchy
        inline constexpr ImVec4 TextPrimary     = ImVec4(0.894f, 0.894f, 0.894f, 1.00f); // #E4E4E4
        inline constexpr ImVec4 TextSecondary   = ImVec4(0.620f, 0.620f, 0.620f, 1.00f); // #9E9E9E
        inline constexpr ImVec4 TextMuted       = ImVec4(0.400f, 0.400f, 0.400f, 1.00f); // #666666
        inline constexpr ImVec4 TextDisabled    = ImVec4(0.365f, 0.365f, 0.365f, 1.00f); // #5D5D5D

        // Brand & interactive accents (Lucky Engine Warm Amber / Gold)
        inline constexpr ImVec4 AccentPrimary      = ImVec4(0.847f, 0.604f, 0.235f, 1.00f); // #D89A3C
        inline constexpr ImVec4 AccentPrimaryHover = ImVec4(0.898f, 0.663f, 0.298f, 1.00f); // #E5A94C
        inline constexpr ImVec4 AccentPrimarySoft  = ImVec4(0.847f, 0.604f, 0.235f, 0.20f); // Subtle active/selected fill
        inline constexpr ImVec4 AccentPrimaryDim   = ImVec4(0.847f, 0.604f, 0.235f, 0.12f);
        inline constexpr ImVec4 FocusRing          = ImVec4(0.898f, 0.663f, 0.298f, 0.92f); // Keyboard focus indicator

        // KiteEngine brand mark palette (concave 4-quadrant kite)
        inline constexpr ImVec4 BrandSilverLight   = ImVec4(0.910f, 0.910f, 0.910f, 1.00f); // #E8E8E8
        inline constexpr ImVec4 BrandAmberLight    = ImVec4(0.910f, 0.686f, 0.333f, 1.00f); // #E8AF55
        inline constexpr ImVec4 BrandAmberPrimary  = AccentPrimary;                         // #D89A3C
        inline constexpr ImVec4 BrandSilverShade   = ImVec4(0.741f, 0.741f, 0.741f, 1.00f); // #BDBDBD

        // Compatibility aliases so existing callers immediately adopt Warm Amber without bright blue leaks
        inline constexpr ImVec4 AccentBlue      = AccentPrimary;
        inline constexpr ImVec4 AccentBlueHover = AccentPrimaryHover;
        inline constexpr ImVec4 AccentBlueSoft  = AccentPrimarySoft;
        inline constexpr ImVec4 AccentBlueDim   = AccentPrimaryDim;

        // Semantic icon tints
        inline constexpr ImVec4 IconNeutral     = ImVec4(0.863f, 0.863f, 0.863f, 1.00f); // #DCDCDC
        inline constexpr ImVec4 IconMuted       = ImVec4(0.478f, 0.478f, 0.478f, 1.00f); // #7A7A7A
        inline constexpr ImVec4 IconDisabled    = ImVec4(0.340f, 0.340f, 0.340f, 0.55f); // Disabled icon tint
        inline constexpr ImVec4 IconLight       = ImVec4(0.890f, 0.725f, 0.467f, 1.00f); // #E3B977
        inline constexpr ImVec4 IconCollider    = ImVec4(0.494f, 0.800f, 0.671f, 1.00f); // #7ECCAB
        inline constexpr ImVec4 IconTrigger     = ImVec4(0.725f, 0.651f, 0.918f, 1.00f); // #B9A6EA

        // Shared chrome metrics tuned to UE5/Unity 6 matte proportions.
        inline constexpr float IconToolbar       = 16.0f;
        inline constexpr float IconViewport      = 17.0f;
        inline constexpr float IconTab           = 15.0f;
        inline constexpr float IconComponent     = 16.0f;
        inline constexpr float IconInline        = 15.0f;
        inline constexpr float ChromeGap         = 6.0f;
        inline constexpr float ToolbarButtonH    = 28.0f;
        inline constexpr float ViewportButtonH   = 26.0f;
        inline constexpr float ToolbarH          = 40.0f;
        inline constexpr float IconSlot          = 19.0f;
        inline constexpr float WorkspaceBarH     = 34.0f;
        inline constexpr float ActivityRailW     = 42.0f;
        inline constexpr float StatusBarH        = 24.0f;

        // Rounding, spacing & typography scale tokens
        inline constexpr float RoundingNone      = 0.0f;
        inline constexpr float RoundingXs        = 2.0f;
        inline constexpr float RoundingSm        = 3.0f;
        inline constexpr float RoundingMd        = 4.0f;
        inline constexpr float RoundingLg        = 6.0f;
        inline constexpr float SpaceXs           = 2.0f;
        inline constexpr float SpaceSm           = 4.0f;
        inline constexpr float SpaceMd           = 6.0f;
        inline constexpr float SpaceLg           = 8.0f;
        inline constexpr float SpaceXl           = 12.0f;
        inline constexpr float FontScaleSmall    = 0.85f;
        inline constexpr float FontScaleBody     = 1.00f;
        inline constexpr float FontScaleTitle    = 1.12f;

        // Transport, compile, diagnostics (restrained saturation)
        inline constexpr ImVec4 PlayGreen        = ImVec4(0.231f, 0.651f, 0.431f, 1.00f); // #3BA66E
        inline constexpr ImVec4 PlayGreenSoft    = ImVec4(0.231f, 0.651f, 0.431f, 0.20f);
        inline constexpr ImVec4 PauseAmber       = ImVec4(0.847f, 0.604f, 0.235f, 1.00f); // #D89A3C
        inline constexpr ImVec4 StopRed          = ImVec4(0.788f, 0.294f, 0.294f, 1.00f); // #C94B4B
        inline constexpr ImVec4 CompileCyan      = ImVec4(0.345f, 0.600f, 0.722f, 1.00f); // #5899B8
        inline constexpr ImVec4 CompileCyanSoft  = ImVec4(0.345f, 0.600f, 0.722f, 0.18f);
        inline constexpr ImVec4 InfoBlue         = ImVec4(0.361f, 0.604f, 0.839f, 1.00f); // #5C9AD6
        inline constexpr ImVec4 InfoBlueSoft     = ImVec4(0.361f, 0.604f, 0.839f, 0.18f);
        inline constexpr ImVec4 WarningAmber     = ImVec4(0.875f, 0.651f, 0.255f, 1.00f); // #DFA641
        inline constexpr ImVec4 WarningAmberSoft = ImVec4(0.875f, 0.651f, 0.255f, 0.18f);
        inline constexpr ImVec4 ErrorRed         = ImVec4(0.839f, 0.310f, 0.310f, 1.00f); // #D64F4F
        inline constexpr ImVec4 ErrorRedSoft     = ImVec4(0.839f, 0.310f, 0.310f, 0.18f);

        // Transform axis colors (restrained ergonomic RGB pills)
        inline constexpr ImVec4 AxisX           = ImVec4(0.745f, 0.267f, 0.267f, 1.00f); // #BE4444
        inline constexpr ImVec4 AxisY           = ImVec4(0.267f, 0.588f, 0.318f, 1.00f); // #449651
        inline constexpr ImVec4 AxisZ           = ImVec4(0.255f, 0.467f, 0.765f, 1.00f); // #4177C3
        inline constexpr ImVec4 AxisW           = ImVec4(0.600f, 0.388f, 0.722f, 1.00f); // #9963B8

        // Asset category bar accents (subdued tool-grade tones)
        inline constexpr ImVec4 CatScene        = ImVec4(0.275f, 0.620f, 0.580f, 1.00f);
        inline constexpr ImVec4 CatMaterial     = ImVec4(0.310f, 0.667f, 0.467f, 1.00f);
        inline constexpr ImVec4 CatShader       = ImVec4(0.361f, 0.569f, 0.788f, 1.00f);
        inline constexpr ImVec4 CatTexture      = ImVec4(0.765f, 0.345f, 0.392f, 1.00f);
        inline constexpr ImVec4 CatMesh         = ImVec4(0.345f, 0.659f, 0.745f, 1.00f);
        inline constexpr ImVec4 CatAudio        = ImVec4(0.620f, 0.494f, 0.800f, 1.00f);
        inline constexpr ImVec4 CatAnimation    = ImVec4(0.824f, 0.643f, 0.329f, 1.00f);
        inline constexpr ImVec4 CatVFX          = ImVec4(0.824f, 0.525f, 0.267f, 1.00f);
        inline constexpr ImVec4 CatPrefab       = ImVec4(0.420f, 0.600f, 0.788f, 1.00f);
        inline constexpr ImVec4 CatUI           = ImVec4(0.745f, 0.439f, 0.667f, 1.00f);
        inline constexpr ImVec4 CatFolder       = ImVec4(0.560f, 0.560f, 0.560f, 1.00f); // Matte neutral folder
        inline constexpr ImVec4 CatScript       = ImVec4(0.533f, 0.627f, 0.718f, 1.00f);
        inline constexpr ImVec4 CatDefault      = ImVec4(0.460f, 0.460f, 0.460f, 1.00f);

        // Density control
        void SetDensity(EditorDensity density);
        EditorDensity GetDensity();
        float GetDensityScale(EditorDensity density);

        // Apply the full Matte Graphite & Warm Amber palette + layout metrics to ImGuiStyle
        void ApplyObsidianTheme(ImGuiStyle& style, float dpiScale = 1.0f);
        void ApplyObsidianTheme(ImGuiStyle& style, float dpiScale, EditorDensity density);
        void ApplyObsidianColors(ImGuiStyle& style);
        void ApplyObsidianMetrics(ImGuiStyle& style, float dpiScale = 1.0f);
        void ApplyObsidianMetrics(ImGuiStyle& style, float dpiScale, EditorDensity density);

        // Token validation & accessibility contrast helpers
        float ComputeContrastRatio(const ImVec4& fg, const ImVec4& bg);
        bool ValidateThemeTokens(const ImGuiStyle& style, std::vector<ThemeValidationIssue>* outIssues = nullptr);

        // Color & asset helpers
        ImU32 ToU32(const ImVec4& col, float alphaScale = 1.0f);
        ImVec4 WithAlpha(const ImVec4& col, float alpha);
        ImVec4 GetAssetCategoryColor(const std::string& assetTypeOrExtension);

    } // namespace EditorTheme

} // namespace Kite
