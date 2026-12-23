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

#include "Kite/EditorTheme.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>

namespace Kite::EditorTheme {

    namespace {
        std::atomic<uint8_t> s_Density{ static_cast<uint8_t>(EditorDensity::Comfortable) };

        std::string ToLowerCopy(const std::string& value) {
            std::string out = value;
            std::transform(out.begin(), out.end(), out.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return out;
        }

        float LinearizeChannel(float c) {
            c = std::clamp(c, 0.0f, 1.0f);
            return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }

        float RelativeLuminance(const ImVec4& col) {
            return 0.2126f * LinearizeChannel(col.x) +
                   0.7152f * LinearizeChannel(col.y) +
                   0.0722f * LinearizeChannel(col.z);
        }

        bool ApproxEqualColor(const ImVec4& a, const ImVec4& b, float eps = 0.002f) {
            return std::fabs(a.x - b.x) <= eps &&
                   std::fabs(a.y - b.y) <= eps &&
                   std::fabs(a.z - b.z) <= eps &&
                   std::fabs(a.w - b.w) <= eps;
        }

        bool IsValidColor(const ImVec4& c) {
            return std::isfinite(c.x) && std::isfinite(c.y) && std::isfinite(c.z) && std::isfinite(c.w) &&
                   c.x >= 0.0f && c.x <= 1.0f &&
                   c.y >= 0.0f && c.y <= 1.0f &&
                   c.z >= 0.0f && c.z <= 1.0f &&
                   c.w >= 0.0f && c.w <= 1.0f;
        }
    } // namespace

    void SetDensity(EditorDensity density) {
        s_Density.store(static_cast<uint8_t>(density), std::memory_order_relaxed);
    }

    EditorDensity GetDensity() {
        const uint8_t raw = s_Density.load(std::memory_order_relaxed);
        return (raw == static_cast<uint8_t>(EditorDensity::Compact))
            ? EditorDensity::Compact
            : EditorDensity::Comfortable;
    }

    float GetDensityScale(EditorDensity density) {
        return (density == EditorDensity::Compact) ? 0.85f : 1.00f;
    }

    void ApplyObsidianTheme(ImGuiStyle& style, float dpiScale) {
        ApplyObsidianTheme(style, dpiScale, GetDensity());
    }

    void ApplyObsidianTheme(ImGuiStyle& style, float dpiScale, EditorDensity density) {
        ApplyObsidianColors(style);
        ApplyObsidianMetrics(style, dpiScale, density);
    }

    void ApplyObsidianColors(ImGuiStyle& style) {
        ImGui::StyleColorsDark(&style);
        auto& colors = style.Colors;

        // Typography
        colors[ImGuiCol_Text]                   = TextPrimary;
        colors[ImGuiCol_TextDisabled]           = TextDisabled;
        colors[ImGuiCol_TextSelectedBg]         = WithAlpha(AccentPrimary, 0.36f);

        // 5-tier Matte Graphite surfaces
        colors[ImGuiCol_WindowBg]               = BgPanel;
        colors[ImGuiCol_ChildBg]                = BgPanel;
        colors[ImGuiCol_PopupBg]                = WithAlpha(BgElevated, 0.98f);
        colors[ImGuiCol_Border]                 = BorderSubtle;
        colors[ImGuiCol_BorderShadow]           = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);

        // Input wells, sliders & checkboxes
        colors[ImGuiCol_FrameBg]                = BgInput;
        colors[ImGuiCol_FrameBgHovered]         = BgHover;
        colors[ImGuiCol_FrameBgActive]          = BgActive;

        // Title & Menu Bar
        colors[ImGuiCol_TitleBg]                = BgVoid;
        colors[ImGuiCol_TitleBgActive]          = BgElevated;
        colors[ImGuiCol_TitleBgCollapsed]       = BgVoid;
        colors[ImGuiCol_MenuBarBg]              = BgVoid;

        // Scrollbars (pure neutral graphite)
        colors[ImGuiCol_ScrollbarBg]            = WithAlpha(BgVoid, 0.60f);
        colors[ImGuiCol_ScrollbarGrab]          = ScrollbarGrab;
        colors[ImGuiCol_ScrollbarGrabHovered]   = ScrollbarGrabHover;
        colors[ImGuiCol_ScrollbarGrabActive]    = ScrollbarGrabActive;

        // Accents & interactive states (Warm Amber)
        colors[ImGuiCol_CheckMark]              = AccentPrimaryHover;
        colors[ImGuiCol_CheckboxSelectedBg]     = AccentPrimarySoft;
        colors[ImGuiCol_SliderGrab]             = AccentPrimary;
        colors[ImGuiCol_SliderGrabActive]       = AccentPrimaryHover;

        // Buttons
        colors[ImGuiCol_Button]                 = BgElevated;
        colors[ImGuiCol_ButtonHovered]          = BgHover;
        colors[ImGuiCol_ButtonActive]           = BgActive;

        // Headers / Tree nodes / Selectables
        colors[ImGuiCol_Header]                 = BgHeader;
        colors[ImGuiCol_HeaderHovered]          = BgHover;
        colors[ImGuiCol_HeaderActive]           = AccentPrimarySoft;

        // Separators & Docking Splitters
        colors[ImGuiCol_Separator]              = SeparatorLine;
        colors[ImGuiCol_SeparatorHovered]       = AccentPrimary;
        colors[ImGuiCol_SeparatorActive]        = AccentPrimaryHover;

        // Resize grips
        colors[ImGuiCol_ResizeGrip]             = ResizeGrip;
        colors[ImGuiCol_ResizeGripHovered]      = WithAlpha(AccentPrimary, 0.70f);
        colors[ImGuiCol_ResizeGripActive]       = AccentPrimary;

        // Tabs (Matte docked tabs with subtle Warm Amber top accent)
        colors[ImGuiCol_Tab]                    = BgVoid;
        colors[ImGuiCol_TabHovered]             = BgElevated;
        colors[ImGuiCol_TabSelected]            = BgPanel;
        colors[ImGuiCol_TabSelectedOverline]    = AccentPrimary;
        colors[ImGuiCol_TabDimmed]              = BgVoid;
        colors[ImGuiCol_TabDimmedSelected]      = TabDimmedSelected;
        colors[ImGuiCol_TabDimmedSelectedOverline] = WithAlpha(AccentPrimary, 0.40f);

        // Docking
        colors[ImGuiCol_DockingPreview]         = WithAlpha(AccentPrimary, 0.38f);
        colors[ImGuiCol_DockingEmptyBg]         = BgVoid;

        // Tables & Property grids
        colors[ImGuiCol_TableHeaderBg]          = BgHeader;
        colors[ImGuiCol_TableBorderStrong]      = BorderStrong;
        colors[ImGuiCol_TableBorderLight]       = BorderSubtle;
        colors[ImGuiCol_TableRowBg]             = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
        colors[ImGuiCol_TableRowBgAlt]          = TableRowAlt;
        colors[ImGuiCol_TextLink]               = AccentPrimaryHover;
        colors[ImGuiCol_TreeLines]              = BorderSubtle;

        // Plots, DragDrop & Keyboard Navigation
        colors[ImGuiCol_PlotLines]              = AccentPrimary;
        colors[ImGuiCol_PlotLinesHovered]       = AccentPrimaryHover;
        colors[ImGuiCol_PlotHistogram]          = PlayGreen;
        colors[ImGuiCol_PlotHistogramHovered]   = CompileCyan;
        colors[ImGuiCol_DragDropTarget]         = WithAlpha(AccentPrimary, 0.90f);
        colors[ImGuiCol_NavCursor]              = FocusRing;
        colors[ImGuiCol_NavWindowingHighlight]  = WithAlpha(AccentPrimary, 0.70f);
        colors[ImGuiCol_NavWindowingDimBg]      = NavWindowDim;
        colors[ImGuiCol_ModalWindowDimBg]       = ModalDim;
    }

    void ApplyObsidianMetrics(ImGuiStyle& style, float dpiScale) {
        ApplyObsidianMetrics(style, dpiScale, GetDensity());
    }

    void ApplyObsidianMetrics(ImGuiStyle& style, float dpiScale, EditorDensity density) {
        const float s = (dpiScale > 0.5f) ? dpiScale : 1.0f;
        const float d = GetDensityScale(density);

        style.WindowRounding         = RoundingNone;
        style.ChildRounding          = RoundingSm + 0.5f;
        style.FrameRounding          = RoundingSm + 0.5f;
        style.PopupRounding          = RoundingMd + 1.0f;
        style.ScrollbarRounding      = RoundingMd;
        style.GrabRounding           = RoundingSm;
        style.TabRounding            = RoundingSm;
        style.TreeLinesRounding      = RoundingXs;

        style.WindowPadding          = ImVec2(7.0f * s * d, 7.0f * s * d);
        style.FramePadding           = ImVec2(7.0f * s, 4.0f * s * d);
        style.CellPadding            = ImVec2(6.0f * s, 3.0f * s * d);
        style.ItemSpacing            = ImVec2(SpaceMd * s, SpaceSm * s * d);
        style.ItemInnerSpacing       = ImVec2(5.0f * s, SpaceSm * s * d);
        style.TouchExtraPadding      = ImVec2(0.0f, 0.0f);
        style.IndentSpacing          = 14.0f * s;
        style.ScrollbarSize          = 10.0f * s;
        style.GrabMinSize            = 8.0f * s;

        style.WindowBorderSize       = 1.0f;
        style.ChildBorderSize        = 1.0f;
        style.PopupBorderSize        = 1.0f;
        style.FrameBorderSize        = 0.0f;
        style.TabBorderSize          = 0.0f;
        style.TabBarBorderSize       = 1.0f;
        style.TabBarOverlineSize     = 2.0f;
        style.DockingSeparatorSize   = 2.0f;
        style.SeparatorTextBorderSize = 1.0f;
        style.WindowMenuButtonPosition = ImGuiDir_Right;
    }

    float ComputeContrastRatio(const ImVec4& fg, const ImVec4& bg) {
        const float l1 = RelativeLuminance(fg);
        const float l2 = RelativeLuminance(bg);
        const float lighter = std::max(l1, l2);
        const float darker = std::min(l1, l2);
        return (lighter + 0.05f) / (darker + 0.05f);
    }

    bool ValidateThemeTokens(const ImGuiStyle& style, std::vector<ThemeValidationIssue>* outIssues) {
        if (outIssues) outIssues->clear();
        auto addIssue = [&](const char* name, std::string reason) {
            if (outIssues) {
                outIssues->push_back(ThemeValidationIssue{ name, std::move(reason) });
            }
        };

        // 1. Surface hierarchy monotonicity & achromatic neutrality
        const struct { const char* Name; ImVec4 Color; } surfaces[] = {
            { "BgVoid", BgVoid },
            { "BgInput", BgInput },
            { "BgPanel", BgPanel },
            { "BgElevated", BgElevated },
            { "BgHeader", BgHeader },
            { "BgHover", BgHover },
            { "BgActive", BgActive },
        };
        float prevLum = -1.0f;
        for (const auto& s : surfaces) {
            if (!IsValidColor(s.Color)) {
                addIssue(s.Name, "Surface token contains out-of-range or non-finite component");
                continue;
            }
            if (std::fabs(s.Color.x - s.Color.y) > 0.002f || std::fabs(s.Color.y - s.Color.z) > 0.002f) {
                addIssue(s.Name, "Core graphite surface token must be achromatic (R == G == B)");
            }
            const float lum = RelativeLuminance(s.Color);
            if (lum <= prevLum) {
                addIssue(s.Name, "Surface luminance must strictly increase from BgVoid to BgActive");
            }
            prevLum = lum;
        }

        // 2. All ImGuiCol slots must be finite and within [0, 1]
        for (int i = 0; i < ImGuiCol_COUNT; ++i) {
            if (!IsValidColor(style.Colors[i])) {
                addIssue("ImGuiCol", std::string("Color slot ") + std::to_string(i) + " is out-of-range or non-finite");
            }
        }

        // 3. Canonical panel color bindings (rejects undefined/default Dear ImGui panel colors)
        const struct { ImGuiCol Slot; const char* Name; ImVec4 Expected; } expectedColors[] = {
            { ImGuiCol_Text,            "ImGuiCol_Text",            TextPrimary },
            { ImGuiCol_TextDisabled,    "ImGuiCol_TextDisabled",    TextDisabled },
            { ImGuiCol_WindowBg,        "ImGuiCol_WindowBg",        BgPanel },
            { ImGuiCol_ChildBg,         "ImGuiCol_ChildBg",         BgPanel },
            { ImGuiCol_PopupBg,         "ImGuiCol_PopupBg",         WithAlpha(BgElevated, 0.98f) },
            { ImGuiCol_Border,          "ImGuiCol_Border",          BorderSubtle },
            { ImGuiCol_FrameBg,         "ImGuiCol_FrameBg",         BgInput },
            { ImGuiCol_Button,          "ImGuiCol_Button",          BgElevated },
            { ImGuiCol_ButtonHovered,   "ImGuiCol_ButtonHovered",   BgHover },
            { ImGuiCol_ButtonActive,    "ImGuiCol_ButtonActive",    BgActive },
            { ImGuiCol_Header,          "ImGuiCol_Header",          BgHeader },
            { ImGuiCol_NavCursor,       "ImGuiCol_NavCursor",       FocusRing },
            { ImGuiCol_TabSelectedOverline, "ImGuiCol_TabSelectedOverline", AccentPrimary },
            { ImGuiCol_DockingEmptyBg,  "ImGuiCol_DockingEmptyBg",  BgVoid },
        };
        for (const auto& ec : expectedColors) {
            if (!ApproxEqualColor(style.Colors[ec.Slot], ec.Expected)) {
                addIssue(ec.Name, "Panel style color does not match canonical EditorTheme token");
            }
        }

        // 4. Accessibility contrast thresholds against BgPanel
        const float primaryContrast = ComputeContrastRatio(TextPrimary, BgPanel);
        if (primaryContrast < 7.0f) {
            addIssue("TextPrimary", "Contrast ratio against BgPanel below 7.0");
        }
        const float secondaryContrast = ComputeContrastRatio(TextSecondary, BgPanel);
        if (secondaryContrast < 4.5f) {
            addIssue("TextSecondary", "Contrast ratio against BgPanel below 4.5");
        }
        const struct { const char* Name; ImVec4 Color; } statusColors[] = {
            { "PlayGreen", PlayGreen },
            { "WarningAmber", WarningAmber },
            { "ErrorRed", ErrorRed },
            { "InfoBlue", InfoBlue },
            { "CompileCyan", CompileCyan },
            { "AccentPrimary", AccentPrimary },
        };
        for (const auto& sc : statusColors) {
            if (ComputeContrastRatio(sc.Color, BgPanel) < 3.0f) {
                addIssue(sc.Name, "Semantic/status contrast ratio against BgPanel below 3.0");
            }
        }

        return outIssues ? outIssues->empty() : true;
    }

    ImU32 ToU32(const ImVec4& col, float alphaScale) {
        ImVec4 c = col;
        c.w = std::clamp(c.w * alphaScale, 0.0f, 1.0f);
        return ImGui::ColorConvertFloat4ToU32(c);
    }

    ImVec4 WithAlpha(const ImVec4& col, float alpha) {
        return ImVec4(col.x, col.y, col.z, std::clamp(alpha, 0.0f, 1.0f));
    }

    ImVec4 GetAssetCategoryColor(const std::string& assetTypeOrExtension) {
        const std::string k = ToLowerCopy(assetTypeOrExtension);
        if (k.empty()) return CatDefault;

        if (k.find("folder") != std::string::npos || k == "dir" || k == "directory")
            return CatFolder;
        if (k.find("material") != std::string::npos || k == "mat")
            return CatMaterial;
        if (k.find("shader") != std::string::npos || k == ".hlsl" || k == ".kiteshader")
            return CatShader;
        if (k.find("texture") != std::string::npos || k.find("image") != std::string::npos ||
            k == ".png" || k == ".jpg" || k == ".jpeg" || k == ".tga" || k == ".dds" || k == ".hdr" || k == ".exr")
            return CatTexture;
        if (k.find("mesh") != std::string::npos || k.find("model") != std::string::npos ||
            k == ".obj" || k == ".fbx" || k == ".gltf" || k == ".glb")
            return CatMesh;
        if (k.find("scene") != std::string::npos || k == ".kitescene")
            return CatScene;
        if (k.find("audio") != std::string::npos || k.find("sound") != std::string::npos ||
            k == ".wav" || k == ".ogg" || k == ".mp3")
            return CatAudio;
        if (k.find("anim") != std::string::npos)
            return CatAnimation;
        if (k.find("vfx") != std::string::npos || k.find("particle") != std::string::npos)
            return CatVFX;
        if (k.find("prefab") != std::string::npos || k.find("assembly") != std::string::npos)
            return CatPrefab;
        if (k.find("ui") != std::string::npos || k.find("canvas") != std::string::npos)
            return CatUI;
        if (k.find("script") != std::string::npos || k.find("lua") != std::string::npos || k.find("code") != std::string::npos ||
            k == ".lua" || k == ".cpp" || k == ".hpp" || k == ".json")
            return CatScript;

        return CatDefault;
    }

} // namespace Kite::EditorTheme
