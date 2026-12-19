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
