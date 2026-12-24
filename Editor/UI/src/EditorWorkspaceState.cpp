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

#include <Kite/EditorWorkspaceState.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace Kite {

    namespace {
        std::string Trim(const std::string& s) {
            size_t b = 0;
            while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
            size_t e = s.size();
            while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
            return s.substr(b, e - b);
        }

        bool ParseBool(const std::string& v, bool fallback) {
            if (v == "1" || v == "true" || v == "TRUE" || v == "True") return true;
            if (v == "0" || v == "false" || v == "FALSE" || v == "False") return false;
            return fallback;
        }

        float ParseFloat(const std::string& v, float fallback) {
            char* end = nullptr;
            const float out = std::strtof(v.c_str(), &end);
            return (end && end != v.c_str()) ? out : fallback;
        }
    } // namespace

    std::filesystem::path ResolveProjectStateDirectory(const std::filesystem::path& projectPath) {
        if (projectPath.empty()) return {};
        return projectPath.parent_path() / ".kite";
    }

    std::filesystem::path ResolveProjectWorkspaceStatePath(const std::filesystem::path& projectPath) {
        const auto dir = ResolveProjectStateDirectory(projectPath);
        if (dir.empty()) return {};
        return dir / "workspace_state.ini";
    }

    std::filesystem::path ResolveProjectImGuiIniPath(const std::filesystem::path& projectPath) {
        const auto dir = ResolveProjectStateDirectory(projectPath);
        if (dir.empty()) return {};
        return dir / "imgui_layout.ini";
    }

    void ClampEditorWorkspaceRatios(EditorWorkspaceState& state) {
        state.SplitterLeftRatio = std::clamp(state.SplitterLeftRatio, 0.10f, 0.50f);
        state.SplitterRightRatio = std::clamp(state.SplitterRightRatio, 0.10f, 0.50f);
        state.SplitterBottomRatio = std::clamp(state.SplitterBottomRatio, 0.10f, 0.50f);
    }

    bool LoadEditorWorkspaceState(const std::filesystem::path& path, EditorWorkspaceState& outState) {
        std::ifstream in(path);
        if (!in.is_open()) return false;

        EditorWorkspaceState loaded = outState;
        std::string line;
        while (std::getline(in, line)) {
            const std::string trimmed = Trim(line);
            if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';' || trimmed[0] == '[') {
                continue;
            }
            const size_t eq = trimmed.find('=');
            if (eq == std::string::npos) continue;
            const std::string key = Trim(trimmed.substr(0, eq));
            const std::string val = Trim(trimmed.substr(eq + 1));

            if (key == "ActiveWorkspace") loaded.ActiveWorkspace = val.empty() ? "scene" : val;
            else if (key == "Density") {
                loaded.Density = (val == "compact" || val == "Compact" || val == "0")
                    ? EditorTheme::EditorDensity::Compact
                    : EditorTheme::EditorDensity::Comfortable;
            }
            else if (key == "ShowHierarchy") loaded.ShowHierarchy = ParseBool(val, loaded.ShowHierarchy);
            else if (key == "ShowInspector") loaded.ShowInspector = ParseBool(val, loaded.ShowInspector);
            else if (key == "ShowContentBrowser") loaded.ShowContentBrowser = ParseBool(val, loaded.ShowContentBrowser);
            else if (key == "ShowConsole") loaded.ShowConsole = ParseBool(val, loaded.ShowConsole);
            else if (key == "ShowUIPalette") loaded.ShowUIPalette = ParseBool(val, loaded.ShowUIPalette);
            else if (key == "ShowPrefabStudio") loaded.ShowPrefabStudio = ParseBool(val, loaded.ShowPrefabStudio);
            else if (key == "ShowPluginsPanel") loaded.ShowPluginsPanel = ParseBool(val, loaded.ShowPluginsPanel);
            else if (key == "ShowFpsOverlay") loaded.ShowFpsOverlay = ParseBool(val, loaded.ShowFpsOverlay);
            else if (key == "ShowWorldPartition") loaded.ShowWorldPartition = ParseBool(val, loaded.ShowWorldPartition);
            else if (key == "ShowTelemetry") loaded.ShowTelemetry = ParseBool(val, loaded.ShowTelemetry);
            else if (key == "ShowNavMeshBaker") loaded.ShowNavMeshBaker = ParseBool(val, loaded.ShowNavMeshBaker);
            else if (key == "ShowAudioMixer") loaded.ShowAudioMixer = ParseBool(val, loaded.ShowAudioMixer);
            else if (key == "ShowViewportGrid") loaded.ShowViewportGrid = ParseBool(val, loaded.ShowViewportGrid);
            else if (key == "SplitterLeftRatio") loaded.SplitterLeftRatio = ParseFloat(val, loaded.SplitterLeftRatio);
            else if (key == "SplitterRightRatio") loaded.SplitterRightRatio = ParseFloat(val, loaded.SplitterRightRatio);
            else if (key == "SplitterBottomRatio") loaded.SplitterBottomRatio = ParseFloat(val, loaded.SplitterBottomRatio);
        }

        ClampEditorWorkspaceRatios(loaded);
        outState = std::move(loaded);
        return true;
    }

    bool SaveEditorWorkspaceState(const std::filesystem::path& path, const EditorWorkspaceState& state) {
        if (path.empty()) return false;
        std::error_code ec;
        if (!path.parent_path().empty()) {
            std::filesystem::create_directories(path.parent_path(), ec);
        }

        EditorWorkspaceState clamped = state;
        ClampEditorWorkspaceRatios(clamped);

        std::ofstream out(path, std::ios::trunc);
        if (!out.is_open()) return false;

        out << "[Workspace]\n";
        out << "ActiveWorkspace=" << (clamped.ActiveWorkspace.empty() ? "scene" : clamped.ActiveWorkspace) << "\n";
        out << "Density=" << (clamped.Density == EditorTheme::EditorDensity::Compact ? "compact" : "comfortable") << "\n";
        out << "ShowHierarchy=" << (clamped.ShowHierarchy ? 1 : 0) << "\n";
        out << "ShowInspector=" << (clamped.ShowInspector ? 1 : 0) << "\n";
        out << "ShowContentBrowser=" << (clamped.ShowContentBrowser ? 1 : 0) << "\n";
        out << "ShowConsole=" << (clamped.ShowConsole ? 1 : 0) << "\n";
        out << "ShowUIPalette=" << (clamped.ShowUIPalette ? 1 : 0) << "\n";
        out << "ShowPrefabStudio=" << (clamped.ShowPrefabStudio ? 1 : 0) << "\n";
        out << "ShowPluginsPanel=" << (clamped.ShowPluginsPanel ? 1 : 0) << "\n";
        out << "ShowFpsOverlay=" << (clamped.ShowFpsOverlay ? 1 : 0) << "\n";
        out << "ShowWorldPartition=" << (clamped.ShowWorldPartition ? 1 : 0) << "\n";
        out << "ShowTelemetry=" << (clamped.ShowTelemetry ? 1 : 0) << "\n";
        out << "ShowNavMeshBaker=" << (clamped.ShowNavMeshBaker ? 1 : 0) << "\n";
        out << "ShowAudioMixer=" << (clamped.ShowAudioMixer ? 1 : 0) << "\n";
        out << "ShowViewportGrid=" << (clamped.ShowViewportGrid ? 1 : 0) << "\n";
        out << "SplitterLeftRatio=" << clamped.SplitterLeftRatio << "\n";
        out << "SplitterRightRatio=" << clamped.SplitterRightRatio << "\n";
        out << "SplitterBottomRatio=" << clamped.SplitterBottomRatio << "\n";
        return out.good();
    }

} // namespace Kite
