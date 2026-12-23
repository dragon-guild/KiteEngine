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

#include <Kite/ConsolePanel.hpp>
#include <Kite/EditorActivityRail.hpp>
#include <Kite/EditorCommandPalette.hpp>
#include <Kite/EditorShortcutHelpOverlay.hpp>
#include <Kite/EditorTheme.hpp>
#include <Kite/EditorWidgets.hpp>
#include <Kite/EditorWorkspaceState.hpp>
#include <imgui.h>

#include <chrono>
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

    bool DrawDataHasFiniteVertices(const ImDrawData* dd) {
        if (!dd || !dd->Valid) return false;
        for (int n = 0; n < dd->CmdListsCount; ++n) {
            const ImDrawList* dl = dd->CmdLists[n];
            for (int v = 0; v < dl->VtxBuffer.Size; ++v) {
                const ImVec2 p = dl->VtxBuffer[v].pos;
                if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
                    return false;
                }
            }
        }
        return true;
    }

    struct LayoutCase {
        float Width;
        float Height;
        float Dpi;
        const char* Label;
    };
} // namespace

int main() {
    IMGUI_CHECKVERSION();
    ImGuiContext* ctx = ImGui::CreateContext();
    Check(ctx != nullptr, "ImGui::CreateContext succeeded");

    ImGuiIO& io = ImGui::GetIO();
    io.DeltaTime = 1.0f / 60.0f;
    unsigned char* fontPixels = nullptr;
    int fontW = 0;
    int fontH = 0;
    io.Fonts->GetTexDataAsRGBA32(&fontPixels, &fontW, &fontH);
    io.Fonts->SetTexID(static_cast<ImTextureID>(1));

    std::vector<Kite::ActivityRailItem> railItems;
    railItems.push_back({ "scene", "Scene", "Scene Workspace", "", Kite::EditorIconId::Select, "", true, false, false, false });
    railItems.push_back({ "material", "Material", "Material Graph Studio", "", Kite::EditorIconId::Material, "", false, false, false, false });
    railItems.push_back({ "animation", "Animation", "Animation Studio", "", Kite::EditorIconId::Animation, "", false, false, false, false });
    railItems.push_back({ "plugins", "Plugins", "Toggle Plugins Manager", "", Kite::EditorIconId::Plugins, "", false, false, false, false });

    Kite::ConsolePanel console;
    console.Clear();

    Kite::EditorCommandPalette palette;
    palette.SetCommands({
        { "file.save", "Save Scene", "File", "Ctrl+S", Kite::EditorIconId::Save, true, [] {} },
        { "view.grid", "Toggle Reference Grid", "View", "", Kite::EditorIconId::Grid, true, [] {} }
    });
    Kite::EditorShortcutHelpOverlay shortcutHelp;

    constexpr LayoutCase kCases[] = {
        { 1280.0f,  720.0f, 1.00f, "1280x720@100%" },
        { 1280.0f,  720.0f, 1.25f, "1280x720@125%" },
        { 1920.0f, 1080.0f, 1.00f, "1920x1080@100%" },
        { 1920.0f, 1080.0f, 1.25f, "1920x1080@125%" },
        { 1920.0f, 1080.0f, 1.50f, "1920x1080@150%" },
        { 3840.0f, 2160.0f, 1.50f, "3840x2160@150%" },
        { 3840.0f, 2160.0f, 2.00f, "3840x2160@200%" }
    };

    for (const auto& c : kCases) {
        for (auto density : { Kite::EditorTheme::EditorDensity::Comfortable, Kite::EditorTheme::EditorDensity::Compact }) {
            io.DisplaySize = ImVec2(c.Width, c.Height);
            io.DisplayFramebufferScale = ImVec2(c.Dpi, c.Dpi);
            Kite::EditorTheme::ApplyObsidianTheme(ImGui::GetStyle(), c.Dpi, density);

            // Validate workspace dock split geometry
            Kite::EditorWorkspaceState ws{};
            Kite::ClampEditorWorkspaceRatios(ws);

            constexpr float kTabBarH = 30.0f;
            constexpr float kToolbarH = 42.0f;
            constexpr float kStatusBarH = 24.0f;
            const float railW = Kite::EditorTheme::ActivityRailW;
            const float dockW = c.Width - railW;
            const float dockH = c.Height - kTabBarH - kToolbarH - kStatusBarH;
            const float leftW = dockW * ws.SplitterLeftRatio;
            const float remAfterLeft = dockW - leftW;
            const float rightW = remAfterLeft * ws.SplitterRightRatio;
            const float centerW = remAfterLeft - rightW;
            const float bottomH = dockH * ws.SplitterBottomRatio;
            const float centerH = dockH - bottomH;

            Check(railW < c.Width * 0.10f, "ActivityRail occupies < 10% of display width");
            Check(leftW >= 200.0f, "Left panel width >= 200px");
            Check(rightW >= 260.0f, "Right panel width >= 260px");
            Check(centerW >= 520.0f, "Center viewport width >= 520px");
            Check(bottomH >= 150.0f, "Bottom panel height >= 150px");
            Check(centerH >= 360.0f, "Center viewport height >= 360px");

            // Render core chrome + console + modals headlessly and verify finite vertices
            palette.Open();
            shortcutHelp.Open();

            ImGui::NewFrame();
            const auto railRes = Kite::DrawActivityRail("##ContractRail", ImVec2(0.0f, kTabBarH + kToolbarH), dockH, railItems);
            Check(railRes.RailWidth == Kite::EditorTheme::ActivityRailW, "ActivityRail width matches token");

            ImGui::SetNextWindowPos(ImVec2(railW, 0.0f));
            ImGui::SetNextWindowSize(ImVec2(dockW, kToolbarH));
            if (ImGui::Begin("##ContractTopBar", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove)) {
                if (Kite::EditorWidgets::BeginWorkspaceBar("##ContractWSBar", 32.0f)) {
                    (void)Kite::EditorWidgets::CommandSearchTrigger("##ContractSearch", "Search commands...", "Ctrl+K", 200.0f);
                    ImGui::SameLine();
                    (void)Kite::EditorWidgets::SegmentedTextButton("##ContractSeg", nullptr, "Layout", false, "Layout Options", 64.0f, true);
                }
                Kite::EditorWidgets::EndWorkspaceBar();
            }
            ImGui::End();

            console.OnImGuiRender(nullptr);
            palette.RenderModal();
            shortcutHelp.RenderModal();
            ImGui::Render();

            Check(DrawDataHasFiniteVertices(ImGui::GetDrawData()), "ImGui draw data valid with finite vertices");
            palette.Close();
            shortcutHelp.Close();
        }
        std::printf("[OK] Layout contract verified: %s (Comfortable + Compact)\n", c.Label);
    }

    // Steady-state UI frame-time benchmark (1920x1080, 30 warmup + 300 timed frames)
    io.DisplaySize = ImVec2(1920.0f, 1080.0f);
    io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
    Kite::EditorTheme::ApplyObsidianTheme(ImGui::GetStyle(), 1.0f, Kite::EditorTheme::EditorDensity::Comfortable);

    auto renderSteadyFrame = [&] {
        ImGui::NewFrame();
        (void)Kite::DrawActivityRail("##BenchRail", ImVec2(0.0f, 72.0f), 984.0f, railItems);
        ImGui::SetNextWindowPos(ImVec2(Kite::EditorTheme::ActivityRailW, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(1876.0f, 42.0f));
        if (ImGui::Begin("##BenchTopBar", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove)) {
            if (Kite::EditorWidgets::BeginWorkspaceBar("##BenchWSBar", 32.0f)) {
                (void)Kite::EditorWidgets::CommandSearchTrigger("##BenchSearch", "Search commands...", "Ctrl+K", 200.0f);
                ImGui::SameLine();
                (void)Kite::EditorWidgets::SegmentedTextButton("##BenchSeg", nullptr, "Grid", true, "Grid", 52.0f, false);
            }
            Kite::EditorWidgets::EndWorkspaceBar();
        }
        ImGui::End();

        console.OnImGuiRender(nullptr);

        ImGui::SetNextWindowPos(ImVec2(1400.0f, 80.0f));
        ImGui::SetNextWindowSize(ImVec2(480.0f, 640.0f));
        if (ImGui::Begin("##BenchInspector", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove)) {
            if (Kite::EditorWidgets::BeginComponentCardSvg("BenchCard", "Transform", Kite::EditorIconId::Transform, true)) {
                if (Kite::EditorWidgets::BeginPropertyGrid("##BenchGrid", 0.38f)) {
                    Kite::EditorWidgets::PropertyRow("Status");
                    (void)Kite::EditorWidgets::DrawValidationBadge("##BenchBadge", Kite::EditorWidgets::ValidationSeverity::Success, "Ready");
                    Kite::EditorWidgets::EndPropertyGrid();
                }
                Kite::EditorWidgets::EndComponentCard();
            }
            (void)Kite::EditorWidgets::DrawEmptyStateWithAction(
                Kite::EditorIconId::Select, "Preview Ready", "No pending actions.", "Open");
        }
        ImGui::End();
        ImGui::Render();
    };

    for (int i = 0; i < 30; ++i) renderSteadyFrame();

    constexpr int kTimedFrames = 300;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kTimedFrames; ++i) renderSteadyFrame();
    const auto t1 = std::chrono::steady_clock::now();
    const double avgMs = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(kTimedFrames);
    std::printf("[INFO] Steady-state UI frame avg = %.4f ms (%d frames)\n", avgMs, kTimedFrames);
    Check(avgMs < 10.0, "Steady-state UI frame avg < 10.0 ms");

    ImGui::DestroyContext(ctx);
    if (g_Failures == 0) {
        std::printf("[PASS] KiteM56LayoutContractTests\n");
        return 0;
    }
    return 1;
}
