#pragma once

#include <Kite/EditorIconAtlas.hpp>
#include <imgui.h>
#include <string>
#include <vector>

namespace Kite {

    struct ActivityRailItem {
        std::string Id;
        std::string Label;
        std::string Tooltip;
        std::string Shortcut;
        EditorIconId CoreIcon = EditorIconId::Plugins;
        std::string DynamicIconName;
        bool Active = false;
        bool Disabled = false;
        bool IsPlugin = false;
        bool SeparatorBefore = false;
    };

    struct ActivityRailResult {
        std::string ClickedId;
        float RailWidth = 0.0f;
    };

    /**
     * @brief Renders the fixed left-edge Editor Activity Rail unifying core domains
     *        and plugin ViewportMode entries under one visual interaction language.
     */
    ActivityRailResult DrawActivityRail(const char* windowId,
                                        const ImVec2& pos,
                                        float height,
                                        const std::vector<ActivityRailItem>& items);

} // namespace Kite
