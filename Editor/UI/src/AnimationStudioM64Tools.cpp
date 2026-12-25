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

#include "AnimationStudioInternal.hpp"
#include <Kite/AnimationAssetCodec.hpp>
#include <algorithm>
#include <cstdio>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

    bool AnimationStudioPanel::AddClipPoseSearchWindow(const PoseSearchWindowDefinition& win, std::string* /*outError*/) {
        PoseSearchWindowDefinition w = win;
        if (w.Id.empty()) w.Id = GenerateAnimationId();
        const float dur = std::max(0.001f, m_ClipDoc.GetDefinition().Duration);
        w.StartTime = std::clamp(w.StartTime, 0.0f, dur);
        w.EndTime = std::clamp(std::max(w.EndTime, w.StartTime + 0.05f), w.StartTime + 0.01f, dur);
        size_t newIdx = 0;
        const bool ok = m_ClipDoc.Modify("Add PoseSearchWindow", [&](AnimationClipDefinition& d) {
            newIdx = d.PoseSearchWindows.size();
            d.PoseSearchWindows.push_back(w);
            return true;
        });
        if (ok) {
            SelectKey({ ClipTrackKind::PoseSearchWindow, "PoseSearchWindow", newIdx }, false);
            m_ClipPreviewRev = 0;
        }
        return ok;
    }

    void AnimationStudioPanel::AddDefaultSchemaChannel(PoseSearchChannelKind kind, float timeOffset, const std::string& boneName) {
        if (m_SchemaDraft.Id.empty()) {
            m_SchemaDraft.Id = GenerateAnimationId();
            m_SchemaDraft.Name = "PoseSearchSchema";
        }
        PoseSearchChannelDef ch;
        ch.Kind = kind;
        ch.TimeOffset = timeOffset;
        ch.BoneName = boneName;
        ch.Weight = 1.0f;
        m_SchemaDraft.Channels.push_back(std::move(ch));
    }

    void AnimationStudioPanel::AddDefaultChooserRow() {
        if (m_ChooserDraft.Id.empty()) {
            m_ChooserDraft.Id = GenerateAnimationId();
            m_ChooserDraft.Name = "ChooserTable";
        }
        ChooserRowDefinition row;
        row.Name = "Row_" + std::to_string(m_ChooserDraft.Rows.size() + 1);
        row.Priority = static_cast<int32_t>(m_ChooserDraft.Rows.size() * 10);
        row.ResultKind = ChooserResultKind::PoseSearchDatabase;
        row.Cells.resize(m_ChooserDraft.Columns.size());
        m_ChooserDraft.Rows.push_back(std::move(row));
    }

    bool AnimationStudioPanel::AutoPopulateMirrorDataTableFromRig(MirrorAxis axis, std::string* outError) {
        if (!m_Skeleton || !m_Skeleton->IsValid()) {
            if (outError) *outError = "No valid skeleton loaded for mirror auto-mapping";
            return false;
        }
        m_MirrorDraft = MirrorDataTable::AutoGeneratePairs(*m_Skeleton, axis,
                                                           m_Skeleton->GetName() + "_Mirror");
        return true;
    }

    void AnimationStudioPanel::RenderPoseSearchSchemaSection() {
        if (!EditorWidgets::BeginComponentCardSvg("PSSchemaCard", "Pose Search Schema", EditorIconId::Search, false)) {
            return;
        }
        if (m_SchemaDraft.Id.empty()) {
            m_SchemaDraft = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        }
        const uint32_t totalDim = m_SchemaDraft.ComputeTotalFeatureDim();
        const ImVec4 dimCol = (totalDim > kMaxPoseSearchFeatureDim) ? EditorTheme::ErrorRed : EditorTheme::PlayGreen;
        char dimBuf[48];
        std::snprintf(dimBuf, sizeof(dimBuf), "%u / %u dims", totalDim, kMaxPoseSearchFeatureDim);
        DrawStudioMetricPill("Features", dimBuf, &dimCol);

        int normIdx = static_cast<int>(m_SchemaDraft.NormalizationMode);
        static const char* kNormModes[] = { "BoundedZScore", "PhysicalUnits" };
        if (ImGui::Combo("Normalization##PSSNorm", &normIdx, kNormModes, 2)) {
            m_SchemaDraft.NormalizationMode = static_cast<PoseSearchNormalizationMode>(normIdx);
        }

        if (ImGui::SmallButton("+ Traj Offset##PSSAddTraj")) {
            AddDefaultSchemaChannel(PoseSearchChannelKind::TrajectoryPosition, 0.5f, "");
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::SmallButton("+ Bone Pos##PSSAddBone")) {
            AddDefaultSchemaChannel(PoseSearchChannelKind::BonePosition, 0.0f, "pelvis");
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::SmallButton("Reset Past+Future##PSSReset")) {
            m_SchemaDraft = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        }

        int removeIdx = -1;
        for (size_t i = 0; i < m_SchemaDraft.Channels.size(); ++i) {
            auto& ch = m_SchemaDraft.Channels[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::TextColored(EditorTheme::TextSecondary, "%zu. %s", i, PoseSearchChannelKindToString(ch.Kind));
            ImGui::SameLine(0.0f, 6.0f);
            if (ch.IsTrajectoryChannel()) {
                ImGui::SetNextItemWidth(70.0f);
                ImGui::DragFloat("##Off", &ch.TimeOffset, 0.05f, -2.0f, 2.0f, "%.2fs");
            } else {
                char boneBuf[64]{};
                std::snprintf(boneBuf, sizeof(boneBuf), "%s", ch.BoneName.c_str());
                ImGui::SetNextItemWidth(90.0f);
                if (ImGui::InputText("##Bone", boneBuf, sizeof(boneBuf))) ch.BoneName = boneBuf;
            }
            ImGui::SameLine(0.0f, 4.0f);
            ImGui::SetNextItemWidth(60.0f);
            ImGui::DragFloat("##Wt", &ch.Weight, 0.05f, 0.0f, 10.0f, "w=%.2f");
            ImGui::SameLine(0.0f, 4.0f);
            if (ImGui::SmallButton("x##DelCh")) removeIdx = static_cast<int>(i);
            ImGui::PopID();
        }
        if (removeIdx >= 0) {
            m_SchemaDraft.Channels.erase(m_SchemaDraft.Channels.begin() + removeIdx);
        }

        char pathBuf[256]{};
        std::snprintf(pathBuf, sizeof(pathBuf), "%s", m_SchemaDraftPath.c_str());
        if (ImGui::InputText("Save Path##PSSPath", pathBuf, sizeof(pathBuf))) {
            m_SchemaDraftPath = pathBuf;
        }
        if (ImGui::SmallButton("Save Schema##PSSSave") && !m_SchemaDraftPath.empty()) {
            std::string err;
            if (!AnimationAssetCodec::SavePoseSearchSchema(m_SchemaDraftPath, m_SchemaDraft, &err)) {
                m_StatusBanner = "Schema save failed: " + err;
            } else {
                m_StatusBanner = "Saved PoseSearchSchema: " + m_SchemaDraftPath;
            }
        }
        EditorWidgets::EndComponentCard();
    }

    void AnimationStudioPanel::RenderChooserTableSection() {
        if (!EditorWidgets::BeginComponentCardSvg("ChooserCard", "Chooser Table Editor", EditorIconId::Grid, false)) {
            return;
        }
        if (m_ChooserDraft.Id.empty()) {
            m_ChooserDraft.Id = GenerateAnimationId();
            m_ChooserDraft.Name = "CHT_Draft";
        }
        if (ImGui::SmallButton("+ Col##CHTAddCol")) {
            ChooserColumnDefinition col;
            col.Name = "Col_" + std::to_string(m_ChooserDraft.Columns.size() + 1);
            col.Kind = ChooserColumnKind::Bool;
            m_ChooserDraft.Columns.push_back(col);
            for (auto& r : m_ChooserDraft.Rows) r.Cells.push_back({});
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::SmallButton("+ Row##CHTAddRow")) {
            AddDefaultChooserRow();
        }
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::Checkbox("Multi-Select (Joint DB Search)##CHTMultiSel", &m_ChooserDraft.MultiSelect);

        const int tableCols = 4 + static_cast<int>(m_ChooserDraft.Columns.size());
        if (ImGui::BeginTable("##ChooserSpreadsheet", tableCols,
                              ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollX)) {
            ImGui::TableSetupColumn("Row", ImGuiTableColumnFlags_WidthFixed, 90.0f);
            ImGui::TableSetupColumn("Prio", ImGuiTableColumnFlags_WidthFixed, 48.0f);
            ImGui::TableSetupColumn("Bias", ImGuiTableColumnFlags_WidthFixed, 56.0f);
            for (size_t c = 0; c < m_ChooserDraft.Columns.size(); ++c) {
                ImGui::TableSetupColumn(m_ChooserDraft.Columns[c].Name.c_str(), ImGuiTableColumnFlags_WidthFixed, 100.0f);
            }
            ImGui::TableSetupColumn("Result Asset", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();

            for (size_t r = 0; r < m_ChooserDraft.Rows.size(); ++r) {
                auto& row = m_ChooserDraft.Rows[r];
                if (row.Cells.size() < m_ChooserDraft.Columns.size()) {
                    row.Cells.resize(m_ChooserDraft.Columns.size());
                }
                ImGui::TableNextRow();
                ImGui::PushID(static_cast<int>(r));

                ImGui::TableSetColumnIndex(0);
                char nameBuf[64]{};
                std::snprintf(nameBuf, sizeof(nameBuf), "%s", row.Name.c_str());
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::InputText("##RN", nameBuf, sizeof(nameBuf))) row.Name = nameBuf;

                ImGui::TableSetColumnIndex(1);
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::InputInt("##RP", &row.Priority, 0, 0);

                ImGui::TableSetColumnIndex(2);
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::DragFloat("##RB", &row.ResultCostBias, 0.05f, -10.0f, 10.0f, "%.2f");

                for (size_t c = 0; c < m_ChooserDraft.Columns.size(); ++c) {
                    ImGui::TableSetColumnIndex(3 + static_cast<int>(c));
                    ImGui::PushID(static_cast<int>(c));
                    auto& cell = row.Cells[c];
                    const auto kind = m_ChooserDraft.Columns[c].Kind;
                    if (kind == ChooserColumnKind::Bool) {
                        ImGui::Checkbox("##BV", &cell.BoolValue);
                    } else if (kind == ChooserColumnKind::Int) {
                        ImGui::SetNextItemWidth(-1.0f);
                        ImGui::InputInt("##IV", &cell.IntValue, 0, 0);
                    } else if (kind == ChooserColumnKind::FloatRange) {
                        ImGui::SetNextItemWidth(-1.0f);
                        ImGui::DragFloat2("##FR", &cell.FloatMin, 0.1f, -100.0f, 100.0f, "%.1f");
                    } else if (kind == ChooserColumnKind::GameplayTag) {
                        char tBuf[64]{};
                        std::snprintf(tBuf, sizeof(tBuf), "%s", cell.TagValue.c_str());
                        ImGui::SetNextItemWidth(-1.0f);
                        if (ImGui::InputText("##TG", tBuf, sizeof(tBuf))) cell.TagValue = tBuf;
                    } else {
                        ImGui::TextColored(EditorTheme::TextSecondary, ChooserCellMatchOpToString(cell.Op));
                    }
                    ImGui::PopID();
                }

                ImGui::TableSetColumnIndex(3 + static_cast<int>(m_ChooserDraft.Columns.size()));
                char refBuf[160]{};
                std::snprintf(refBuf, sizeof(refBuf), "%s", row.ResultAssetRef.c_str());
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::InputText("##RA", refBuf, sizeof(refBuf))) row.ResultAssetRef = refBuf;
                ImGui::PopID();
            }
            ImGui::EndTable();
        }

        char fbBuf[160]{};
        std::snprintf(fbBuf, sizeof(fbBuf), "%s", m_ChooserDraft.FallbackAssetRef.c_str());
        if (ImGui::InputText("Fallback Asset##CHTFb", fbBuf, sizeof(fbBuf))) {
            m_ChooserDraft.FallbackAssetRef = fbBuf;
        }
        char pathBuf[256]{};
        std::snprintf(pathBuf, sizeof(pathBuf), "%s", m_ChooserDraftPath.c_str());
        if (ImGui::InputText("Save Path##CHTPath", pathBuf, sizeof(pathBuf))) {
            m_ChooserDraftPath = pathBuf;
        }
        if (ImGui::SmallButton("Save Chooser##CHTSave") && !m_ChooserDraftPath.empty()) {
            std::string err;
            if (!AnimationAssetCodec::SaveChooserTable(m_ChooserDraftPath, m_ChooserDraft, &err)) {
                m_StatusBanner = "Chooser save failed: " + err;
            } else {
                m_StatusBanner = "Saved ChooserTable: " + m_ChooserDraftPath;
            }
        }
        EditorWidgets::EndComponentCard();
    }

    void AnimationStudioPanel::RenderMirrorDataTableSection() {
        if (!EditorWidgets::BeginComponentCardSvg("MirrorTableCard", "Mirror Data Table", EditorIconId::Grid, false)) {
            return;
        }
        if (m_MirrorDraft.Id.empty()) {
            m_MirrorDraft.Id = GenerateAnimationId();
            m_MirrorDraft.Name = "MirrorTable";
        }
        int axisIdx = static_cast<int>(m_MirrorDraft.Axis);
        static const char* kAxes[] = { "X", "Y", "Z" };
        if (ImGui::Combo("Mirror Axis##MdtAxis", &axisIdx, kAxes, 3)) {
            m_MirrorDraft.Axis = static_cast<MirrorAxis>(axisIdx);
        }
        if (ImGui::SmallButton("Auto-Map from Skeleton##MdtAuto")) {
            std::string err;
            if (!AutoPopulateMirrorDataTableFromRig(m_MirrorDraft.Axis, &err)) {
                m_StatusBanner = err;
            } else {
                m_StatusBanner = "Auto-mapped " + std::to_string(m_MirrorDraft.BonePairs.size()) + " L<->R bone pairs";
            }
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::SmallButton("+ Pair##MdtAddPair")) {
            m_MirrorDraft.BonePairs.push_back({ "bone_l", "bone_r" });
        }

        int delPair = -1;
        for (size_t i = 0; i < m_MirrorDraft.BonePairs.size(); ++i) {
            auto& pair = m_MirrorDraft.BonePairs[i];
            ImGui::PushID(static_cast<int>(i));
            char lBuf[64]{}, rBuf[64]{};
            std::snprintf(lBuf, sizeof(lBuf), "%s", pair.LeftBone.c_str());
            std::snprintf(rBuf, sizeof(rBuf), "%s", pair.RightBone.c_str());
            ImGui::SetNextItemWidth(100.0f);
            if (ImGui::InputText("##L", lBuf, sizeof(lBuf))) pair.LeftBone = lBuf;
            ImGui::SameLine(0.0f, 4.0f);
            ImGui::TextColored(EditorTheme::TextSecondary, "<->");
            ImGui::SameLine(0.0f, 4.0f);
            ImGui::SetNextItemWidth(100.0f);
            if (ImGui::InputText("##R", rBuf, sizeof(rBuf))) pair.RightBone = rBuf;
            ImGui::SameLine(0.0f, 4.0f);
            if (ImGui::SmallButton("x##DelPair")) delPair = static_cast<int>(i);
            ImGui::PopID();
        }
        if (delPair >= 0) {
            m_MirrorDraft.BonePairs.erase(m_MirrorDraft.BonePairs.begin() + delPair);
        }

        char pathBuf[256]{};
        std::snprintf(pathBuf, sizeof(pathBuf), "%s", m_MirrorDraftPath.c_str());
        if (ImGui::InputText("Save Path##MdtPath", pathBuf, sizeof(pathBuf))) {
            m_MirrorDraftPath = pathBuf;
        }
        if (ImGui::SmallButton("Save Mirror Table##MdtSave") && !m_MirrorDraftPath.empty()) {
            std::string err;
            if (!AnimationAssetCodec::SaveMirrorDataTable(m_MirrorDraftPath, m_MirrorDraft, &err)) {
                m_StatusBanner = "MirrorTable save failed: " + err;
            } else {
                m_StatusBanner = "Saved MirrorDataTable: " + m_MirrorDraftPath;
            }
        }
        EditorWidgets::EndComponentCard();
    }

} // namespace Kite
