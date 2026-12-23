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

#include <imgui.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Kite {

struct ToolPopoverHostState {
    std::string ActivePopoverId;
    ImVec2 AnchorPos{0.0f, 0.0f};
    bool HasAnchor = false;
    bool JustOpened = false;
    bool ActivePushedStyle = false;
};

struct CompatibleAssetEntry {
    std::string RelativeVfsPath;
    std::string Filename;
    std::string FolderLabel;
    std::string KindTag;
};

struct AssetPickerPopupState {
    ImGuiID ActiveWidgetId = 0u;
    bool FocusSearch = false;
    char SearchBuf[128]{};
    char ManualBuf[512]{};
    std::vector<CompatibleAssetEntry> Entries;
};

bool MatchesAssetExtensionFilter(const std::filesystem::path& path, const char* extensionFilter);

void HandleOpenToolPopover(ToolPopoverHostState& state,
                           const ImVec2& anchor,
                           bool hasAnchor,
                           const char* id);

bool HandleBeginToolPopover(ToolPopoverHostState& state, const char* id);

void HandleEndToolPopover(ToolPopoverHostState& state);

bool DrawHostAssetDropPicker(AssetPickerPopupState& pickerState,
                             const char* label,
                             char* pathBuffer,
                             std::uint32_t bufferBytes,
                             const char* extensionFilter);

} // namespace Kite
