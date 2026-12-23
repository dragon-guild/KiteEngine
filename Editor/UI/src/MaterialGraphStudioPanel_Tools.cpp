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

#include <Kite/MaterialGraphStudioPanel.hpp>
#include <Kite/EditorTheme.hpp>
#include <Kite/MaterialGraphStudioTools.hpp>

#include <imgui.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace Kite {
namespace {

    void CopyBuf(char* dst, size_t dstSize, std::string_view src) {
        if (!dst || dstSize == 0) return;
        const size_t n = std::min(dstSize - 1, src.size());
        std::memcpy(dst, src.data(), n);
        dst[n] = '\0';
    }

    const char* ParamTypeShort(MaterialValueType t) {
        switch (t) {
            case MaterialValueType::Float: return "Float";
            case MaterialValueType::Float2: return "Float2";
            case MaterialValueType::Float3: return "Float3";
            case MaterialValueType::Float4: return "Float4";
            case MaterialValueType::MaterialAttributes: return "Attrs";
            case MaterialValueType::Texture2D: return "Tex2D";
            case MaterialValueType::Texture2DArray: return "Tex2DArray";
            case MaterialValueType::TextureCube: return "TexCube";
            case MaterialValueType::Texture3D: return "Tex3D";
        }
        return "?";
    }

} // namespace

    bool MaterialGraphStudioPanel::CopySelectedSubgraph() {
        const auto& sel = m_Session.SelectedNodeIDs();
        if (sel.empty()) {
            m_StatusBanner = "Select one or more nodes to copy.";
            m_StatusIsError = false;
            return false;
        }
        m_SubgraphClipboard = SerializeMaterialSubgraphClipboard(m_Session.Document(), sel);
        if (m_SubgraphClipboard.empty()) {
            return false;
        }
        ImGui::SetClipboardText(m_SubgraphClipboard.c_str());
        m_StatusBanner = "Copied " + std::to_string(sel.size()) + " node(s) to clipboard.";
        m_StatusIsError = false;
        return true;
    }

    bool MaterialGraphStudioPanel::PasteSubgraphFromClipboard() {
        std::string text = m_SubgraphClipboard;
        if (const char* sysClip = ImGui::GetClipboardText(); sysClip && sysClip[0] != '\0') {
            if (std::string_view(sysClip).rfind("KITE_MAT_SUBGRAPH_V1", 0) == 0) {
                text = sysClip;
            }
        }
        const auto res = PasteMaterialSubgraphIntoSession(m_Session, text, {48.0f, 48.0f});
        if (!res.Success) {
            m_StatusBanner = "Paste failed: " + res.ErrorMessage;
            m_StatusIsError = true;
            return false;
        }
        RebuildCatalog();
        m_StatusBanner = "Pasted " + std::to_string(res.NewNodeIDs.size()) + " node(s).";
        m_StatusIsError = false;
        return true;
    }

    void MaterialGraphStudioPanel::RenderStudioToolsBar() {
        if (ImGui::SmallButton("Copy Subgraph")) {
            CopySelectedSubgraph();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Paste Subgraph")) {
            PasteSubgraphFromClipboard();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(160.0f);
        ImGui::InputTextWithHint("##MGFindInGraph", "Find in graph...", m_FindQuery, sizeof(m_FindQuery));
        if (m_FindQuery[0] != '\0') {
            const auto hits = FindInMaterialGraph(m_Session.Document(), m_FindQuery);
            if (!hits.empty() && ImGui::BeginListBox("##MGFindHits", ImVec2(-1.0f, 92.0f))) {
                for (size_t i = 0; i < hits.size(); ++i) {
                    const auto& h = hits[i];
                    ImGui::PushID(static_cast<int>(i));
                    std::string row = h.Label + "  [" + h.Detail + "]";
                    if (ImGui::Selectable(row.c_str()) && h.NodeID != 0) {
                        m_Session.SetSelection({h.NodeID});
                    }
                    ImGui::PopID();
                }
                ImGui::EndListBox();
            }
        }
    }

    void MaterialGraphStudioPanel::RenderGroupedBlackboardParameters() {
        const auto buckets = BuildSortedMaterialParameterGroups(m_Session.Document());
        int idCounter = 0;
        for (const auto& bucket : buckets) {
            if (!ImGui::TreeNodeEx(bucket.GroupName.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                continue;
            }
            for (const auto& param : bucket.Parameters) {
                ImGui::PushID(idCounter++);
                if (m_RenamingParam == param.Name) {
                    ImGui::SetNextItemWidth(150.0f);
                    const bool commit = ImGui::InputText("##RenameParam", m_RenameParamBuf, sizeof(m_RenameParamBuf),
                                                         ImGuiInputTextFlags_EnterReturnsTrue);
                    ImGui::SameLine();
                    if (ImGui::SmallButton("OK") || commit) {
                        RenameParameterAtomic(param.Name, m_RenameParamBuf);
                        m_RenamingParam.clear();
                    }
                } else {
                    char label[256]{};
                    std::snprintf(label, sizeof(label), "%s (%s) [p:%d]",
                                  param.Name.c_str(), ParamTypeShort(param.Default.Type), param.SortPriority);
                    ImGui::Selectable(label, false);
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Group: %s | SortPriority: %d",
                                          param.Group.empty() ? "General" : param.Group.c_str(),
                                          param.SortPriority);
                    }
                    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
                        ImGui::SetDragDropPayload("KITE_MAT_PARAM", param.Name.c_str(), param.Name.size() + 1);
                        ImGui::Text("Parameter: %s", param.Name.c_str());
                        ImGui::EndDragDropSource();
                    }
                    if (ImGui::BeginPopupContextItem("##ParamCtx")) {
                        if (ImGui::MenuItem("Rename")) {
                            m_RenamingParam = param.Name;
                            CopyBuf(m_RenameParamBuf, sizeof(m_RenameParamBuf), param.Name);
                        }
                        if (ImGui::MenuItem("Edit Group / Priority")) {
                            CopyBuf(m_ParamGroupBuf, sizeof(m_ParamGroupBuf), param.Group);
                            m_ParamSortPriorityEdit = param.SortPriority;
                            ImGui::OpenPopup("##ParamMetaPopup");
                        }
                        if (ImGui::MenuItem("Add ParameterRef to Graph")) {
                            CreateNodeFromEntry({"ParameterRef", param.Name, "Parameters", {}, param.Name},
                                                {180.0f, 100.0f}, std::nullopt);
                        }
                        if (ImGui::MenuItem("Remove (with Refs)")) {
                            MaterialGraphDiagnostic diag;
                            if (!m_Session.RemoveParameter(param.Name, true, &diag)) {
                                m_StatusBanner = diag.Message;
                                m_StatusIsError = true;
                            } else {
                                RebuildCatalog();
                            }
                        }
                        ImGui::EndPopup();
                    }
                    if (ImGui::BeginPopup("##ParamMetaPopup")) {
                        ImGui::InputText("Group", m_ParamGroupBuf, sizeof(m_ParamGroupBuf));
                        ImGui::InputInt("SortPriority", &m_ParamSortPriorityEdit);
                        if (ImGui::Button("Apply")) {
                            m_Session.SetParameterMetadata(param.Name, m_ParamGroupBuf, m_ParamSortPriorityEdit);
                            ImGui::CloseCurrentPopup();
                        }
                        ImGui::EndPopup();
                    }
                }
                ImGui::PopID();
            }
            ImGui::TreePop();
        }
    }

    void MaterialGraphStudioPanel::RenderMaterialAnalyzerSection() {
        if (!ImGui::CollapsingHeader("Material Analyzer")) {
            return;
        }
        const auto report = AnalyzeMaterialGraph(m_Session.Document());
        ImGui::Text("Nodes: %u | Links: %u | Params: %u | TexSlots: %u",
                    report.NodeCount, report.ConnectionCount, report.ParameterCount, report.TextureSlotCount);
        ImGui::Text("Static Switches: %u | Est. Permutations: %u",
                    report.StaticSwitchCount, report.EstimatedPermutations);
        if (!report.DuplicateParameters.empty()) {
            ImGui::TextColored(EditorTheme::ErrorRed, "Duplicate Params (%zu):", report.DuplicateParameters.size());
            for (const auto& d : report.DuplicateParameters) ImGui::BulletText("%s", d.c_str());
        }
        if (!report.UnusedParameters.empty()) {
            ImGui::TextColored(EditorTheme::WarningAmber, "Unused Params (%zu):", report.UnusedParameters.size());
            for (const auto& u : report.UnusedParameters) ImGui::BulletText("%s", u.c_str());
        }
        if (!report.UnusedTextureSlots.empty()) {
            ImGui::TextColored(EditorTheme::WarningAmber, "Unused Textures (%zu):", report.UnusedTextureSlots.size());
            for (const auto& [nid, path] : report.UnusedTextureSlots) {
                ImGui::BulletText("#%llu: %s", static_cast<unsigned long long>(nid), path.c_str());
            }
        }
        if (!report.ParameterWhereUsed.empty() && ImGui::TreeNode("Where-Used")) {
            for (const auto& [name, count] : report.ParameterWhereUsed) {
                ImGui::Text("  %s -> %u ref(s)", name.c_str(), count);
            }
            ImGui::TreePop();
        }
        ImGui::TextDisabled("Active Preview Deferrals: %llu",
                            static_cast<unsigned long long>(m_PreviewScheduler.DeferredByMainViewportCount()));
    }

} // namespace Kite
