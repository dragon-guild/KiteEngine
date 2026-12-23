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

#include <Kite/PluginServices.hpp>
#include <imgui.h>
#include <cstdint>
#include <string>
#include <unordered_set>

namespace Kite {

class PluginPanelHost final {
public:
    void RenderUtilityPanels(PluginServiceSession& services,
                             ImGuiID rightDockId,
                             ImGuiID bottomDockId,
                             std::uint64_t sceneId,
                             std::uint64_t selectedUUID,
                             bool isPlayMode);

    void DrawWindowMenuItems(PluginServiceSession& services,
                             std::uint64_t sceneId,
                             std::uint64_t selectedUUID,
                             bool isPlayMode);

    void ResetDockCache() { m_DockedOnce.clear(); }

private:
    std::unordered_set<std::string> m_DockedOnce;
};

} // namespace Kite
