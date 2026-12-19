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
