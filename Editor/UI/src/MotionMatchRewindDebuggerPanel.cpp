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

#include <Kite/MotionMatchRewindDebuggerPanel.hpp>
#include <Kite/EditorTheme.hpp>
#include <Kite/EditorWidgets.hpp>
#include <Kite/MotionMatchDebugRecorder.hpp>

#include <glm/glm.hpp>
#include <imgui.h>
#include <algorithm>
#include <array>
#include <cstdio>

namespace Kite {
namespace {

    void DrawCostBarCell(float value, float maxVal, const ImVec4& col) {
        const float ratio = (maxVal > 1e-4f) ? std::clamp(std::abs(value) / maxVal, 0.0f, 1.0f) : 0.0f;
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.2f", value);
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, col);
        ImGui::ProgressBar(ratio, ImVec2(-1.0f, 0.0f), buf);
        ImGui::PopStyleColor();
    }

} // namespace

    void MotionMatchRewindDebuggerPanel::Render(AnimatorInstanceState* targetInstance, bool* pOpen) {
        if (pOpen && !*pOpen) return;
        ImGui::SetNextWindowSize(ImVec2(760.0f, 460.0f), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Motion Matching Rewind Debugger", pOpen)) {
            RenderContents(targetInstance);
        }
        ImGui::End();
    }

    void MotionMatchRewindDebuggerPanel::RenderEmbedded(AnimatorInstanceState* targetInstance) {
        RenderContents(targetInstance);
    }

    void MotionMatchRewindDebuggerPanel::RenderContents(AnimatorInstanceState* targetInstance) {
        if (!targetInstance) {
            ImGui::TextColored(EditorTheme::TextMuted, "No active AnimatorInstanceState bound.");
            return;
        }

        bool recording = targetInstance->IsMotionMatchDebugRecordingEnabled();
        if (ImGui::Checkbox("Record##MMRewindRec", &recording)) {
            targetInstance->SetMotionMatchDebugRecordingEnabled(recording);
        }
        auto* rec = targetInstance->GetMutableMotionMatchDebugRecorder();
        if (!rec) {
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::TextColored(EditorTheme::TextMuted, "Recorder disabled (0 B / 0 allocs overhead).");
            return;
        }

        const uint32_t frameCount = rec->GetFrameCount();
        ImGui::SameLine(0.0f, 8.0f);
        if (ImGui::SmallButton("Clear##MMRewindClear")) {
            rec->Clear();
            m_AutoFollowLive = true;
            m_LastScrubIndex = -1;
            m_LastSelectedCandidate = 0;
        }
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::TextColored(EditorTheme::TextSecondary, "Frames: %u / %u", frameCount, rec->GetCapacity());

        if (frameCount == 0u) {
            ImGui::TextColored(EditorTheme::TextMuted, "Waiting for Motion Matching frames...");
            return;
        }

        const int32_t maxIdx = static_cast<int32_t>(frameCount) - 1;
        if (m_AutoFollowLive || rec->ScrubFrameIndex < 0 || rec->ScrubFrameIndex > maxIdx) {
            rec->ScrubFrameIndex = maxIdx;
        }

        // Transport bar
        ImGui::Spacing();
        if (ImGui::SmallButton("<< Switch##MMPrevSw")) {
            const int32_t prev = rec->FindPrevSwitchFrame(rec->ScrubFrameIndex);
            if (prev >= 0) {
                rec->ScrubFrameIndex = prev;
                m_AutoFollowLive = false;
                rec->IsScrubPaused = true;
            }
        }
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::SmallButton("< -1##MMStepBack")) {
            rec->ScrubFrameIndex = std::max(0, rec->ScrubFrameIndex - 1);
            m_AutoFollowLive = false;
            rec->IsScrubPaused = true;
        }
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::SmallButton(rec->IsScrubPaused ? "Play##MMPlay" : "Pause##MMPause")) {
            rec->IsScrubPaused = !rec->IsScrubPaused;
            if (!rec->IsScrubPaused) m_AutoFollowLive = true;
        }
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::SmallButton("+1 >##MMStepFwd")) {
            rec->ScrubFrameIndex = std::min(maxIdx, rec->ScrubFrameIndex + 1);
            if (rec->ScrubFrameIndex == maxIdx) m_AutoFollowLive = true;
        }
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::SmallButton("Switch >>##MMNextSw")) {
            const int32_t nxt = rec->FindNextSwitchFrame(rec->ScrubFrameIndex);
            if (nxt >= 0) {
                rec->ScrubFrameIndex = nxt;
                m_AutoFollowLive = (nxt == maxIdx);
                rec->IsScrubPaused = true;
            }
        }
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::Checkbox("Follow Live##MMFollow", &m_AutoFollowLive);
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::Checkbox("Searches Only##MMSearchOnly", &m_ShowOnlySearchedFrames);

        // Timeline slider + switch marker strip
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::SliderInt("##MMScrubSlider", &rec->ScrubFrameIndex, 0, maxIdx, "Frame %d")) {
            m_AutoFollowLive = (rec->ScrubFrameIndex == maxIdx);
            rec->IsScrubPaused = true;
        }
        m_LastScrubIndex = rec->ScrubFrameIndex;

        // Compact switch marker ribbon drawn strictly with EditorTheme colors
        const ImVec2 ribbonPos = ImGui::GetCursorScreenPos();
        const float ribbonW = std::max(64.0f, ImGui::GetContentRegionAvail().x);
        const float ribbonH = 10.0f;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(ribbonPos, ImVec2(ribbonPos.x + ribbonW, ribbonPos.y + ribbonH),
                          ImGui::ColorConvertFloat4ToU32(EditorTheme::BgInput));
        for (uint32_t i = 0u; i < frameCount; ++i) {
            const auto* f = rec->GetFrameByOffset(i);
            if (!f) continue;
            if (!f->Jumped && !f->DatabaseChanged && !f->BlockedByWindow) continue;
            const float x = ribbonPos.x + (maxIdx > 0 ? (static_cast<float>(i) / static_cast<float>(maxIdx)) : 0.0f) * ribbonW;
            const ImVec4 col = f->BlockedByWindow
                ? EditorTheme::ErrorRed
                : (f->DatabaseChanged ? EditorTheme::AccentPrimaryHover : EditorTheme::PlayGreen);
            dl->AddRectFilled(ImVec2(x - 1.0f, ribbonPos.y), ImVec2(x + 1.0f, ribbonPos.y + ribbonH),
                              ImGui::ColorConvertFloat4ToU32(col));
        }
        const float cursorX = ribbonPos.x + (maxIdx > 0 ? (static_cast<float>(rec->ScrubFrameIndex) / static_cast<float>(maxIdx)) : 0.0f) * ribbonW;
        dl->AddLine(ImVec2(cursorX, ribbonPos.y), ImVec2(cursorX, ribbonPos.y + ribbonH),
                    ImGui::ColorConvertFloat4ToU32(EditorTheme::TextPrimary), 2.0f);
        ImGui::Dummy(ImVec2(ribbonW, ribbonH + 4.0f));

        const MotionMatchDebugFrame* frame = rec->GetFrameByOffset(static_cast<uint32_t>(rec->ScrubFrameIndex));
        if (!frame) return;

        // Frame summary & Chooser DB badges
        ImGui::TextColored(EditorTheme::TextPrimary, "DB: %s  |  Clip #%u @ %.2fs  |  PlayRate %.2fx",
                           frame->ActiveDatabaseName[0] ? frame->ActiveDatabaseName : "<none>",
                           frame->ActiveClipIndex, frame->ActiveTime, frame->ActivePlayRate);
        if (frame->Jumped) {
            ImGui::SameLine(0.0f, 6.0f);
            ImGui::TextColored(EditorTheme::PlayGreen, "[JUMP]");
        }
        if (frame->DatabaseChanged) {
            ImGui::SameLine(0.0f, 6.0f);
            ImGui::TextColored(EditorTheme::AccentPrimaryHover, "[DB SWITCH]");
        }
        if (frame->BlockedByWindow) {
            ImGui::SameLine(0.0f, 6.0f);
            ImGui::TextColored(EditorTheme::ErrorRed, "[BLOCKED]");
        }

        if (frame->MatchedChooserDbCount > 0u) {
            ImGui::TextColored(EditorTheme::TextSecondary, "Chooser DBs:");
            for (uint32_t di = 0u; di < frame->MatchedChooserDbCount; ++di) {
                ImGui::SameLine(0.0f, 6.0f);
                ImGui::TextColored(EditorTheme::AccentPrimary, "[%s (%+.2f)]",
                                   frame->MatchedChooserDbNames[di], frame->MatchedChooserDbBiases[di]);
            }
        }

        // PlayRate & PoseHistory foot speed telemetry
        const float lfSpeed = glm::length(frame->LeftFootVel);
        const float rfSpeed = glm::length(frame->RightFootVel);
        ImGui::TextColored(EditorTheme::TextSecondary, "Foot Speeds: L=%.2f m/s  R=%.2f m/s", lfSpeed, rfSpeed);

        // Sortable Top-8 candidate table
        ImGui::Spacing();
        ImGui::TextColored(EditorTheme::TextPrimary, "Top-%u Candidates (click row to inspect 3D Runner-Up trajectory)",
                           frame->CandidateCount);
        float maxChanCost = 1.0f;
        for (uint32_t ci = 0u; ci < frame->CandidateCount; ++ci) {
            const auto& bd = frame->Candidates[ci].Breakdown;
            maxChanCost = std::max({ maxChanCost, bd.PastTrajectoryCost, bd.FutureTrajectoryCost, bd.PoseCost, bd.VelocityCost });
        }

        constexpr ImGuiTableFlags kTblFlags =
            ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Sortable |
            ImGuiTableFlags_ScrollX | ImGuiTableFlags_SizingFixedFit;
        if (ImGui::BeginTable("##MMTopKCands", 10, kTblFlags, ImVec2(0.0f, 170.0f))) {
            ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_DefaultSort, 28.0f);
            ImGui::TableSetupColumn("Clip", ImGuiTableColumnFlags_WidthFixed, 120.0f);
            ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, 48.0f);
            ImGui::TableSetupColumn("Total", ImGuiTableColumnFlags_WidthFixed, 52.0f);
            ImGui::TableSetupColumn("Past", ImGuiTableColumnFlags_WidthFixed, 56.0f);
            ImGui::TableSetupColumn("Fut", ImGuiTableColumnFlags_WidthFixed, 56.0f);
            ImGui::TableSetupColumn("Pose", ImGuiTableColumnFlags_WidthFixed, 56.0f);
            ImGui::TableSetupColumn("Vel", ImGuiTableColumnFlags_WidthFixed, 56.0f);
            ImGui::TableSetupColumn("Evnt", ImGuiTableColumnFlags_WidthFixed, 46.0f);
            ImGui::TableSetupColumn("Flags", ImGuiTableColumnFlags_WidthFixed, 44.0f);
            ImGui::TableHeadersRow();

            std::array<uint32_t, kMotionMatchDebugTopK> order{};
            for (uint32_t i = 0u; i < frame->CandidateCount; ++i) order[i] = i;
            if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs(); specs && specs->SpecsCount > 0) {
                const auto& sp = specs->Specs[0];
                const bool asc = (sp.SortDirection == ImGuiSortDirection_Ascending);
                std::sort(order.begin(), order.begin() + frame->CandidateCount, [&](uint32_t a, uint32_t b) {
                    const auto& ca = frame->Candidates[a];
                    const auto& cb = frame->Candidates[b];
                    float va = static_cast<float>(a), vb = static_cast<float>(b);
                    switch (sp.ColumnIndex) {
                        case 2: va = ca.SampleTime; vb = cb.SampleTime; break;
                        case 3: va = ca.TotalCost; vb = cb.TotalCost; break;
                        case 4: va = ca.Breakdown.PastTrajectoryCost; vb = cb.Breakdown.PastTrajectoryCost; break;
                        case 5: va = ca.Breakdown.FutureTrajectoryCost; vb = cb.Breakdown.FutureTrajectoryCost; break;
                        case 6: va = ca.Breakdown.PoseCost; vb = cb.Breakdown.PoseCost; break;
                        case 7: va = ca.Breakdown.VelocityCost; vb = cb.Breakdown.VelocityCost; break;
                        case 8: va = ca.Breakdown.EventCost; vb = cb.Breakdown.EventCost; break;
                        default: break;
                    }
                    return asc ? (va < vb) : (va > vb);
                });
            }

            for (uint32_t rowIdx = 0u; rowIdx < frame->CandidateCount; ++rowIdx) {
                const uint32_t ci = order[rowIdx];
                const auto& cand = frame->Candidates[ci];
                const bool isSelected = (rec->SelectedCandidateIndex == static_cast<int32_t>(ci));
                ImGui::TableNextRow();
                ImGui::PushID(static_cast<int>(ci));

                ImGui::TableSetColumnIndex(0);
                char rankBuf[16];
                std::snprintf(rankBuf, sizeof(rankBuf), "%u", ci);
                if (ImGui::Selectable(rankBuf, isSelected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) {
                    rec->SelectedCandidateIndex = static_cast<int32_t>(ci);
                    m_LastSelectedCandidate = rec->SelectedCandidateIndex;
                }
                ImGui::TableSetColumnIndex(1);
                ImGui::TextColored(ci == 0u ? EditorTheme::PlayGreen : EditorTheme::TextPrimary, "%s",
                                   frame->CandidateClipNames[ci][0] ? frame->CandidateClipNames[ci] : "?");
                ImGui::TableSetColumnIndex(2);
                ImGui::TextColored(EditorTheme::TextSecondary, "%.2f", cand.SampleTime);
                ImGui::TableSetColumnIndex(3);
                ImGui::TextColored(ci == 0u ? EditorTheme::PlayGreen : EditorTheme::TextPrimary, "%.2f", cand.TotalCost);
                ImGui::TableSetColumnIndex(4);
                DrawCostBarCell(cand.Breakdown.PastTrajectoryCost, maxChanCost, EditorTheme::AccentPrimary);
                ImGui::TableSetColumnIndex(5);
                DrawCostBarCell(cand.Breakdown.FutureTrajectoryCost, maxChanCost, EditorTheme::PlayGreen);
                ImGui::TableSetColumnIndex(6);
                DrawCostBarCell(cand.Breakdown.PoseCost, maxChanCost, EditorTheme::AccentPrimaryHover);
                ImGui::TableSetColumnIndex(7);
                DrawCostBarCell(cand.Breakdown.VelocityCost, maxChanCost, EditorTheme::WarningAmber);
                ImGui::TableSetColumnIndex(8);
                ImGui::TextColored(EditorTheme::TextSecondary, "%+.2f", cand.Breakdown.EventCost);
                ImGui::TableSetColumnIndex(9);
                ImGui::TextColored(EditorTheme::TextMuted, "%s%s", cand.Mirrored ? "M" : "", cand.IsBlendSpace ? "B" : "");
                ImGui::PopID();
            }
            ImGui::EndTable();
        }

        // BlendStack layer weight tracks
        ImGui::Spacing();
        ImGui::TextColored(EditorTheme::TextPrimary, "BlendStack (%u layers)", frame->BlendLayerCount);
        for (uint32_t li = 0u; li < frame->BlendLayerCount; ++li) {
            const auto& layer = frame->BlendLayers[li];
            char lBuf[64];
            std::snprintf(lBuf, sizeof(lBuf), "L%u Clip %d%s @ %.2fs (w=%.2f)",
                          li, layer.DbClipIndex, layer.Mirrored ? " [M]" : "",
                          static_cast<float>(layer.Time), layer.Weight);
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram,
                                  (li + 1u == frame->BlendLayerCount) ? EditorTheme::PlayGreen : EditorTheme::AccentPrimary);
            ImGui::ProgressBar(std::clamp(layer.Weight, 0.0f, 1.0f), ImVec2(-1.0f, 0.0f), lBuf);
            ImGui::PopStyleColor();
        }
    }

} // namespace Kite
