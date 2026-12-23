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

#include <Kite/AnimationStudioPanel.hpp>
#include <Kite/ConsolePanel.hpp>
#include <Kite/EditorActivityRail.hpp>
#include <Kite/EditorCommandPalette.hpp>
#include <Kite/EditorTheme.hpp>
#include <Kite/EditorWorkspaceState.hpp>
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

    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280.0f, 720.0f);
    io.DeltaTime = 1.0f / 60.0f;
    unsigned char* fontPixels = nullptr;
    int fontW = 0;
    int fontH = 0;
    io.Fonts->GetTexDataAsRGBA32(&fontPixels, &fontW, &fontH);
    io.Fonts->SetTexID(static_cast<ImTextureID>(1));
    Kite::EditorTheme::ApplyObsidianTheme(ImGui::GetStyle(), 1.0f);

    std::vector<Kite::ActivityRailItem> items;
    items.push_back({ "scene", "Scene", "Scene Workspace", "", Kite::EditorIconId::Select, "", true, false, false, false });
    items.push_back({ "material", "Material", "Material Graph Studio", "", Kite::EditorIconId::Material, "", false, false, false, false });
    items.push_back({ "animation", "Animation", "Animation Studio", "", Kite::EditorIconId::Animation, "", false, false, false, false });
    items.push_back({ "plugin:terrain", "Terrain", "Terrain Sculpt Mode (Play Disabled)", "", Kite::EditorIconId::Globe, "terrain", false, true, true, true });

    ImGui::NewFrame();
    const auto res = Kite::DrawActivityRail("##TestActivityRail", ImVec2(0.0f, 36.0f), 600.0f, items);
    ImGui::Render();

    Check(res.RailWidth == Kite::EditorTheme::ActivityRailW, "ActivityRail returns ActivityRailW");
    Check(res.ClickedId.empty(), "No spurious click on idle ActivityRail frame");
    Check(ImGui::GetDrawData() != nullptr && ImGui::GetDrawData()->Valid, "ImGui draw data valid for ActivityRail");

    // Empty item list should collapse rail width to 0
    ImGui::NewFrame();
    const auto emptyRes = Kite::DrawActivityRail("##EmptyRail", ImVec2(0.0f, 36.0f), 600.0f, {});
    ImGui::Render();
    Check(emptyRes.RailWidth == 0.0f, "Empty ActivityRail collapses to 0 width");

    // EditorWorkspaceState paths, clamping, and round-trip persistence
    {
        const std::filesystem::path fakeProj = std::filesystem::temp_directory_path() / "kite_m56_ws_test" / "Demo.kiteproj";
        const auto stateDir = Kite::ResolveProjectStateDirectory(fakeProj);
        const auto wsPath = Kite::ResolveProjectWorkspaceStatePath(fakeProj);
        const auto iniPath = Kite::ResolveProjectImGuiIniPath(fakeProj);
        Check(stateDir.filename() == ".kite", "State dir resolves to .kite");
        Check(wsPath.filename() == "workspace_state.ini", "Workspace state filename matches");
        Check(iniPath.filename() == "imgui_layout.ini", "ImGui layout filename matches");

        std::error_code ec;
        std::filesystem::remove_all(fakeProj.parent_path(), ec);

        Kite::EditorWorkspaceState out{};
        out.ActiveWorkspace = "animation";
        out.Density = Kite::EditorTheme::EditorDensity::Compact;
        out.ShowHierarchy = false;
        out.ShowInspector = true;
        out.ShowContentBrowser = false;
        out.ShowConsole = true;
        out.ShowViewportGrid = false;
        out.SplitterLeftRatio = 0.02f;   // should clamp to 0.10f
        out.SplitterRightRatio = 0.95f;  // should clamp to 0.50f
        out.SplitterBottomRatio = 0.31f;
        Check(Kite::SaveEditorWorkspaceState(wsPath, out), "SaveEditorWorkspaceState succeeded");

        Kite::EditorWorkspaceState in{};
        Check(Kite::LoadEditorWorkspaceState(wsPath, in), "LoadEditorWorkspaceState succeeded");
        Check(in.ActiveWorkspace == "animation", "ActiveWorkspace round-trips");
        Check(in.Density == Kite::EditorTheme::EditorDensity::Compact, "Density round-trips");
        Check(in.ShowHierarchy == false && in.ShowInspector == true && in.ShowContentBrowser == false && in.ShowConsole == true,
              "Panel visibility round-trips");
        Check(in.ShowViewportGrid == false, "ShowViewportGrid round-trips");
        Check(std::fabs(in.SplitterLeftRatio - 0.10f) < 1e-4f, "SplitterLeftRatio clamped to 0.10f");
        Check(std::fabs(in.SplitterRightRatio - 0.50f) < 1e-4f, "SplitterRightRatio clamped to 0.50f");
        Check(std::fabs(in.SplitterBottomRatio - 0.31f) < 1e-4f, "SplitterBottomRatio round-trips");

        std::filesystem::remove_all(fakeProj.parent_path(), ec);
    }

    // EditorCommandPalette fuzzy ranking, ExecuteById, disabled guard, and headless RenderModal
    {
        Kite::EditorCommandPalette palette;
        int executed = 0;
        int disabledExecuted = 0;
        std::vector<Kite::EditorCommandItem> cmds;
        cmds.push_back({ "file.save", "Save Scene", "File", "Ctrl+S", Kite::EditorIconId::Save, true, [&] { ++executed; } });
        cmds.push_back({ "file.save_as", "Save Scene As", "File", "Ctrl+Shift+S", Kite::EditorIconId::Save, true, [&] { ++executed; } });
        cmds.push_back({ "view.grid", "Toggle Reference Grid", "View", "", Kite::EditorIconId::Grid, true, [&] { ++executed; } });
        cmds.push_back({ "sim.stop", "Stop Simulation", "Simulation", "F7", Kite::EditorIconId::Stop, false, [&] { ++disabledExecuted; } });
        palette.SetCommands(cmds);

        const auto exact = palette.FilterCommands("Save Scene");
        Check(!exact.empty() && palette.GetCommands()[exact[0]].Id == "file.save", "Exact title ranks first in Command Palette");

        const auto fuzzy = palette.FilterCommands("trg");
        Check(!fuzzy.empty() && palette.GetCommands()[fuzzy[0]].Id == "view.grid", "Fuzzy subsequence ranks matching command");

        Check(!palette.ExecuteById("sim.stop") && disabledExecuted == 0, "Disabled command does not execute");
        Check(palette.ExecuteById("file.save") && executed == 1, "Enabled command executes via ExecuteById");

        palette.Open();
        Check(palette.IsOpen(), "CommandPalette opens cleanly");
        ImGui::NewFrame();
        palette.RenderModal();
        ImGui::Render();
        Check(ImGui::GetDrawData() != nullptr && ImGui::GetDrawData()->Valid, "ImGui draw data valid for CommandPalette modal");
        palette.Close();
        Check(!palette.IsOpen(), "CommandPalette closes cleanly");
    }

    // ConsolePanel headless smoke test (empty state + valid draw data)
    {
        Kite::ConsolePanel console;
        console.Clear();
        ImGui::NewFrame();
        console.OnImGuiRender(nullptr);
        ImGui::Render();
        Check(ImGui::GetDrawData() != nullptr && ImGui::GetDrawData()->Valid, "ImGui draw data valid for ConsolePanel empty state");
    }

    // AnimationStudioPanel shell toggles & Clip timeline track state (pure CPU, no RHI init)
    {
        Kite::AnimationStudioPanel studio;
        Check(studio.IsClipBottomDrawerVisible(), "Clip bottom drawer visible by default");
        Check(studio.IsStudioInspectorPaneVisible(), "Studio inspector pane visible by default");
        studio.SetShowClipBottomDrawer(false);
        studio.SetShowStudioInspectorPane(false);
        Check(!studio.IsClipBottomDrawerVisible(), "Clip bottom drawer toggles off");
        Check(!studio.IsStudioInspectorPaneVisible(), "Studio inspector pane toggles off");

        studio.SetTimelineShowBones(false);
        studio.SetTimelineShowCurves(false);
        studio.SetTimelineShowEvents(false);
        studio.SetTimelineShowMarkers(false);
        studio.SetTimelineShowMotionWarp(false);
        Check(!studio.GetTimelineShowBones() && !studio.GetTimelineShowCurves() &&
              !studio.GetTimelineShowEvents() && !studio.GetTimelineShowMarkers() &&
              !studio.GetTimelineShowMotionWarp(), "Timeline filter setters update state");
        studio.SetTimelineShowBones(true);
        Check(studio.GetTimelineShowBones(), "Timeline Bones filter toggles back on");

        studio.ToggleTrackPinned("Hips");
        studio.ToggleTrackMuted("Spine");
        studio.ToggleTrackLocked("Head");
        studio.SetIsolatedTrack("LeftArm");
        Check(studio.IsTrackPinned("Hips"), "Track pin toggles on");
        Check(studio.IsTrackMuted("Spine"), "Track mute toggles on");
        Check(studio.IsTrackLocked("Head"), "Track lock toggles on");
        Check(studio.GetIsolatedTrack() == "LeftArm", "Isolated track sets cleanly");
        studio.ToggleTrackPinned("Hips");
        studio.ToggleTrackMuted("Spine");
        studio.ToggleTrackLocked("Head");
        studio.ClearIsolatedTrack();
        Check(!studio.IsTrackPinned("Hips") && !studio.IsTrackMuted("Spine") &&
              !studio.IsTrackLocked("Head") && studio.GetIsolatedTrack().empty(),
              "Track pin/mute/lock/isolate clear cleanly");
    }

    ImGui::DestroyContext(ctx);
    if (g_Failures == 0) {
        std::printf("[PASS] KiteM56WorkspaceChromeTests\n");
        return 0;
    }
    return 1;
}
