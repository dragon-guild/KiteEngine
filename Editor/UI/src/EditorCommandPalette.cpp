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

#include <Kite/EditorCommandPalette.hpp>
#include <Kite/EditorTheme.hpp>
#include <Kite/EditorWidgets.hpp>
#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace Kite {

    namespace {
        std::string ToLowerStr(std::string_view sv) {
            std::string out(sv);
            std::transform(out.begin(), out.end(), out.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return out;
        }

        int ScoreMatch(const EditorCommandItem& item, const std::string& qLower) {
            if (qLower.empty()) {
                return item.Enabled ? 10 : 1;
            }
            const std::string titleLower = ToLowerStr(item.Title);
            const std::string catLower = ToLowerStr(item.Category);
            const std::string idLower = ToLowerStr(item.Id);

            if (titleLower == qLower) return 1000;
            if (titleLower.rfind(qLower, 0) == 0) return 800;
            if (const size_t pos = titleLower.find(qLower); pos != std::string::npos) {
                return 600 - static_cast<int>(std::min<size_t>(pos, 200));
            }
            if (catLower.find(qLower) != std::string::npos || idLower.find(qLower) != std::string::npos) {
                return 400;
            }

            // Fuzzy subsequence match across title
            size_t qi = 0;
            int streak = 0;
            int score = 0;
            for (size_t ti = 0; ti < titleLower.size() && qi < qLower.size(); ++ti) {
                if (titleLower[ti] == qLower[qi]) {
                    ++qi;
                    ++streak;
                    score += 10 + streak * 5;
                } else {
                    streak = 0;
                }
            }
            if (qi == qLower.size()) {
                return 100 + score;
            }
            return -1;
        }
    } // namespace

    void EditorCommandPalette::Open() {
        m_Open = true;
        m_RequestOpenPopup = true;
        m_FocusSearch = true;
        m_SelectedIndex = 0;
        m_SearchBuf[0] = '\0';
    }

    void EditorCommandPalette::Close() {
        m_Open = false;
        m_RequestOpenPopup = false;
        m_FocusSearch = false;
    }

    void EditorCommandPalette::SetCommands(std::vector<EditorCommandItem> commands) {
        m_Commands = std::move(commands);
        m_SelectedIndex = 0;
    }

    std::vector<size_t> EditorCommandPalette::FilterCommands(std::string_view query) const {
        const std::string qLower = ToLowerStr(query);
        struct ScoredIdx {
            size_t Index = 0;
            int Score = 0;
        };
        std::vector<ScoredIdx> scored;
        scored.reserve(m_Commands.size());

        for (size_t i = 0; i < m_Commands.size(); ++i) {
            const int s = ScoreMatch(m_Commands[i], qLower);
            if (s >= 0) {
                scored.push_back({ i, s + (m_Commands[i].Enabled ? 1 : 0) });
            }
        }

        std::stable_sort(scored.begin(), scored.end(), [this](const ScoredIdx& a, const ScoredIdx& b) {
            if (a.Score != b.Score) return a.Score > b.Score;
            return m_Commands[a.Index].Title < m_Commands[b.Index].Title;
        });

        std::vector<size_t> result;
        result.reserve(scored.size());
        for (const auto& s : scored) {
            result.push_back(s.Index);
        }
        return result;
    }

    bool EditorCommandPalette::ExecuteById(std::string_view id) {
        for (const auto& cmd : m_Commands) {
            if (cmd.Id == id) {
                if (!cmd.Enabled || !cmd.Action) return false;
                cmd.Action();
                Close();
                return true;
            }
        }
        return false;
    }

    void EditorCommandPalette::RenderModal() {
        if (!m_Open) return;

        constexpr const char* kPopupId = "##KiteCommandPaletteModal";
        if (m_RequestOpenPopup) {
            ImGui::OpenPopup(kPopupId);
            m_RequestOpenPopup = false;
        }

        if (const ImGuiViewport* vp = ImGui::GetMainViewport()) {
            const float modalW = std::min(580.0f, std::max(320.0f, vp->WorkSize.x * 0.55f));
            const float modalH = std::min(420.0f, std::max(240.0f, vp->WorkSize.y * 0.62f));
            ImGui::SetNextWindowSize(ImVec2(modalW, modalH), ImGuiCond_Always);
            ImGui::SetNextWindowPos(
                ImVec2(vp->WorkPos.x + (vp->WorkSize.x - modalW) * 0.5f,
                       vp->WorkPos.y + std::max(48.0f, vp->WorkSize.y * 0.14f)),
                ImGuiCond_Always);
        }

        ImGui::PushStyleColor(ImGuiCol_PopupBg, EditorTheme::BgElevated);
        ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::BorderStrong);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(EditorTheme::SpaceLg, EditorTheme::SpaceLg));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, EditorTheme::RoundingLg);

        if (ImGui::BeginPopupModal(kPopupId, nullptr,
                                   ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            if (m_FocusSearch) {
                ImGui::SetKeyboardFocusHere();
                m_FocusSearch = false;
            }
            const bool queryChanged = EditorWidgets::SearchInput(
                "##PaletteSearch", m_SearchBuf.data(), m_SearchBuf.size(), "Type a command or entity name...", -1.0f);
            if (queryChanged) {
                m_SelectedIndex = 0;
            }

            const std::vector<size_t> filtered = FilterCommands(m_SearchBuf.data());
            if (!filtered.empty()) {
                m_SelectedIndex = std::clamp(m_SelectedIndex, 0, static_cast<int>(filtered.size()) - 1);
            } else {
                m_SelectedIndex = 0;
            }

            if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                ImGui::CloseCurrentPopup();
                Close();
            } else if (!filtered.empty()) {
                if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) {
                    m_SelectedIndex = (m_SelectedIndex + 1) % static_cast<int>(filtered.size());
                } else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) {
                    m_SelectedIndex = (m_SelectedIndex + static_cast<int>(filtered.size()) - 1) % static_cast<int>(filtered.size());
                } else if (ImGui::IsKeyPressed(ImGuiKey_Enter)) {
                    const auto& chosen = m_Commands[filtered[static_cast<size_t>(m_SelectedIndex)]];
                    if (chosen.Enabled && chosen.Action) {
                        ImGui::CloseCurrentPopup();
                        chosen.Action();
                        Close();
                    }
                }
            }

            ImGui::Dummy(ImVec2(0.0f, EditorTheme::SpaceSm));
            if (ImGui::BeginChild("##PaletteResults", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None)) {
                if (filtered.empty()) {
                    EditorWidgets::DrawEmptyState(EditorIconId::Search, "No Matching Commands", "Try a different search keyword.");
                } else {
                    for (size_t row = 0; row < filtered.size(); ++row) {
                        const auto& cmd = m_Commands[filtered[row]];
                        const bool isSelected = (static_cast<int>(row) == m_SelectedIndex);
                        ImGui::PushID(cmd.Id.c_str());
                        if (!cmd.Enabled) ImGui::BeginDisabled(true);

                        const ImVec2 rowMin = ImGui::GetCursorScreenPos();
                        const float rowW = std::max(100.0f, ImGui::GetContentRegionAvail().x);
                        constexpr float rowH = 30.0f;
                        const ImVec2 rowMax(rowMin.x + rowW, rowMin.y + rowH);

                        const bool clicked = ImGui::InvisibleButton("##cmd_row", ImVec2(rowW, rowH));
                        const bool hovered = ImGui::IsItemHovered();
                        if (hovered) {
                            m_SelectedIndex = static_cast<int>(row);
                        }

                        ImDrawList* dl = ImGui::GetWindowDrawList();
                        if (isSelected || hovered) {
                            const ImVec4 bg = isSelected ? EditorTheme::AccentPrimarySoft : EditorTheme::BgHover;
                            const ImVec4 border = isSelected ? EditorTheme::WithAlpha(EditorTheme::AccentPrimary, 0.55f) : EditorTheme::BorderSubtle;
                            EditorWidgets::DrawElevatedSurface(dl, rowMin, rowMax, bg, EditorTheme::RoundingMd, false, false, &border);
                        }

                        const float midY = (rowMin.y + rowMax.y) * 0.5f;
                        const float iconSz = EditorTheme::IconInline;
                        const EditorIconState state = !cmd.Enabled ? EditorIconState::Disabled
                            : (isSelected ? EditorIconState::Active : EditorIconState::Normal);
                        EditorIconAtlas::Get().Draw(dl, ImVec2(rowMin.x + 8.0f, midY - iconSz * 0.5f),
                                                    iconSz, cmd.Icon, EditorTheme::ToU32(GetEditorIconTint(cmd.Icon, state)));

                        float curX = rowMin.x + 8.0f + iconSz + 8.0f;
                        const ImVec2 titleSz = ImGui::CalcTextSize(cmd.Title.c_str());
                        dl->AddText(ImVec2(curX, midY - titleSz.y * 0.5f),
                                    EditorTheme::ToU32(cmd.Enabled ? EditorTheme::TextPrimary : EditorTheme::TextDisabled),
                                    cmd.Title.c_str());

                        float rightX = rowMax.x - 8.0f;
                        if (!cmd.Shortcut.empty()) {
                            const ImVec2 sSz = ImGui::CalcTextSize(cmd.Shortcut.c_str());
                            rightX -= sSz.x + 8.0f;
                            dl->AddRectFilled(ImVec2(rightX, midY - sSz.y * 0.5f - 2.0f),
                                              ImVec2(rightX + sSz.x + 8.0f, midY + sSz.y * 0.5f + 2.0f),
                                              EditorTheme::ToU32(EditorTheme::BgInput), EditorTheme::RoundingXs);
                            dl->AddText(ImVec2(rightX + 4.0f, midY - sSz.y * 0.5f),
                                        EditorTheme::ToU32(EditorTheme::TextSecondary), cmd.Shortcut.c_str());
                            rightX -= 6.0f;
                        }
                        if (!cmd.Category.empty()) {
                            const ImVec2 cSz = ImGui::CalcTextSize(cmd.Category.c_str());
                            rightX -= cSz.x + 4.0f;
                            dl->AddText(ImVec2(rightX, midY - cSz.y * 0.5f),
                                        EditorTheme::ToU32(EditorTheme::TextMuted), cmd.Category.c_str());
                        }

                        if (!cmd.Enabled) ImGui::EndDisabled();
                        if (clicked && cmd.Enabled && cmd.Action) {
                            ImGui::CloseCurrentPopup();
                            cmd.Action();
                            Close();
                        }
                        ImGui::PopID();
                    }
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
