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

#include <array>
#include <string>
#include <vector>

namespace Kite {

    struct EditorShortcutEntry {
        std::string Category;
        std::string Action;
        std::string Keys;
    };

    /**
     * @brief Searchable keyboard shortcut reference modal (Ctrl+/ or View menu)
     *        styled with Matte Graphite EditorTheme tokens.
     */
    class EditorShortcutHelpOverlay {
    public:
        EditorShortcutHelpOverlay();

        void Open();
        void Close();
        void Toggle();
        bool IsOpen() const noexcept { return m_Open; }

        const std::vector<EditorShortcutEntry>& GetShortcuts() const noexcept { return m_Shortcuts; }

        void RenderModal();

    private:
        bool m_Open = false;
        bool m_RequestOpenPopup = false;
        bool m_FocusSearch = false;
        std::array<char, 128> m_SearchBuf{};
        std::vector<EditorShortcutEntry> m_Shortcuts;
    };

} // namespace Kite
