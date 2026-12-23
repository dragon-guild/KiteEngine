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
#include <array>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    struct EditorCommandItem {
        std::string Id;
        std::string Title;
        std::string Category;
        std::string Shortcut;
        EditorIconId Icon = EditorIconId::Search;
        bool Enabled = true;
        std::function<void()> Action;
    };

    /**
     * @brief Ctrl+K Command Palette with fuzzy search ranking, keyboard navigation,
     *        category badges, shortcut hints, and Matte Graphite presentation.
     */
    class EditorCommandPalette {
    public:
        void Open();
        void Close();
        bool IsOpen() const { return m_Open; }

        void SetCommands(std::vector<EditorCommandItem> commands);
        const std::vector<EditorCommandItem>& GetCommands() const { return m_Commands; }

        std::vector<size_t> FilterCommands(std::string_view query) const;
        bool ExecuteById(std::string_view id);

        void RenderModal();

    private:
        bool m_Open = false;
        bool m_RequestOpenPopup = false;
        bool m_FocusSearch = false;
        int m_SelectedIndex = 0;
        std::array<char, 256> m_SearchBuf{};
        std::vector<EditorCommandItem> m_Commands;
    };

} // namespace Kite
