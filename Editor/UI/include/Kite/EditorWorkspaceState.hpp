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

#include <Kite/EditorTheme.hpp>
#include <filesystem>
#include <string>

namespace Kite {

    /**
     * @brief Per-project editor workspace state persisted under <ProjectDir>/.kite/workspace_state.ini.
     */
    struct EditorWorkspaceState {
        std::string ActiveWorkspace = "scene";
        EditorTheme::EditorDensity Density = EditorTheme::EditorDensity::Comfortable;

        bool ShowHierarchy = true;
        bool ShowInspector = true;
        bool ShowContentBrowser = true;
        bool ShowConsole = true;
        bool ShowUIPalette = false;
        bool ShowPrefabStudio = false;
        bool ShowPluginsPanel = false;
        bool ShowFpsOverlay = true;
        bool ShowWorldPartition = false;
        bool ShowTelemetry = false;
        bool ShowNavMeshBaker = false;
        bool ShowAudioMixer = false;
        bool ShowViewportGrid = true;

        float SplitterLeftRatio = 0.20f;
        float SplitterRightRatio = 0.28f;
        float SplitterBottomRatio = 0.28f;
    };

    std::filesystem::path ResolveProjectStateDirectory(const std::filesystem::path& projectPath);
    std::filesystem::path ResolveProjectWorkspaceStatePath(const std::filesystem::path& projectPath);
    std::filesystem::path ResolveProjectImGuiIniPath(const std::filesystem::path& projectPath);

    void ClampEditorWorkspaceRatios(EditorWorkspaceState& state);
    bool LoadEditorWorkspaceState(const std::filesystem::path& path, EditorWorkspaceState& outState);
    bool SaveEditorWorkspaceState(const std::filesystem::path& path, const EditorWorkspaceState& state);

} // namespace Kite
