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
