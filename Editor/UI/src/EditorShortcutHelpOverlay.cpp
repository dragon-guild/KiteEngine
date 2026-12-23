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

#include <Kite/EditorShortcutHelpOverlay.hpp>
#include <Kite/EditorTheme.hpp>
#include <Kite/EditorWidgets.hpp>
#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace Kite {

    namespace {
        bool ContainsCaseInsensitive(std::string_view haystack, std::string_view needle) {
            if (needle.empty()) return true;
            auto it = std::search(
                haystack.begin(), haystack.end(),
                needle.begin(), needle.end(),
                [](char a, char b) {
                    return std::tolower(static_cast<unsigned char>(a)) ==
                           std::tolower(static_cast<unsigned char>(b));
                });
            return it != haystack.end();
        }
    } // namespace

    EditorShortcutHelpOverlay::EditorShortcutHelpOverlay() {
        m_Shortcuts = {
            // Global & Navigation
            { "Global & Navigation", "Open Command Palette",         "Ctrl+K" },
            { "Global & Navigation", "Keyboard Shortcuts Reference", "Ctrl+/" },
            { "Global & Navigation", "Maximize / Restore Window",    "F11" },

            // File & Scene
            { "File & Scene", "New Scene",      "Ctrl+N" },
            { "File & Scene", "Open Scene",     "Ctrl+O" },
            { "File & Scene", "Open Project",   "Ctrl+Shift+O" },
            { "File & Scene", "Save Scene",     "Ctrl+S" },
            { "File & Scene", "Save Scene As",  "Ctrl+Shift+S" },
            { "File & Scene", "Undo",           "Ctrl+Z" },
            { "File & Scene", "Redo",           "Ctrl+Y / Ctrl+Shift+Z" },

            // Viewport & Gizmos
            { "Viewport & Gizmos", "Select Tool",                 "Q" },
            { "Viewport & Gizmos", "Move Gizmo",                  "W" },
            { "Viewport & Gizmos", "Rotate Gizmo",                "E" },
            { "Viewport & Gizmos", "Scale Gizmo",                 "R" },
            { "Viewport & Gizmos", "Frame Selected Entity",       "F" },
            { "Viewport & Gizmos", "Free-Fly Camera Navigation",  "RMB + WASD" },
            { "Viewport & Gizmos", "Toggle Game / Free-Fly Cam",  "F2" },
            { "Viewport & Gizmos", "Toggle Physics Debug",        "F1" },

            // Simulation & Build
            { "Simulation & Build", "Play Simulation",                "F5" },
            { "Simulation & Build", "Pause / Resume Simulation",      "F6" },
            { "Simulation & Build", "Stop Simulation",                "F7 / Esc" },
            { "Simulation & Build", "Step Single Frame (Paused)",     "O" },
            { "Simulation & Build", "Compile C++ Scripts & Reload",   "F9 / Ctrl+B" },

            // Hierarchy & Animation Studio
            { "Hierarchy & Animation Studio", "Duplicate Selected Entity", "Ctrl+D" },
            { "Hierarchy & Animation Studio", "Delete Selected Entity",    "Delete" },
            { "Hierarchy & Animation Studio", "Animation Play / Pause",    "Space" },
            { "Hierarchy & Animation Studio", "Copy Keyframes",            "Ctrl+C" },
            { "Hierarchy & Animation Studio", "Paste Keyframes",           "Ctrl+V" }
        };
    }

    void EditorShortcutHelpOverlay::Open() {
        m_Open = true;
        m_RequestOpenPopup = true;
        m_FocusSearch = true;
        m_SearchBuf[0] = '\0';
    }

    void EditorShortcutHelpOverlay::Close() {
        m_Open = false;
        m_RequestOpenPopup = false;
        m_FocusSearch = false;
    }

    void EditorShortcutHelpOverlay::Toggle() {
        if (m_Open) Close();
        else Open();
    }

    void EditorShortcutHelpOverlay::RenderModal() {
        if (!m_Open) return;

        constexpr const char* kPopupId = "##KiteShortcutHelpModal";
        if (m_RequestOpenPopup) {
            ImGui::OpenPopup(kPopupId);
            m_RequestOpenPopup = false;
        }

        if (const ImGuiViewport* vp = ImGui::GetMainViewport()) {
            const float modalW = std::min(620.0f, std::max(360.0f, vp->WorkSize.x * 0.60f));
            const float modalH = std::min(520.0f, std::max(280.0f, vp->WorkSize.y * 0.72f));
            ImGui::SetNextWindowSize(ImVec2(modalW, modalH), ImGuiCond_Always);
            ImGui::SetNextWindowPos(
                ImVec2(vp->WorkPos.x + (vp->WorkSize.x - modalW) * 0.5f,
                       vp->WorkPos.y + (vp->WorkSize.y - modalH) * 0.5f),
                ImGuiCond_Always);
        }

        ImGui::PushStyleColor(ImGuiCol_PopupBg, EditorTheme::BgElevated);
        ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::BorderStrong);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(EditorTheme::SpaceLg, EditorTheme::SpaceLg));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, EditorTheme::RoundingLg);

        if (ImGui::BeginPopupModal(kPopupId, nullptr,
                                   ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 headerMin = ImGui::GetCursorScreenPos();
            const float iconSz = EditorTheme::IconToolbar;
            EditorIconAtlas::Get().Draw(dl, ImVec2(headerMin.x, headerMin.y + 3.0f),
                                        iconSz, EditorIconId::Info, EditorTheme::ToU32(EditorTheme::AccentPrimary));
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + iconSz + 8.0f);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(EditorTheme::TextPrimary, "Keyboard Shortcuts");

            const float closeX = std::max(ImGui::GetCursorPosX() + 12.0f, ImGui::GetWindowContentRegionMax().x - 62.0f);
            ImGui::SameLine(closeX);
            if (EditorWidgets::SegmentedTextButton("##CloseShortcutsBtn", nullptr, "Close", false,
                                                   "Close Shortcuts Reference (Esc)", 60.0f, false, false)) {
                ImGui::CloseCurrentPopup();
                Close();
            }

            if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                ImGui::CloseCurrentPopup();
                Close();
            }

            ImGui::Dummy(ImVec2(0.0f, EditorTheme::SpaceXs));
            if (m_FocusSearch) {
                ImGui::SetKeyboardFocusHere();
                m_FocusSearch = false;
            }
            EditorWidgets::SearchInput("##ShortcutFilter", m_SearchBuf.data(), m_SearchBuf.size(),
                                       "Filter shortcuts by action, key, or category...", -1.0f);
            ImGui::Dummy(ImVec2(0.0f, EditorTheme::SpaceSm));

            const std::string_view query(m_SearchBuf.data());
            if (ImGui::BeginChild("##ShortcutListChild", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None)) {
                std::string currentCategory;
                size_t matchCount = 0;

                for (const auto& entry : m_Shortcuts) {
                    const bool match = ContainsCaseInsensitive(entry.Action, query) ||
                                       ContainsCaseInsensitive(entry.Keys, query) ||
                                       ContainsCaseInsensitive(entry.Category, query);
                    if (!match) continue;
                    ++matchCount;

                    if (entry.Category != currentCategory) {
                        if (!currentCategory.empty()) {
                            ImGui::Dummy(ImVec2(0.0f, EditorTheme::SpaceSm));
                        }
                        currentCategory = entry.Category;
                        ImGui::TextColored(EditorTheme::AccentPrimaryHover, "%s", currentCategory.c_str());
                        ImGui::Separator();
                        ImGui::Dummy(ImVec2(0.0f, 2.0f));
                    }

                    const ImVec2 rowMin = ImGui::GetCursorScreenPos();
                    const float rowW = std::max(120.0f, ImGui::GetContentRegionAvail().x);
                    constexpr float rowH = 24.0f;
                    const float midY = rowMin.y + rowH * 0.5f;

                    const ImVec2 actSz = ImGui::CalcTextSize(entry.Action.c_str());
                    dl = ImGui::GetWindowDrawList();
                    dl->AddText(ImVec2(rowMin.x + 6.0f, midY - actSz.y * 0.5f),
                                EditorTheme::ToU32(EditorTheme::TextPrimary), entry.Action.c_str());

                    const ImVec2 keySz = ImGui::CalcTextSize(entry.Keys.c_str());
                    const float pillW = keySz.x + 12.0f;
                    const float pillX = rowMin.x + rowW - pillW - 4.0f;
                    const ImVec2 pMin(pillX, midY - keySz.y * 0.5f - 2.0f);
                    const ImVec2 pMax(pillX + pillW, midY + keySz.y * 0.5f + 2.0f);
                    dl->AddRectFilled(pMin, pMax, EditorTheme::ToU32(EditorTheme::BgInput), EditorTheme::RoundingXs);
                    dl->AddRect(pMin, pMax, EditorTheme::ToU32(EditorTheme::BorderSubtle), EditorTheme::RoundingXs);
                    dl->AddText(ImVec2(pillX + 6.0f, midY - keySz.y * 0.5f),
                                EditorTheme::ToU32(EditorTheme::TextSecondary), entry.Keys.c_str());

                    ImGui::Dummy(ImVec2(rowW, rowH));
                }

                if (matchCount == 0) {
                    EditorWidgets::DrawEmptyState(EditorIconId::Search, "No Matching Shortcuts",
                                                  "Try searching by action name or key combination.");
                }
            }
            ImGui::EndChild();
            ImGui::EndPopup();
        } else {
            Close();
        }

        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
    }

} // namespace Kite
