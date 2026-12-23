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

#include <Kite/EditorIconAtlas.hpp>
#include <Kite/EditorShortcutHelpOverlay.hpp>
#include <Kite/EditorTheme.hpp>
#include <Kite/EditorWidgets.hpp>
#include <imgui.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <vector>

namespace {
    int g_Failures = 0;

    void Check(bool cond, const char* msg) {
        if (!cond) {
            std::fprintf(stderr, "[FAIL] %s\n", msg);
            ++g_Failures;
        }
    }
} // namespace

int main() {
    IMGUI_CHECKVERSION();
    ImGuiContext* ctx = ImGui::CreateContext();
    Check(ctx != nullptr, "ImGui::CreateContext succeeded");

    ImGuiStyle style;
    const float dpiScales[] = { 1.0f, 1.25f, 1.5f, 2.0f };
    for (float dpi : dpiScales) {
        Kite::EditorTheme::SetDensity(Kite::EditorTheme::EditorDensity::Comfortable);
        Kite::EditorTheme::ApplyObsidianTheme(style, dpi);
        std::vector<Kite::EditorTheme::ThemeValidationIssue> issues;
        const bool ok = Kite::EditorTheme::ValidateThemeTokens(style, &issues);
        if (!ok) {
            for (const auto& issue : issues) {
                std::fprintf(stderr, "  issue: %s - %s\n", issue.TokenName.c_str(), issue.Reason.c_str());
            }
        }
        Check(ok, "ValidateThemeTokens passes for Comfortable density");

        Kite::EditorTheme::ApplyObsidianTheme(style, dpi, Kite::EditorTheme::EditorDensity::Compact);
        issues.clear();
        Check(Kite::EditorTheme::ValidateThemeTokens(style, &issues), "ValidateThemeTokens passes for Compact density");
    }

    // Verify Compact density reduces vertical padding compared to Comfortable
    ImGuiStyle compactStyle;
    ImGuiStyle comfortableStyle;
    Kite::EditorTheme::ApplyObsidianTheme(compactStyle, 1.0f, Kite::EditorTheme::EditorDensity::Compact);
    Kite::EditorTheme::ApplyObsidianTheme(comfortableStyle, 1.0f, Kite::EditorTheme::EditorDensity::Comfortable);
    Check(compactStyle.FramePadding.y < comfortableStyle.FramePadding.y, "Compact FramePadding.y < Comfortable");
    Check(compactStyle.CellPadding.y < comfortableStyle.CellPadding.y, "Compact CellPadding.y < Comfortable");
    Check(compactStyle.ItemSpacing.y < comfortableStyle.ItemSpacing.y, "Compact ItemSpacing.y < Comfortable");

    // Verify ValidateThemeTokens rejects unstyled Dear ImGui dark defaults
    ImGuiStyle defaultDark;
    ImGui::StyleColorsDark(&defaultDark);
    std::vector<Kite::EditorTheme::ThemeValidationIssue> darkIssues;
    Check(!Kite::EditorTheme::ValidateThemeTokens(defaultDark, &darkIssues),
          "ValidateThemeTokens rejects unstyled StyleColorsDark");
    Check(!darkIssues.empty(), "ValidateThemeTokens reports issues for unstyled StyleColorsDark");

    // Verify mutated panel color is rejected
    ImGuiStyle mutated = comfortableStyle;
    mutated.Colors[ImGuiCol_WindowBg] = ImVec4(0.9f, 0.1f, 0.1f, 1.0f);
    std::vector<Kite::EditorTheme::ThemeValidationIssue> mutIssues;
    Check(!Kite::EditorTheme::ValidateThemeTokens(mutated, &mutIssues),
          "ValidateThemeTokens rejects undefined mutated WindowBg");
    mutated = comfortableStyle;
    mutated.Colors[ImGuiCol_Button] = ImVec4(0.1f, 0.2f, 0.8f, 1.0f);
    Check(!Kite::EditorTheme::ValidateThemeTokens(mutated, &mutIssues),
          "ValidateThemeTokens rejects undefined mutated Button");

    // Contrast ratio & WCAG accessibility checks (M56-D0.1)
    const float primaryContrast = Kite::EditorTheme::ComputeContrastRatio(
        Kite::EditorTheme::TextPrimary, Kite::EditorTheme::BgPanel);
    const float primaryElevatedContrast = Kite::EditorTheme::ComputeContrastRatio(
        Kite::EditorTheme::TextPrimary, Kite::EditorTheme::BgElevated);
    const float primaryInputContrast = Kite::EditorTheme::ComputeContrastRatio(
        Kite::EditorTheme::TextPrimary, Kite::EditorTheme::BgInput);
    const float secondaryContrast = Kite::EditorTheme::ComputeContrastRatio(
        Kite::EditorTheme::TextSecondary, Kite::EditorTheme::BgPanel);
    const float greenContrast = Kite::EditorTheme::ComputeContrastRatio(
        Kite::EditorTheme::PlayGreen, Kite::EditorTheme::BgPanel);
    const float amberContrast = Kite::EditorTheme::ComputeContrastRatio(
        Kite::EditorTheme::WarningAmber, Kite::EditorTheme::BgPanel);
    const float redContrast = Kite::EditorTheme::ComputeContrastRatio(
        Kite::EditorTheme::ErrorRed, Kite::EditorTheme::BgPanel);
    const float blueContrast = Kite::EditorTheme::ComputeContrastRatio(
        Kite::EditorTheme::InfoBlue, Kite::EditorTheme::BgPanel);
    const float accentContrast = Kite::EditorTheme::ComputeContrastRatio(
        Kite::EditorTheme::AccentPrimary, Kite::EditorTheme::BgPanel);

    Check(primaryContrast >= 7.0f, "TextPrimary vs BgPanel contrast >= 7.0");
    Check(primaryElevatedContrast >= 7.0f, "TextPrimary vs BgElevated contrast >= 7.0");
    Check(primaryInputContrast >= 7.0f, "TextPrimary vs BgInput contrast >= 7.0");
    Check(secondaryContrast >= 4.5f, "TextSecondary vs BgPanel contrast >= 4.5");
    Check(greenContrast >= 3.0f, "PlayGreen vs BgPanel contrast >= 3.0");
    Check(amberContrast >= 3.0f, "WarningAmber vs BgPanel contrast >= 3.0");
    Check(redContrast >= 3.0f, "ErrorRed vs BgPanel contrast >= 3.0");
    Check(blueContrast >= 3.0f, "InfoBlue vs BgPanel contrast >= 3.0");
    Check(accentContrast >= 3.0f, "AccentPrimary vs BgPanel contrast >= 3.0");
    std::printf("[INFO] Contrast ratios on BgPanel: TextPrimary=%.2f:1 TextSecondary=%.2f:1 Accent=%.2f:1 Play=%.2f:1 Warn=%.2f:1 Err=%.2f:1 Info=%.2f:1\n",
                primaryContrast, secondaryContrast, accentContrast, greenContrast, amberContrast, redContrast, blueContrast);

    // DPI monotonic metric scaling across 100%-200% for Comfortable & Compact densities
    for (auto density : { Kite::EditorTheme::EditorDensity::Comfortable, Kite::EditorTheme::EditorDensity::Compact }) {
        float prevFramePadY = 0.0f;
        float prevItemSpaceX = 0.0f;
        float prevIndent = 0.0f;
        float prevScrollbar = 0.0f;
        for (float dpi : dpiScales) {
            ImGuiStyle s;
            Kite::EditorTheme::ApplyObsidianTheme(s, dpi, density);
            Check(s.FramePadding.y > 0.0f && s.FramePadding.y >= prevFramePadY, "FramePadding.y monotonically scales with DPI");
            Check(s.ItemSpacing.x > 0.0f && s.ItemSpacing.x >= prevItemSpaceX, "ItemSpacing.x monotonically scales with DPI");
            Check(s.IndentSpacing > 0.0f && s.IndentSpacing >= prevIndent, "IndentSpacing monotonically scales with DPI");
            Check(s.ScrollbarSize > 0.0f && s.ScrollbarSize >= prevScrollbar, "ScrollbarSize monotonically scales with DPI");
            prevFramePadY = s.FramePadding.y;
            prevItemSpaceX = s.ItemSpacing.x;
            prevIndent = s.IndentSpacing;
            prevScrollbar = s.ScrollbarSize;

            if (density == Kite::EditorTheme::EditorDensity::Compact) {
                ImGuiStyle comfy;
                Kite::EditorTheme::ApplyObsidianTheme(comfy, dpi, Kite::EditorTheme::EditorDensity::Comfortable);
                Check(s.FramePadding.y <= comfy.FramePadding.y + 1e-4f, "Compact FramePadding.y <= Comfortable at same DPI");
                Check(s.ItemSpacing.x <= comfy.ItemSpacing.x + 1e-4f, "Compact ItemSpacing.x <= Comfortable at same DPI");
            }
        }
    }

    // Headless ImGui frame smoke test for shared EditorWidgets chrome primitives (M56-A0.2)
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280.0f, 720.0f);
    io.DeltaTime = 1.0f / 60.0f;
    unsigned char* fontPixels = nullptr;
    int fontW = 0;
    int fontH = 0;
    io.Fonts->GetTexDataAsRGBA32(&fontPixels, &fontW, &fontH);
    io.Fonts->SetTexID(static_cast<ImTextureID>(1));
    Kite::EditorTheme::ApplyObsidianTheme(ImGui::GetStyle(), 1.0f, Kite::EditorTheme::EditorDensity::Comfortable);

    ImGui::NewFrame();
    if (ImGui::Begin("M56WidgetSmoke", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (Kite::EditorWidgets::BeginWorkspaceBar("##SmokeBar")) {
            Kite::EditorWidgets::IconButtonOptions normalOpts{};
            normalOpts.Tooltip = "Select Tool";
            normalOpts.Shortcut = "Q";
            normalOpts.AccessibleLabel = "Select";
            (void)Kite::EditorWidgets::IconButton("##BtnSelect", Kite::EditorIconId::Select, normalOpts);

            ImGui::SameLine();
            Kite::EditorWidgets::IconButtonOptions activeOpts = normalOpts;
            activeOpts.Active = true;
            (void)Kite::EditorWidgets::IconButton("##BtnMove", Kite::EditorIconId::Move, activeOpts);

            ImGui::SameLine();
            Kite::EditorWidgets::IconButtonOptions disabledOpts = normalOpts;
            disabledOpts.Disabled = true;
            (void)Kite::EditorWidgets::IconButton("##BtnSave", Kite::EditorIconId::Save, disabledOpts);
        }
        Kite::EditorWidgets::EndWorkspaceBar();

        const bool secOpen = Kite::EditorWidgets::SectionHeader(
            "##SmokeSection", "Transform", true, Kite::EditorIconId::Transform, "3");
        Check(secOpen, "SectionHeader returns defaultOpen=true");

        (void)Kite::EditorWidgets::DrawValidationBadge(
            "##ValInfo", Kite::EditorWidgets::ValidationSeverity::Info, "Info status message");
        (void)Kite::EditorWidgets::DrawValidationBadge(
            "##ValWarn", Kite::EditorWidgets::ValidationSeverity::Warning, "Warning status message", "Fix");
        (void)Kite::EditorWidgets::DrawValidationBadge(
            "##ValErr", Kite::EditorWidgets::ValidationSeverity::Error, "Error status message", "Retry");
        (void)Kite::EditorWidgets::DrawValidationBadge(
            "##ValOk", Kite::EditorWidgets::ValidationSeverity::Success, "Success status message");

        ImGui::Button("HoverTarget");
        Kite::EditorWidgets::TooltipIfHovered("Tooltip body", "Ctrl+K", true);

        const Kite::EditorIconId addIco = Kite::EditorIconId::Plus;
        (void)Kite::EditorWidgets::SegmentedTextButton("##SegAdd", &addIco, "Add", false, "Add item", 68.0f, true);
        (void)Kite::EditorWidgets::SegmentedTextButton("##SegActive", &addIco, "Active", true, "Active item", 72.0f, false);
        (void)Kite::EditorWidgets::CommandSearchTrigger("##CmdSearch", "Search...", "Ctrl+K", 180.0f);

        (void)Kite::EditorWidgets::DrawEmptyStateWithAction(
            Kite::EditorIconId::Entity, "No Entity Selected", "Pick an entity to inspect properties.", "Create Entity");
    }
    ImGui::End();
    ImGui::Render();
    Check(ImGui::GetDrawData() != nullptr && ImGui::GetDrawData()->Valid, "ImGui draw data valid after shared widgets");

    // EditorIconAtlas metadata, lookup, tint states & DPI buckets (M56-A1.2)
    constexpr size_t kIconCount = static_cast<size_t>(Kite::EditorIconId::Count);
    Check(kIconCount == 61u, "EditorIconId::Count == 61");
    for (size_t i = 0; i < kIconCount; ++i) {
        const auto id = static_cast<Kite::EditorIconId>(i);
        const auto& meta = Kite::GetEditorIconMetadata(id);
        Check(meta.Id == id, "Icon metadata Id matches enum");
        Check(meta.Name && *meta.Name, "Icon metadata Name non-empty");
        Check(meta.Filename && *meta.Filename, "Icon metadata Filename non-empty");
        Check(meta.DisplayLabel && *meta.DisplayLabel, "Icon metadata DisplayLabel non-empty");
        Check(meta.DefaultTooltip && *meta.DefaultTooltip, "Icon metadata DefaultTooltip non-empty");
        Check(meta.DefaultLogicalSize > 0.0f, "Icon metadata DefaultLogicalSize positive");

        Kite::EditorIconId resolved = Kite::EditorIconId::Count;
        Check(Kite::TryResolveEditorIconByName(meta.Name, resolved) && resolved == id,
              "TryResolveEditorIconByName round-trips canonical icon name");

        const ImVec4 normalTint = Kite::GetEditorIconTint(id, Kite::EditorIconState::Normal);
        const ImVec4 disabledTint = Kite::GetEditorIconTint(id, Kite::EditorIconState::Disabled);
        const ImVec4 activeTint = Kite::GetEditorIconTint(id, Kite::EditorIconState::Active);
        Check(disabledTint.w < normalTint.w, "Disabled icon tint alpha < Normal tint alpha");
        Check(activeTint.x == Kite::EditorTheme::AccentPrimaryHover.x, "Active icon tint uses AccentPrimaryHover");
    }

    auto colorEq = [](const ImVec4& a, const ImVec4& b) {
        return std::fabs(a.x - b.x) < 0.002f && std::fabs(a.y - b.y) < 0.002f &&
               std::fabs(a.z - b.z) < 0.002f && std::fabs(a.w - b.w) < 0.002f;
    };
    Check(colorEq(Kite::GetEditorIconSemanticColor(Kite::EditorIconId::Error), Kite::EditorTheme::ErrorRed),
          "Error icon semantic color matches EditorTheme::ErrorRed");
    Check(colorEq(Kite::GetEditorIconSemanticColor(Kite::EditorIconId::Warning), Kite::EditorTheme::WarningAmber),
          "Warning icon semantic color matches EditorTheme::WarningAmber");
    Check(colorEq(Kite::GetEditorIconSemanticColor(Kite::EditorIconId::Info), Kite::EditorTheme::InfoBlue),
          "Info icon semantic color matches EditorTheme::InfoBlue");

    const std::filesystem::path svgDir = std::filesystem::path(KITE_SOURCE_DIR) / "Editor" / "Resources" / "Icons" / "svg";
    uint32_t prevPx = 0u;
    for (float dpi : dpiScales) {
        Kite::EditorIconCpuAtlas atlas;
        Check(Kite::EditorIconAtlas::BuildCpuAtlas(dpi, svgDir, atlas), "BuildCpuAtlas succeeds across DPI scales");
        const uint32_t px = atlas.Buckets[3][static_cast<size_t>(Kite::EditorIconId::Select)].PixelSize;
        Check(px > prevPx, "Icon atlas DPI bucket pixel size increases monotonically");
        prevPx = px;
    }

    // Shortcut help overlay smoke test (M56-D0.1)
    {
        Kite::EditorShortcutHelpOverlay overlay;
        Check(overlay.GetShortcuts().size() >= 18u, "ShortcutHelpOverlay defines >= 18 shortcuts");
        overlay.Open();
        Check(overlay.IsOpen(), "ShortcutHelpOverlay opens cleanly");
        ImGui::NewFrame();
        overlay.RenderModal();
        ImGui::Render();
        Check(ImGui::GetDrawData() != nullptr && ImGui::GetDrawData()->Valid,
              "ImGui draw data valid for ShortcutHelpOverlay");
        overlay.Close();
        Check(!overlay.IsOpen(), "ShortcutHelpOverlay closes cleanly");
    }

    ImGui::DestroyContext(ctx);
    if (g_Failures == 0) {
        std::printf("[PASS] KiteM56ThemeAndWidgetsTests\n");
        return 0;
    }
    return 1;
}
