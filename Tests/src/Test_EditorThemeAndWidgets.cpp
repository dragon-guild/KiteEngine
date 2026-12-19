#include <Kite/EditorTheme.hpp>
#include <Kite/EditorWidgets.hpp>
#include <imgui.h>

#include <cmath>
#include <cstdio>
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

    // Contrast ratio sanity
    const float primaryContrast = Kite::EditorTheme::ComputeContrastRatio(
        Kite::EditorTheme::TextPrimary, Kite::EditorTheme::BgPanel);
    Check(primaryContrast >= 7.0f, "TextPrimary vs BgPanel contrast >= 7.0");
    std::printf("[INFO] TextPrimary/BgPanel contrast = %.2f:1\n", primaryContrast);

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

        (void)Kite::EditorWidgets::DrawEmptyStateWithAction(
            Kite::EditorIconId::Entity, "No Entity Selected", "Pick an entity to inspect properties.", "Create Entity");
    }
    ImGui::End();
    ImGui::Render();
    Check(ImGui::GetDrawData() != nullptr && ImGui::GetDrawData()->Valid, "ImGui draw data valid after shared widgets");

    ImGui::DestroyContext(ctx);
    if (g_Failures == 0) {
        std::printf("[PASS] KiteM56ThemeAndWidgetsTests\n");
        return 0;
    }
    return 1;
}
