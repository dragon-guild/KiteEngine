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
#include <cctype>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

    bool AnimationStudioPanel::RenderControllerBlendSpace1DPlot(StateDefinition& state) {
        const ImGuiIO& io = ImGui::GetIO();
        bool pointsChanged = false;
        float minV = 0.0f;
        float maxV = 1.0f;
        if (!state.BlendPoints.empty()) {
            minV = maxV = state.BlendPoints.front().Value;
            for (const auto& bp : state.BlendPoints) {
                minV = std::min(minV, bp.Value);
                maxV = std::max(maxV, bp.Value);
            }
            if (maxV - minV < 1e-3f) {
                minV -= 0.5f;
                maxV += 0.5f;
            } else {
                const float pad = (maxV - minV) * 0.1f;
                minV -= pad;
                maxV += pad;
            }
        }

        const float paramX = (!state.BlendParameterX.empty() && m_PreviewControllerAnimator)
            ? m_PreviewControllerAnimator->GetFloat(state.BlendParameterX, 0.0f)
            : 0.0f;
        ImGui::TextDisabled("1D BlendSpace (%s = %.2f)", state.BlendParameterX.empty() ? "<unset>" : state.BlendParameterX.c_str(), paramX);

        const float w = std::max(120.0f, ImGui::GetContentRegionAvail().x);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const ImVec2 size(w, 46.0f);
        const ImVec2 p1(p0.x + size.x, p0.y + size.y);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p0, p1, EditorTheme::ToU32(EditorTheme::BgInput), 4.0f);
        dl->AddRect(p0, p1, EditorTheme::ToU32(EditorTheme::BorderSubtle), 4.0f);

        const float midY = (p0.y + p1.y) * 0.5f;
        dl->AddLine(ImVec2(p0.x + 8.0f, midY), ImVec2(p1.x - 8.0f, midY), EditorTheme::ToU32(EditorTheme::BorderStrong), 2.0f);

        auto valToX = [&](float v) {
            const float f = std::clamp((v - minV) / std::max(1e-4f, maxV - minV), 0.0f, 1.0f);
            return p0.x + 8.0f + f * std::max(1.0f, size.x - 16.0f);
        };
        auto xToVal = [&](float sx) {
            const float f = std::clamp((sx - (p0.x + 8.0f)) / std::max(1.0f, size.x - 16.0f), 0.0f, 1.0f);
            return minV + f * (maxV - minV);
        };

        int hoveredIdx = -1;
        float bestDist = 9.0f;
        for (size_t i = 0; i < state.BlendPoints.size(); ++i) {
            const float x = valToX(state.BlendPoints[i].Value);
            const float dx = io.MousePos.x - x;
            const float dy = io.MousePos.y - midY;
            const float d = std::sqrt(dx * dx + dy * dy);
            if (d <= bestDist) {
                bestDist = d;
                hoveredIdx = static_cast<int>(i);
            }
        }

        const bool draggingThisState = (m_DraggingBlendStateId == state.Id && m_DraggingBlendPointIdx >= 0 &&
                                        static_cast<size_t>(m_DraggingBlendPointIdx) < state.BlendPoints.size());

        for (size_t i = 0; i < state.BlendPoints.size(); ++i) {
            const float x = valToX(state.BlendPoints[i].Value);
            const bool isActivePt = (draggingThisState && m_DraggingBlendPointIdx == static_cast<int>(i)) ||
                                    (!draggingThisState && hoveredIdx == static_cast<int>(i));
            dl->AddCircleFilled(ImVec2(x, midY), isActivePt ? 6.0f : 4.5f, EditorTheme::ToU32(EditorTheme::CompileCyan));
            if (isActivePt) {
                dl->AddCircle(ImVec2(x, midY), 8.5f, EditorTheme::ToU32(EditorTheme::AccentPrimaryHover), 0, 1.6f);
            }
            char bbuf[24];
            std::snprintf(bbuf, sizeof(bbuf), "%.2f", state.BlendPoints[i].Value);
            dl->AddText(ImVec2(x - 12.0f, p0.y + 3.0f), EditorTheme::ToU32(EditorTheme::TextSecondary), bbuf);
        }

        const float curX = valToX(paramX);
        dl->AddLine(ImVec2(curX, p0.y + 2.0f), ImVec2(curX, p1.y - 2.0f), EditorTheme::ToU32(EditorTheme::AccentPrimary), 2.0f);

        ImGui::InvisibleButton("##BS1DPlot", size);
        const bool plotHovered = ImGui::IsItemHovered();
        const bool plotActive = ImGui::IsItemActive();

        if (plotHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hoveredIdx >= 0) {
            m_DraggingBlendStateId = state.Id;
            m_DraggingBlendPointIdx = hoveredIdx;
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && m_DraggingBlendStateId == state.Id) {
            m_DraggingBlendPointIdx = -1;
            m_DraggingBlendStateId.clear();
        }

        const bool stillDraggingPt = (m_DraggingBlendStateId == state.Id && m_DraggingBlendPointIdx >= 0 &&
                                      static_cast<size_t>(m_DraggingBlendPointIdx) < state.BlendPoints.size());
        if (stillDraggingPt && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const float newVal = xToVal(io.MousePos.x);
            if (std::isfinite(newVal) && std::abs(newVal - state.BlendPoints[static_cast<size_t>(m_DraggingBlendPointIdx)].Value) > 1e-4f) {
                state.BlendPoints[static_cast<size_t>(m_DraggingBlendPointIdx)].Value = newVal;
                pointsChanged = true;
            }
        } else if ((plotHovered || plotActive) && ImGui::IsMouseDown(ImGuiMouseButton_Left) && !state.BlendParameterX.empty()) {
            SetPreviewControllerParameterFloat(state.BlendParameterX, xToVal(io.MousePos.x));
        }

        const int tooltipIdx = stillDraggingPt ? m_DraggingBlendPointIdx : (plotHovered ? hoveredIdx : -1);
        if (tooltipIdx >= 0 && static_cast<size_t>(tooltipIdx) < state.BlendPoints.size()) {
            const auto& bp = state.BlendPoints[static_cast<size_t>(tooltipIdx)];
            const std::string clipLabel = bp.ClipRef.empty()
                ? "<No Clip>"
                : StripAssetExtension(PathToUtf8(PathFromUtf8(bp.ClipRef).filename()));
            ImGui::BeginTooltip();
            ImGui::Text("%s  (%.2f)", clipLabel.c_str(), bp.Value);
            ImGui::TextDisabled("Drag point to move · Drag empty space to test preview");
            ImGui::EndTooltip();
        }
        return pointsChanged;
    }

    bool AnimationStudioPanel::RenderControllerBlendSpace2DPlot(StateDefinition& state) {
        const ImGuiIO& io = ImGui::GetIO();
        bool pointsChanged = false;
        glm::vec2 minP(-1.0f, -1.0f);
        glm::vec2 maxP(1.0f, 1.0f);
        if (!state.BlendPoints.empty()) {
            minP = maxP = state.BlendPoints.front().Position;
            for (const auto& bp : state.BlendPoints) {
                minP = glm::min(minP, bp.Position);
                maxP = glm::max(maxP, bp.Position);
            }
            const glm::vec2 span = maxP - minP;
            minP.x -= (span.x < 1e-3f) ? 1.0f : span.x * 0.15f;
            maxP.x += (span.x < 1e-3f) ? 1.0f : span.x * 0.15f;
            minP.y -= (span.y < 1e-3f) ? 1.0f : span.y * 0.15f;
            maxP.y += (span.y < 1e-3f) ? 1.0f : span.y * 0.15f;
        }

        const float px = (!state.BlendParameterX.empty() && m_PreviewControllerAnimator)
            ? m_PreviewControllerAnimator->GetFloat(state.BlendParameterX, 0.0f) : 0.0f;
        const float py = (!state.BlendParameterY.empty() && m_PreviewControllerAnimator)
            ? m_PreviewControllerAnimator->GetFloat(state.BlendParameterY, 0.0f) : 0.0f;
        ImGui::TextDisabled("2D Delaunay BlendSpace (%s=%.2f, %s=%.2f)",
                            state.BlendParameterX.empty() ? "X" : state.BlendParameterX.c_str(), px,
                            state.BlendParameterY.empty() ? "Y" : state.BlendParameterY.c_str(), py);

        const float w = std::max(140.0f, ImGui::GetContentRegionAvail().x);
        const float h = 150.0f;
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const ImVec2 p1(p0.x + w, p0.y + h);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p0, p1, EditorTheme::ToU32(EditorTheme::BgInput), 4.0f);
        dl->AddRect(p0, p1, EditorTheme::ToU32(EditorTheme::BorderSubtle), 4.0f);

        auto toScreen = [&](glm::vec2 v) -> ImVec2 {
            const float nx = std::clamp((v.x - minP.x) / std::max(1e-4f, maxP.x - minP.x), 0.0f, 1.0f);
            const float ny = std::clamp((v.y - minP.y) / std::max(1e-4f, maxP.y - minP.y), 0.0f, 1.0f);
            return ImVec2(p0.x + nx * w, p1.y - ny * h);
        };
        auto toValue = [&](ImVec2 sp) -> glm::vec2 {
            const float nx = std::clamp((sp.x - p0.x) / std::max(1.0f, w), 0.0f, 1.0f);
            const float ny = std::clamp((p1.y - sp.y) / std::max(1.0f, h), 0.0f, 1.0f);
            return glm::vec2(minP.x + nx * (maxP.x - minP.x), minP.y + ny * (maxP.y - minP.y));
        };

        // Origin crosshairs
        if (minP.x <= 0.0f && maxP.x >= 0.0f) {
            const float ox = toScreen({ 0.0f, 0.0f }).x;
            dl->AddLine(ImVec2(ox, p0.y), ImVec2(ox, p1.y), EditorTheme::ToU32(EditorTheme::BorderStrong));
        }
        if (minP.y <= 0.0f && maxP.y >= 0.0f) {
            const float oy = toScreen({ 0.0f, 0.0f }).y;
            dl->AddLine(ImVec2(p0.x, oy), ImVec2(p1.x, oy), EditorTheme::ToU32(EditorTheme::BorderStrong));
        }

        // Delaunay triangulation preview (either from compiled program or transient CPU BlendSpace2D)
        std::shared_ptr<const BlendSpace2D> bs2d;
        if (m_LastValidProgram) {
            const int32_t sIdx = m_LastValidProgram->FindStateIndex(state.Id);
            if (sIdx >= 0 && static_cast<size_t>(sIdx) < m_LastValidProgram->States.size()) {
                bs2d = m_LastValidProgram->States[sIdx].Blend2D;
            }
        }
        if (!bs2d && !state.BlendPoints.empty()) {
            auto tempBs = std::make_shared<BlendSpace2D>("PlotPreview");
            auto dummyClip = std::make_shared<AnimationClip>("Dummy", 1.0f, 30.0f);
            for (const auto& bp : state.BlendPoints) {
                tempBs->AddPoint(bp.Position, dummyClip, bp.Id);
            }
            bs2d = tempBs;
        }
        if (bs2d) {
            const auto& pts = bs2d->GetPoints();
            for (const auto& tri : bs2d->GetTriangles()) {
                if (tri.A < pts.size() && tri.B < pts.size() && tri.C < pts.size()) {
                    const ImVec2 sa = toScreen(pts[tri.A].Position);
                    const ImVec2 sb = toScreen(pts[tri.B].Position);
                    const ImVec2 sc = toScreen(pts[tri.C].Position);
                    dl->AddTriangle(sa, sb, sc, IM_COL32(72, 136, 190, 210), 1.3f);
                }
            }
            for (const auto& edge : bs2d->GetConvexHullEdges()) {
                if (edge.A < pts.size() && edge.B < pts.size()) {
                    dl->AddLine(toScreen(pts[edge.A].Position), toScreen(pts[edge.B].Position), IM_COL32(96, 185, 235, 220), 1.8f);
                }
            }
        }

        int hoveredIdx = -1;
        float bestDist = 9.0f;
        for (size_t i = 0; i < state.BlendPoints.size(); ++i) {
            const ImVec2 sp = toScreen(state.BlendPoints[i].Position);
            const float dx = io.MousePos.x - sp.x;
            const float dy = io.MousePos.y - sp.y;
            const float d = std::sqrt(dx * dx + dy * dy);
            if (d <= bestDist) {
                bestDist = d;
                hoveredIdx = static_cast<int>(i);
            }
        }

        const bool draggingThisState = (m_DraggingBlendStateId == state.Id && m_DraggingBlendPointIdx >= 0 &&
                                        static_cast<size_t>(m_DraggingBlendPointIdx) < state.BlendPoints.size());

        for (size_t i = 0; i < state.BlendPoints.size(); ++i) {
            const ImVec2 sp = toScreen(state.BlendPoints[i].Position);
            const bool isActivePt = (draggingThisState && m_DraggingBlendPointIdx == static_cast<int>(i)) ||
                                    (!draggingThisState && hoveredIdx == static_cast<int>(i));
            dl->AddCircleFilled(sp, isActivePt ? 6.5f : 5.0f, IM_COL32(80, 210, 255, 255));
            dl->AddCircle(sp, isActivePt ? 6.5f : 5.0f, IM_COL32(14, 16, 20, 255), 0, 1.2f);
            if (isActivePt) {
                dl->AddCircle(sp, 9.0f, EditorTheme::ToU32(EditorTheme::AccentPrimaryHover), 0, 1.6f);
            }
        }

        const ImVec2 cursorPt = toScreen({ px, py });
        dl->AddCircleFilled(cursorPt, 6.0f, IM_COL32(255, 205, 65, 255));
        dl->AddCircle(cursorPt, 8.0f, IM_COL32(255, 235, 140, 220), 0, 1.5f);

        ImGui::InvisibleButton("##BS2DPlot", ImVec2(w, h));
        const bool plotHovered = ImGui::IsItemHovered();
        const bool plotActive = ImGui::IsItemActive();

        if (plotHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hoveredIdx >= 0) {
            m_DraggingBlendStateId = state.Id;
            m_DraggingBlendPointIdx = hoveredIdx;
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && m_DraggingBlendStateId == state.Id) {
            m_DraggingBlendPointIdx = -1;
            m_DraggingBlendStateId.clear();
        }

        const bool stillDraggingPt = (m_DraggingBlendStateId == state.Id && m_DraggingBlendPointIdx >= 0 &&
                                      static_cast<size_t>(m_DraggingBlendPointIdx) < state.BlendPoints.size());
        if (stillDraggingPt && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const glm::vec2 newPos = toValue(io.MousePos);
            auto& pt = state.BlendPoints[static_cast<size_t>(m_DraggingBlendPointIdx)];
            if (std::isfinite(newPos.x) && std::isfinite(newPos.y) && glm::length(newPos - pt.Position) > 1e-4f) {
                pt.Position = newPos;
                pointsChanged = true;
            }
        } else if ((plotHovered || plotActive) && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const glm::vec2 val = toValue(io.MousePos);
            if (!state.BlendParameterX.empty()) SetPreviewControllerParameterFloat(state.BlendParameterX, val.x);
            if (!state.BlendParameterY.empty()) SetPreviewControllerParameterFloat(state.BlendParameterY, val.y);
        }

        const int tooltipIdx = stillDraggingPt ? m_DraggingBlendPointIdx : (plotHovered ? hoveredIdx : -1);
        if (tooltipIdx >= 0 && static_cast<size_t>(tooltipIdx) < state.BlendPoints.size()) {
            const auto& bp = state.BlendPoints[static_cast<size_t>(tooltipIdx)];
            const std::string clipLabel = bp.ClipRef.empty()
                ? "<No Clip>"
                : StripAssetExtension(PathToUtf8(PathFromUtf8(bp.ClipRef).filename()));
            ImGui::BeginTooltip();
            ImGui::Text("%s  (%.2f, %.2f)", clipLabel.c_str(), bp.Position.x, bp.Position.y);
            ImGui::TextDisabled("Drag point to move · Drag empty space to test preview");
            ImGui::EndTooltip();
        }
        return pointsChanged;
    }

    void AnimationStudioPanel::RenderControllerParametersTab() {
        const auto& def = m_ControllerDoc.GetDefinition();
        ImGui::SetNextItemWidth(std::max(80.0f, ImGui::GetContentRegionAvail().x - 156.0f));
        ImGui::InputTextWithHint("##NewParamName", "Param name...", m_NewParamNameBuf, sizeof(m_NewParamNameBuf));
        ImGui::SameLine(0.0f, 4.0f);
        static int s_NewParamType = 0;
        const char* pTypes[] = { "Float", "Int", "Bool", "Trigger" };
        ImGui::SetNextItemWidth(76.0f);
        ImGui::Combo("##NewParamType", &s_NewParamType, pTypes, 4);
        ImGui::SameLine(0.0f, 4.0f);
        if (EditorWidgets::AccentButton(KITE_ICON_PLUS " Add##Param", EditorTheme::AccentPrimary, ImVec2(66.0f, ImGui::GetFrameHeight()))) {
            ParameterDefinition p;
            p.Id = GenerateAnimationId();
            p.Name = m_NewParamNameBuf[0] ? m_NewParamNameBuf : ("Param_" + std::to_string(def.Parameters.size() + 1));
            p.Type = static_cast<AnimatorParameterType>(s_NewParamType);
            if (p.Type == AnimatorParameterType::Float) p.Default = 0.0f;
            else if (p.Type == AnimatorParameterType::Int) p.Default = int32_t(0);
            else p.Default = false;
            AddControllerParameter(p);
        }
        ImGui::Spacing();

        if (def.Parameters.empty()) {
            EditorWidgets::DrawEmptyState(EditorIconId::Controller, "No Parameters",
                                          "Add a Float, Int, Bool, or Trigger parameter to drive transitions.");
            return;
        }

        for (size_t i = 0; i < def.Parameters.size(); ++i) {
            ParameterDefinition p = def.Parameters[i];
            ImGui::PushID(p.Id.c_str());
            const bool selected = (m_ControllerDoc.GetSelection().Kind == ControllerSelectionKind::Parameter &&
                                   m_ControllerDoc.GetSelection().SelectedId == p.Id);
            if (ImGui::Selectable((p.Name + "  [" + ParamTypeLabel(p.Type) + "]").c_str(), selected, ImGuiSelectableFlags_AllowOverlap, ImVec2(std::max(60.0f, ImGui::GetContentRegionAvail().x - 28.0f), 0.0f))) {
                m_ControllerDoc.SelectParameter(p.Id);
            }
            ImGui::SameLine(0.0f, 4.0f);
            if (EditorWidgets::HudIconButton("##DelParam", KITE_ICON_TRASH, false, "Delete Parameter", {}, ImVec2(22.0f, 20.0f))) {
                RemoveControllerParameter(p.Id);
                ImGui::PopID();
                break;
            }
            ImGui::PopID();
        }

        if (m_ControllerDoc.GetSelection().Kind == ControllerSelectionKind::Parameter) {
            const ParameterDefinition* selParam = def.FindParameter(m_ControllerDoc.GetSelection().SelectedId);
            if (selParam) {
                ParameterDefinition p = *selParam;
                ImGui::Spacing();
                if (EditorWidgets::BeginComponentCardSvg("CtrlParamEditCard", "Selected Parameter", EditorIconId::Settings, true)) {
                    if (EditorWidgets::BeginPropertyGrid("##CtrlParamEditGrid", 0.38f)) {
                        EditorWidgets::PropertyRow("Name");
                        char nameBuf[128]{};
                        std::snprintf(nameBuf, sizeof(nameBuf), "%s", p.Name.c_str());
                        const bool pNameEnter = ImGui::InputText("##EditPName", nameBuf, sizeof(nameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
                        if (pNameEnter || ImGui::IsItemDeactivatedAfterEdit()) {
                            p.Name = nameBuf;
                            UpdateControllerParameter(p);
                        }
                        if (p.Type == AnimatorParameterType::Float) {
                            float fDef = std::holds_alternative<float>(p.Default) ? std::get<float>(p.Default) : 0.0f;
                            EditorWidgets::PropertyRow("Default");
                            bool mod = ImGui::DragFloat("##EditPDefF", &fDef, 0.05f);
                            EditorWidgets::PropertyRow("Damping");
                            mod |= ImGui::DragFloat("##EditPDamp", &p.DampingSeconds, 0.01f, 0.0f, 5.0f, "%.2f s");
                            if (mod) {
                                p.Default = fDef;
                                UpdateControllerParameter(p);
                            }
                        } else if (p.Type == AnimatorParameterType::Int) {
                            int iDef = std::holds_alternative<int32_t>(p.Default) ? std::get<int32_t>(p.Default) : 0;
                            EditorWidgets::PropertyRow("Default");
                            if (ImGui::InputInt("##EditPDefI", &iDef)) {
                                p.Default = static_cast<int32_t>(iDef);
                                UpdateControllerParameter(p);
                            }
                        } else if (p.Type == AnimatorParameterType::Bool) {
                            bool bDef = std::holds_alternative<bool>(p.Default) ? std::get<bool>(p.Default) : false;
                            EditorWidgets::PropertyRow("Default");
                            if (ImGui::Checkbox("##EditPDefB", &bDef)) {
                                p.Default = bDef;
                                UpdateControllerParameter(p);
                            }
                        }
                        EditorWidgets::EndPropertyGrid();
                    }
                    EditorWidgets::EndComponentCard();
                }
            }
        }
    }

    void AnimationStudioPanel::RenderControllerInspectorTab() {
        const auto& def = m_ControllerDoc.GetDefinition();
        const auto& sel = m_ControllerDoc.GetSelection();

        auto clipCombo = [&](const char* comboId, std::string& refInOut) -> bool {
            bool changed = false;
            const std::string preview = refInOut.empty() ? "<Select Clip>" : PathToUtf8(PathFromUtf8(refInOut).filename());
            if (ImGui::BeginCombo(comboId, preview.c_str())) {
                for (const auto& cp : m_CompatibleClipPaths) {
                    const std::string cpRef = ToPreferredAssetRef(cp);
                    const bool s = (cpRef == refInOut || PathToUtf8(cp) == refInOut);
                    if (ImGui::Selectable(PathToUtf8(cp.filename()).c_str(), s)) {
                        refInOut = cpRef;
                        changed = true;
                    }
                }
                ImGui::EndCombo();
            }
            return changed;
        };

        auto makeDefaultCondForParam = [](const ParameterDefinition& p) -> ConditionDefinition {
            ConditionDefinition c;
            c.Parameter = p.Id;
            switch (p.Type) {
                case AnimatorParameterType::Float:
                    c.Operator = ConditionOperator::Greater;
                    c.Operand = 0.5f;
                    break;
                case AnimatorParameterType::Int:
                    c.Operator = ConditionOperator::Equal;
                    c.Operand = int32_t(0);
                    break;
                case AnimatorParameterType::Bool:
                    c.Operator = ConditionOperator::IsTrue;
                    c.Operand = true;
                    break;
                case AnimatorParameterType::Trigger:
                    c.Operator = ConditionOperator::Triggered;
                    c.Operand = false;
                    break;
            }
            return c;
        };

        auto renderConditionGroupsEditor = [&](std::vector<ConditionGroupDefinition>& groups, const char* headerText) -> bool {
            bool changed = false;
            ImGui::Separator();
            ImGui::Text("%s", headerText);
            ImGui::SameLine();
            if (ImGui::SmallButton("+ OR Group") && !def.Parameters.empty()) {
                ConditionGroupDefinition grp;
                grp.Conditions.push_back(makeDefaultCondForParam(def.Parameters.front()));
                groups.push_back(std::move(grp));
                changed = true;
            }
            if (def.Parameters.empty()) {
                ImGui::TextDisabled("Add a parameter in the Params tab to create gate conditions.");
            }
            for (size_t gi = 0; gi < groups.size(); ++gi) {
                ImGui::PushID(static_cast<int>(gi));
                if (gi > 0) ImGui::TextDisabled("--- OR ---");
                auto& grp = groups[gi];
                ImGui::Text("Group #%zu", gi + 1);
                ImGui::SameLine();
                if (ImGui::SmallButton("+ AND Cond") && !def.Parameters.empty()) {
                    grp.Conditions.push_back(makeDefaultCondForParam(def.Parameters.front()));
                    changed = true;
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Remove Group")) {
                    groups.erase(groups.begin() + static_cast<ptrdiff_t>(gi));
                    changed = true;
                    ImGui::PopID();
                    break;
                }

                for (size_t ci = 0; ci < grp.Conditions.size(); ++ci) {
                    ImGui::PushID(static_cast<int>(ci));
                    auto& cond = grp.Conditions[ci];
                    const auto* pDef = def.FindParameter(cond.Parameter);
                    if (!pDef) pDef = def.FindParameterByName(cond.Parameter);
                    ImGui::SetNextItemWidth(90.0f);
                    if (ImGui::BeginCombo("##CondP", pDef ? pDef->Name.c_str() : "<Param>")) {
                        for (const auto& p : def.Parameters) {
                            if (ImGui::Selectable(p.Name.c_str(), p.Id == cond.Parameter)) {
                                cond = makeDefaultCondForParam(p);
                                pDef = &p;
                                changed = true;
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(76.0f);
                    if (ImGui::BeginCombo("##CondOp", ConditionOpLabel(cond.Operator))) {
                        for (int opi = 0; opi <= static_cast<int>(ConditionOperator::Triggered); ++opi) {
                            const auto op = static_cast<ConditionOperator>(opi);
                            if (ImGui::Selectable(ConditionOpLabel(op), cond.Operator == op)) {
                                cond.Operator = op;
                                changed = true;
                            }
                        }
                        ImGui::EndCombo();
                    }
                    const bool opUsesOperand = (cond.Operator != ConditionOperator::AlwaysTrue &&
                                                cond.Operator != ConditionOperator::IsTrue &&
                                                cond.Operator != ConditionOperator::IsFalse &&
                                                cond.Operator != ConditionOperator::Triggered);
                    if (pDef && opUsesOperand) {
                        if (pDef->Type == AnimatorParameterType::Float) {
                            ImGui::SameLine();
                            ImGui::SetNextItemWidth(65.0f);
                            float val = std::holds_alternative<float>(cond.Operand) ? std::get<float>(cond.Operand) : 0.0f;
                            if (ImGui::DragFloat("##CondVal", &val, 0.05f)) {
                                cond.Operand = val;
                                changed = true;
                            }
                        } else if (pDef->Type == AnimatorParameterType::Int) {
                            ImGui::SameLine();
                            ImGui::SetNextItemWidth(65.0f);
                            int val = std::holds_alternative<int32_t>(cond.Operand) ? std::get<int32_t>(cond.Operand) : 0;
                            if (ImGui::InputInt("##CondValI", &val)) {
                                cond.Operand = static_cast<int32_t>(val);
                                changed = true;
                            }
                        } else if (pDef->Type == AnimatorParameterType::Bool &&
                                   (cond.Operator == ConditionOperator::Equal || cond.Operator == ConditionOperator::NotEqual)) {
                            ImGui::SameLine();
                            bool bVal = std::holds_alternative<bool>(cond.Operand) ? std::get<bool>(cond.Operand) : true;
                            if (ImGui::Checkbox("##CondValB", &bVal)) {
                                cond.Operand = bVal;
                                changed = true;
                            }
                        }
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("X##DelC")) {
                        grp.Conditions.erase(grp.Conditions.begin() + static_cast<ptrdiff_t>(ci));
                        changed = true;
                        ImGui::PopID();
                        break;
                    }
                    ImGui::PopID();
                }
                ImGui::PopID();
            }
            return changed;
        };

        auto renderNodeTransitionsCard = [&](const AnimationId& nodeId, bool showIncoming) {
            ImGui::Spacing();
            if (!EditorWidgets::BeginComponentCardSvg("CtrlNodeTransCard", "Transitions", EditorIconId::Controller, true)) {
                return;
            }
            if (!def.States.empty() || !def.Conduits.empty()) {
                ImGui::SetNextItemWidth(std::max(100.0f, ImGui::GetContentRegionAvail().x));
                if (ImGui::BeginCombo("##QuickAddTrans", "+ Transition to...")) {
                    for (const auto& other : def.States) {
                        if (other.Id == nodeId) continue;
                        if (ImGui::Selectable(other.Name.c_str())) {
                            TransitionDefinition tr;
                            tr.Id = GenerateAnimationId();
                            tr.FromState = nodeId;
                            tr.ToState = other.Id;
                            tr.CrossfadeSeconds = 0.2f;
                            tr.BlendMode = TransitionBlendMode::Inertialize;
                            if (AddControllerTransition(tr)) {
                                ImGui::EndCombo();
                                EditorWidgets::EndComponentCard();
                                return;
                            }
                        }
                    }
                    for (const auto& conduit : def.Conduits) {
                        if (conduit.Id == nodeId) continue;
                        const std::string lbl = "[Conduit] " + conduit.Name;
                        if (ImGui::Selectable(lbl.c_str())) {
                            TransitionDefinition tr;
                            tr.Id = GenerateAnimationId();
                            tr.FromState = nodeId;
                            tr.ToState = conduit.Id;
                            tr.CrossfadeSeconds = 0.2f;
                            tr.BlendMode = TransitionBlendMode::Inertialize;
                            if (AddControllerTransition(tr)) {
                                ImGui::EndCombo();
                                EditorWidgets::EndComponentCard();
                                return;
                            }
                        }
                    }
                    for (const auto& sub : def.SubStateMachines) {
                        if (sub.Id == nodeId || sub.ParentSubMachineId != m_ActiveSubMachineId) continue;
                        const std::string lbl = "[Sub-FSM] " + sub.Name;
                        if (ImGui::Selectable(lbl.c_str())) {
                            TransitionDefinition tr;
                            tr.Id = GenerateAnimationId();
                            tr.FromState = nodeId;
                            tr.ToState = sub.Id;
                            tr.CrossfadeSeconds = 0.2f;
                            tr.BlendMode = TransitionBlendMode::Inertialize;
                            if (AddControllerTransition(tr)) {
                                ImGui::EndCombo();
                                EditorWidgets::EndComponentCard();
                                return;
                            }
                        }
                    }
                    ImGui::EndCombo();
                }
            }

            std::vector<const TransitionDefinition*> outgoing;
            std::vector<const TransitionDefinition*> incoming;
            for (const auto& tr : def.Transitions) {
                if (!tr.IsAnyState && tr.FromState == nodeId) outgoing.push_back(&tr);
                if (showIncoming && tr.ToState == nodeId) incoming.push_back(&tr);
            }

            auto drawTransList = [&](const char* hdr, const std::vector<const TransitionDefinition*>& list, bool isOutgoing) {
                ImGui::Spacing();
                ImGui::TextColored(EditorTheme::TextSecondary, "%s (%zu)", hdr, list.size());
                if (list.empty()) {
                    ImGui::TextDisabled("  (none)");
                    return;
                }
                for (const TransitionDefinition* tr : list) {
                    const std::string peerName = isOutgoing
                        ? ResolveControllerNodeName(def, tr->ToState)
                        : (tr->IsAnyState ? "Any State" : ResolveControllerNodeName(def, tr->FromState));
                    const std::string condSum = FormatTransitionConditionSummary(def, *tr, 24);
                    const std::string rowLbl = (isOutgoing ? "-> " : "<- ") + peerName + "   " + condSum + "##TrRow_" + tr->Id;
                    if (ImGui::Selectable(rowLbl.c_str(), false, 0, ImVec2(std::max(60.0f, ImGui::GetContentRegionAvail().x), 0.0f))) {
                        m_ControllerDoc.SelectTransition(tr->Id);
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                        const std::string tip = FormatTransitionTooltip(def, *tr);
                        ImGui::SetTooltip("%s", tip.c_str());
                    }
                }
            };
            drawTransList("Outgoing", outgoing, true);
            if (showIncoming) {
                drawTransList("Incoming", incoming, false);
            }
            EditorWidgets::EndComponentCard();
        };

        if (sel.Kind == ControllerSelectionKind::PoseGraphNode) {
            RenderPoseGraphNodeInspector();
            return;
        }

        if (sel.Kind == ControllerSelectionKind::StateAlias) {
            const StateAliasDefinition* aliasPtr = def.FindStateAlias(sel.SelectedId);
            if (!aliasPtr) {
                EditorWidgets::DrawEmptyState(EditorIconId::Controller, "No Node Selected",
                                              "Select a State, Alias, Conduit, or Transition wire in the FSM graph to edit.");
                return;
            }
            StateAliasDefinition alias = *aliasPtr;
            ImGui::TextColored(EditorTheme::CatAnimation, "State Alias: %s", alias.Name.c_str());

            char nameBuf[128]{};
            std::snprintf(nameBuf, sizeof(nameBuf), "%s", alias.Name.c_str());
            const bool nameEnter = ImGui::InputText("Name##CtrlAlias", nameBuf, sizeof(nameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
            bool mod = false;
            if (nameEnter || ImGui::IsItemDeactivatedAfterEdit()) {
                alias.Name = nameBuf;
                mod = true;
            }
            if (ImGui::SmallButton("Delete Alias")) {
                RemoveControllerStateAlias(alias.Id);
                return;
            }
            ImGui::Separator();
            mod |= ImGui::Checkbox("Global (All States)##CtrlAlias", &alias.GlobalAllStates);
            if (!alias.GlobalAllStates) {
                ImGui::Spacing();
                ImGui::TextColored(EditorTheme::TextSecondary, "Member States (%zu):", alias.MemberStateIds.size());
                ImGui::BeginChild("##AliasMemberList", ImVec2(0.0f, 160.0f), true);
                for (const auto& st : def.States) {
                    auto it = std::find(alias.MemberStateIds.begin(), alias.MemberStateIds.end(), st.Id);
                    bool included = (it != alias.MemberStateIds.end());
                    if (ImGui::Checkbox((st.Name + "##AliasMem_" + st.Id).c_str(), &included)) {
                        if (included && it == alias.MemberStateIds.end()) {
                            alias.MemberStateIds.push_back(st.Id);
                        } else if (!included && it != alias.MemberStateIds.end()) {
                            alias.MemberStateIds.erase(it);
                        }
                        mod = true;
                    }
                }
                ImGui::EndChild();
            } else {
                ImGui::TextDisabled("Matches every regular state in the active scope.");
            }
            if (mod) {
                UpdateControllerStateAlias(alias);
            }
            renderNodeTransitionsCard(alias.Id, false);
            return;
        }

        if (sel.Kind == ControllerSelectionKind::Conduit) {
            const ConduitDefinition* conduitPtr = def.FindConduit(sel.SelectedId);
            if (!conduitPtr) {
                EditorWidgets::DrawEmptyState(EditorIconId::Controller, "No Node Selected",
                                              "Select a State, Alias, Conduit, or Transition wire in the FSM graph to edit.");
                return;
            }
            ConduitDefinition conduit = *conduitPtr;
            ImGui::TextColored(EditorTheme::CatAnimation, "Conduit Gate: %s", conduit.Name.c_str());

            char nameBuf[128]{};
            std::snprintf(nameBuf, sizeof(nameBuf), "%s", conduit.Name.c_str());
            const bool nameEnter = ImGui::InputText("Name##CtrlConduit", nameBuf, sizeof(nameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
            bool mod = false;
            if (nameEnter || ImGui::IsItemDeactivatedAfterEdit()) {
                conduit.Name = nameBuf;
                mod = true;
            }
            if (ImGui::SmallButton("Delete Conduit")) {
                RemoveControllerConduit(conduit.Id);
                return;
            }
            mod |= renderConditionGroupsEditor(conduit.ConditionGroups, "Gate Conditions (OR of AND):");
            if (mod) {
                UpdateControllerConduit(conduit);
            }
            renderNodeTransitionsCard(conduit.Id, true);
            return;
        }

        if (sel.Kind == ControllerSelectionKind::SubStateMachine) {
            const SubStateMachineDefinition* subPtr = def.FindSubStateMachine(sel.SelectedId);
            if (!subPtr) {
                EditorWidgets::DrawEmptyState(EditorIconId::Controller, "No Node Selected",
                                              "Select a State, Alias, Conduit, Sub-FSM, or Transition wire in the FSM graph to edit.");
                return;
            }
            SubStateMachineDefinition sub = *subPtr;
            ImGui::TextColored(EditorTheme::CatAnimation, "Sub-State Machine: %s", sub.Name.c_str());

            char nameBuf[128]{};
            std::snprintf(nameBuf, sizeof(nameBuf), "%s", sub.Name.c_str());
            const bool nameEnter = ImGui::InputText("Name##CtrlSubFSM", nameBuf, sizeof(nameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
            bool mod = false;
            if (nameEnter || ImGui::IsItemDeactivatedAfterEdit()) {
                sub.Name = nameBuf;
                mod = true;
            }
            if (EditorWidgets::AccentButton("Open Sub-FSM", EditorTheme::AccentPrimary, ImVec2(106.0f, 0.0f))) {
                EnterSubStateMachine(sub.Id);
                return;
            }
            ImGui::SameLine();
            const bool isScopeEntry = sub.ParentSubMachineId.empty()
                ? (def.EntryStateId == sub.Id)
                : (def.FindSubStateMachine(sub.ParentSubMachineId) &&
                   def.FindSubStateMachine(sub.ParentSubMachineId)->EntryStateId == sub.Id);
            if (isScopeEntry) {
                ImGui::TextColored(EditorTheme::PlayGreen, "[Entry]");
            } else if (ImGui::SmallButton("Set as Entry##CtrlSubEntry")) {
                if (sub.ParentSubMachineId.empty()) {
                    SetControllerEntryState(sub.Id);
                } else if (const auto* parentSub = def.FindSubStateMachine(sub.ParentSubMachineId)) {
                    SubStateMachineDefinition updParent = *parentSub;
                    updParent.EntryStateId = sub.Id;
                    UpdateControllerSubStateMachine(updParent);
                }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Delete Sub-FSM")) {
                RemoveControllerSubStateMachine(sub.Id);
                return;
            }
            ImGui::Separator();

            const std::string entryPreview = sub.EntryStateId.empty()
                ? "<Select Entry Child>"
                : ResolveControllerNodeName(def, sub.EntryStateId);
            if (ImGui::BeginCombo("Entry Child##CtrlSubFSM", entryPreview.c_str())) {
                for (const auto& s : def.States) {
                    if (s.ParentSubMachineId != sub.Id) continue;
                    if (ImGui::Selectable(s.Name.c_str(), sub.EntryStateId == s.Id)) {
                        sub.EntryStateId = s.Id;
                        mod = true;
                    }
                }
                for (const auto& cs : def.SubStateMachines) {
                    if (cs.ParentSubMachineId != sub.Id || cs.Id == sub.Id) continue;
                    const std::string lbl = "[Sub-FSM] " + cs.Name;
                    if (ImGui::Selectable(lbl.c_str(), sub.EntryStateId == cs.Id)) {
                        sub.EntryStateId = cs.Id;
                        mod = true;
                    }
                }
                ImGui::EndCombo();
            }
            if (mod) {
                UpdateControllerSubStateMachine(sub);
            }
            renderNodeTransitionsCard(sub.Id, true);
            return;
        }

        if (sel.Kind == ControllerSelectionKind::State) {
            const StateDefinition* stPtr = def.FindState(sel.SelectedId);
            if (!stPtr) {
                EditorWidgets::DrawEmptyState(EditorIconId::Controller, "No Node Selected",
                                              "Select a State node or Transition wire in the FSM graph to inspect.");
                return;
            }
            StateDefinition st = *stPtr;
            ImGui::TextColored(EditorTheme::CatAnimation, "State: %s", st.Name.c_str());

            char sNameBuf[128]{};
            std::snprintf(sNameBuf, sizeof(sNameBuf), "%s", st.Name.c_str());
            const bool sNameEnter = ImGui::InputText("Name##CtrlSt", sNameBuf, sizeof(sNameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
            if (sNameEnter || ImGui::IsItemDeactivatedAfterEdit()) {
                st.Name = sNameBuf;
                UpdateControllerState(st);
            }

            const SubStateMachineDefinition* parentSubPtr = st.ParentSubMachineId.empty()
                ? nullptr
                : def.FindSubStateMachine(st.ParentSubMachineId);
            const bool isScopeEntry = parentSubPtr
                ? (parentSubPtr->EntryStateId == st.Id)
                : (def.EntryStateId == st.Id);
            if (isScopeEntry) {
                ImGui::TextColored(EditorTheme::PlayGreen, parentSubPtr ? "[Scope Entry]" : "[Entry State]");
            } else if (ImGui::SmallButton(parentSubPtr ? "Set as Scope Entry" : "Set as Entry State")) {
                if (parentSubPtr) {
                    SubStateMachineDefinition updParent = *parentSubPtr;
                    updParent.EntryStateId = st.Id;
                    UpdateControllerSubStateMachine(updParent);
                } else {
                    SetControllerEntryState(st.Id);
                }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Open in Clip Mode")) {
                OpenStateClipInClipMode(st.Id);
            }
            ImGui::SameLine();
            const bool isSolo = (!m_SoloPreviewStateId.empty() && m_SoloPreviewStateId == st.Id);
            if (isSolo) {
                if (EditorWidgets::AccentButton("Exit Solo##CtrlSoloSt", EditorTheme::WarningAmber, ImVec2(72.0f, 0.0f))) {
                    ClearSoloPreviewState();
                }
            } else {
                if (ImGui::SmallButton("Preview State##CtrlSoloSt")) {
                    SetSoloPreviewState(st.Id);
                }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Delete State")) {
                RemoveControllerState(st.Id);
                return;
            }

            if (!def.SubStateMachines.empty()) {
                const std::string scopePreview = parentSubPtr ? parentSubPtr->Name : "Root";
                if (ImGui::BeginCombo("Parent Scope##CtrlSt", scopePreview.c_str())) {
                    if (ImGui::Selectable("Root", st.ParentSubMachineId.empty())) {
                        MoveStateToSubMachine(st.Id, "");
                    }
                    for (const auto& sub : def.SubStateMachines) {
                        if (ImGui::Selectable(sub.Name.c_str(), st.ParentSubMachineId == sub.Id)) {
                            MoveStateToSubMachine(st.Id, sub.Id);
                        }
                    }
                    ImGui::EndCombo();
                }
            }

            int nType = static_cast<int>(st.NodeType);
            const char* types[] = { "Clip", "BlendSpace1D", "BlendSpace2D", "MotionMatching" };
            if (ImGui::Combo("Node Type##CtrlSt", &nType, types, 4)) {
                st.NodeType = static_cast<AnimationNodeType>(nType);
                UpdateControllerState(st);
            }
            bool stChanged = false;
            stChanged |= ImGui::Checkbox("Loop##CtrlSt", &st.Loop);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(80.0f);
            stChanged |= ImGui::DragFloat("Speed##CtrlSt", &st.SpeedMultiplier, 0.05f, 0.0f, 10.0f);

            // Sync Group & Role authoring
            char sgBuf[128]{};
            std::snprintf(sgBuf, sizeof(sgBuf), "%s", st.SyncGroupName.c_str());
            const bool sgEnter = ImGui::InputTextWithHint("Sync Group##CtrlStSG", "e.g. LocomotionFeet", sgBuf, sizeof(sgBuf), ImGuiInputTextFlags_EnterReturnsTrue);
            if (sgEnter || ImGui::IsItemDeactivatedAfterEdit()) {
                if (st.SyncGroupName != sgBuf) {
                    st.SyncGroupName = sgBuf;
                    stChanged = true;
                }
            }
            static const char* kSyncRoleLabels[] = { "AutoHighestWeight", "Leader", "Follower" };
            int stRole = static_cast<int>(st.SyncRole);
            if (ImGui::Combo("Sync Role##CtrlStSR", &stRole, kSyncRoleLabels, 3)) {
                st.SyncRole = static_cast<SyncGroupRole>(stRole);
                stChanged = true;
            }

            // Distance Matching authoring
            static const char* kDistMatchLabels[] = { "None", "ToTarget", "AdvanceByDistance" };
            int dmMode = static_cast<int>(st.DistanceMatchingMode);
            if (ImGui::Combo("Distance Match##CtrlStDM", &dmMode, kDistMatchLabels, 3)) {
                st.DistanceMatchingMode = static_cast<DistanceMatchMode>(dmMode);
                stChanged = true;
            }
            if (st.DistanceMatchingMode != DistanceMatchMode::None) {
                const char* dmParamPreview = st.DistanceMatchParameter.empty()
                    ? "<Select Float Param>"
                    : st.DistanceMatchParameter.c_str();
                if (ImGui::BeginCombo("Distance Param##CtrlStDMP", dmParamPreview)) {
                    for (const auto& p : def.Parameters) {
                        if (p.Type != AnimatorParameterType::Float) continue;
                        const bool selected = (p.Name == st.DistanceMatchParameter || p.Id == st.DistanceMatchParameter);
                        if (ImGui::Selectable(p.Name.c_str(), selected)) {
                            st.DistanceMatchParameter = p.Name;
                            stChanged = true;
                        }
                    }
                    ImGui::EndCombo();
                }
                char dmCurveBuf[128]{};
                std::snprintf(dmCurveBuf, sizeof(dmCurveBuf), "%s", st.DistanceMatchCurveName.c_str());
                const bool dmCurveEnter = ImGui::InputTextWithHint(
                    "Distance Curve##CtrlStDMC", "Distance", dmCurveBuf, sizeof(dmCurveBuf), ImGuiInputTextFlags_EnterReturnsTrue);
                if (dmCurveEnter || ImGui::IsItemDeactivatedAfterEdit()) {
                    if (dmCurveBuf[0] != '\0' && st.DistanceMatchCurveName != dmCurveBuf) {
                        st.DistanceMatchCurveName = dmCurveBuf;
                        stChanged = true;
                    }
                }
                if (st.DistanceMatchingMode == DistanceMatchMode::AdvanceByDistance) {
                    ImGui::SetNextItemWidth(80.0f);
                    if (ImGui::DragFloat("Min Rate##CtrlStDMMin", &st.DistanceMatchMinPlayRate, 0.05f, 0.0f, st.DistanceMatchMaxPlayRate)) {
                        st.DistanceMatchMinPlayRate = std::clamp(st.DistanceMatchMinPlayRate, 0.0f, st.DistanceMatchMaxPlayRate);
                        stChanged = true;
                    }
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(80.0f);
                    if (ImGui::DragFloat("Max Rate##CtrlStDMMax", &st.DistanceMatchMaxPlayRate, 0.05f, std::max(0.05f, st.DistanceMatchMinPlayRate), 10.0f)) {
                        st.DistanceMatchMaxPlayRate = std::max(st.DistanceMatchMaxPlayRate, std::max(0.05f, st.DistanceMatchMinPlayRate));
                        stChanged = true;
                    }
                }
            }

            if (st.NodeType == AnimationNodeType::Clip) {
                stChanged |= clipCombo("Motion Clip##CtrlSt", st.MotionAssetRef);
            } else if (st.NodeType == AnimationNodeType::MotionMatching) {
                {
                    const ControllerLiveTelemetry tel = GetControllerTelemetry();
                    if (tel.HasValidProgram && tel.ActiveStateName != st.Name && m_SoloPreviewStateId != st.Id) {
                        ImGui::TextColored(EditorTheme::WarningAmber, "Preview is in '%s'",
                                           tel.ActiveStateName.empty() ? "-" : tel.ActiveStateName.c_str());
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Preview This State##SoloMM")) {
                            SetSoloPreviewState(st.Id);
                        }
                    }
                }
                const std::string dbPreview = st.MotionAssetRef.empty()
                    ? "<Select PoseSearchDatabase>"
                    : StripAssetExtension(PathToUtf8(PathFromUtf8(st.MotionAssetRef).filename()));
                if (ImGui::BeginCombo("Pose Database##CtrlStMM", dbPreview.c_str())) {
                    for (const auto& dbPath : m_CompatiblePoseDatabasePaths) {
                        const std::string ref = ToPreferredAssetRef(dbPath);
                        const bool s = (ref == st.MotionAssetRef || PathToUtf8(dbPath) == st.MotionAssetRef);
                        if (ImGui::Selectable(StripAssetExtension(PathToUtf8(dbPath.filename())).c_str(), s)) {
                            st.MotionAssetRef = ref;
                            stChanged = true;
                        }
                    }
                    ImGui::EndCombo();
                }

                std::shared_ptr<const PoseSearchDatabase> compiledDb;
                if (m_LastValidProgram) {
                    const int32_t sIdx = m_LastValidProgram->FindStateIndex(st.Id);
                    if (sIdx >= 0 && static_cast<size_t>(sIdx) < m_LastValidProgram->States.size()) {
                        compiledDb = m_LastValidProgram->States[static_cast<size_t>(sIdx)].PoseDatabase;
                    }
                }
                if (compiledDb) {
                    ImGui::TextColored(EditorTheme::PlayGreen, "Compiled: %s · %zu poses · %zu clips",
                                       compiledDb->GetName().c_str(),
                                       compiledDb->GetEntryCount(),
                                       compiledDb->GetClipCount());
                } else if (st.MotionAssetRef.empty()) {
                    ImGui::TextColored(EditorTheme::WarningAmber, "Assign or build a PoseSearchDatabase asset.");
                } else {
                    ImGui::TextColored(EditorTheme::TextMuted, "Database pending compile or invalid.");
                }

                if (EditorWidgets::AccentButton(KITE_ICON_PLUS " Build PoseSearchDatabase...", EditorTheme::AccentPrimary,
                                                ImVec2(std::max(140.0f, ImGui::GetContentRegionAvail().x), 24.0f))) {
                    m_PoseDbTargetStateId = st.Id;
                    m_PoseDbModalInitialized = false;
                    m_PoseDbModalError.clear();
                    m_RequestOpenPoseDbModal = true;
                }
                ImGui::TextDisabled("Use Pose Search Debugger in Live Runtime to steer trajectory.");
            } else {
                // Blend Parameters & BlendPoints + interactive 1D / 2D Plot
                auto floatParamCombo = [&](const char* lbl, std::string& paramName) {
                    if (ImGui::BeginCombo(lbl, paramName.empty() ? "<Select Float>" : paramName.c_str())) {
                        for (const auto& p : def.Parameters) {
                            if (p.Type != AnimatorParameterType::Float) continue;
                            if (ImGui::Selectable(p.Name.c_str(), paramName == p.Name)) {
                                paramName = p.Name;
                                UpdateControllerState(st);
                            }
                        }
                        ImGui::EndCombo();
                    }
                };
                floatParamCombo("Blend Param X##BS", st.BlendParameterX);
                {
                    const ControllerLiveTelemetry tel = GetControllerTelemetry();
                    if (tel.HasValidProgram && tel.ActiveStateName != st.Name && m_SoloPreviewStateId != st.Id) {
                        ImGui::TextColored(EditorTheme::WarningAmber, "Preview is in '%s'",
                                           tel.ActiveStateName.empty() ? "-" : tel.ActiveStateName.c_str());
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Preview This State##SoloBS")) {
                            SetSoloPreviewState(st.Id);
                        }
                    }
                }
                if (st.NodeType == AnimationNodeType::BlendSpace2D) {
                    floatParamCombo("Blend Param Y##BS", st.BlendParameterY);
                    stChanged |= RenderControllerBlendSpace2DPlot(st);
                } else {
                    stChanged |= RenderControllerBlendSpace1DPlot(st);
                }

                if (ImGui::SmallButton("+ Add Blend Point")) {
                    BlendClipDefinition bp;
                    bp.Id = GenerateAnimationId();
                    bp.Value = static_cast<float>(st.BlendPoints.size());
                    bp.Position = { static_cast<float>(st.BlendPoints.size()) * 0.5f, 0.0f };
                    bp.ClipRef = !m_CompatibleClipPaths.empty() ? ToPreferredAssetRef(m_CompatibleClipPaths.front()) : st.MotionAssetRef;
                    st.BlendPoints.push_back(std::move(bp));
                    stChanged = true;
                }
                for (size_t bi = 0; bi < st.BlendPoints.size(); ++bi) {
                    ImGui::PushID(static_cast<int>(bi));
                    auto& bp = st.BlendPoints[bi];
                    if (st.NodeType == AnimationNodeType::BlendSpace1D) {
                        ImGui::SetNextItemWidth(65.0f);
                        stChanged |= ImGui::DragFloat("##BPV", &bp.Value, 0.05f);
                    } else {
                        ImGui::SetNextItemWidth(110.0f);
                        stChanged |= ImGui::DragFloat2("##BPP", glm::value_ptr(bp.Position), 0.05f);
                    }
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(104.0f);
                    stChanged |= clipCombo("##BPC", bp.ClipRef);
                    if (!st.SyncGroupName.empty()) {
                        ImGui::SameLine();
                        static const char* kShortRoles[] = { "Auto", "Leader", "Follower" };
                        int bpRole = static_cast<int>(bp.SyncRole);
                        ImGui::SetNextItemWidth(66.0f);
                        if (ImGui::Combo("##BPRole", &bpRole, kShortRoles, 3)) {
                            bp.SyncRole = static_cast<SyncGroupRole>(bpRole);
                            stChanged = true;
                        }
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("X##DelBP")) {
                        st.BlendPoints.erase(st.BlendPoints.begin() + static_cast<ptrdiff_t>(bi));
                        stChanged = true;
                        ImGui::PopID();
                        break;
                    }
                    ImGui::PopID();
                }
            }
            if (stChanged) {
                UpdateControllerState(st);
            }

            // State Outgoing / Incoming Transitions Card
            renderNodeTransitionsCard(st.Id, true);
            return;
        }

        if (sel.Kind == ControllerSelectionKind::Transition) {
            TransitionDefinition* trFound = nullptr;
            TransitionDefinition trCopy;
            for (const auto& t : def.Transitions) {
                if (t.Id == sel.SelectedId) { trCopy = t; trFound = &trCopy; break; }
            }
            if (!trFound) {
                ImGui::TextDisabled("Select a State node or Transition wire.");
                return;
            }
            const std::string fromName = trCopy.IsAnyState ? "AnyState" : ResolveControllerNodeName(def, trCopy.FromState);
            const std::string toName = ResolveControllerNodeName(def, trCopy.ToState);
            ImGui::TextColored(EditorTheme::CatAnimation, "Transition: %s -> %s",
                               fromName.c_str(), toName.c_str());
            if (ImGui::SmallButton("Delete Transition")) {
                RemoveControllerTransition(trCopy.Id);
                return;
            }
            ImGui::Separator();

            bool mod = false;
            int bMode = static_cast<int>(trCopy.BlendMode);
            const char* bModes[] = { "Crossfade", "Inertialize" };
            if (ImGui::Combo("Blend Mode##CtrlTr", &bMode, bModes, 2)) {
                trCopy.BlendMode = static_cast<TransitionBlendMode>(bMode);
                mod = true;
            }
            mod |= ImGui::DragFloat("Duration (s)##CtrlTr", &trCopy.CrossfadeSeconds, 0.02f, 0.0f, 5.0f, "%.2f");
            mod |= ImGui::InputInt("Priority##CtrlTr", &trCopy.Priority);
            mod |= ImGui::Checkbox("AnyState##CtrlTr", &trCopy.IsAnyState);
            ImGui::SameLine();
            mod |= ImGui::Checkbox("Allow Interruption##CtrlTr", &trCopy.AllowInterruption);
            if (trCopy.IsAnyState) {
                mod |= ImGui::Checkbox("Can Transition To Self##CtrlTr", &trCopy.CanTransitionToSelf);
            }
            mod |= ImGui::Checkbox("Has Exit Time##CtrlTr", &trCopy.HasExitTime);
            if (trCopy.HasExitTime) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(75.0f);
                mod |= ImGui::SliderFloat("ExitPhase##CtrlTr", &trCopy.ExitPhase, 0.0f, 1.0f, "%.2f");
            }

            // OR-of-AND ConditionGroups authoring
            if (trCopy.ConditionGroups.empty() && !trCopy.AllConditions.empty()) {
                ImGui::Separator();
                ImGui::TextColored(EditorTheme::WarningAmber, "Legacy Conditions (%zu)", trCopy.AllConditions.size());
                ImGui::SameLine();
                if (ImGui::SmallButton("Migrate to Condition Groups")) {
                    ConditionGroupDefinition grp;
                    grp.Conditions = std::move(trCopy.AllConditions);
                    trCopy.AllConditions.clear();
                    trCopy.ConditionGroups.push_back(std::move(grp));
                    mod = true;
                }
            }

            mod |= renderConditionGroupsEditor(trCopy.ConditionGroups, "Condition Groups (OR of AND):");

            if (mod) {
                UpdateControllerTransition(trCopy);
            }
            return;
        }

        EditorWidgets::DrawEmptyState(EditorIconId::Controller, "No Node Selected",
                                      "Select a State, Alias, Conduit, or Transition wire in the FSM graph to edit.");
    }

    void AnimationStudioPanel::RenderControllerMasksTab() {
        const auto& def = m_ControllerDoc.GetDefinition();
        ImGui::SetNextItemWidth(std::max(80.0f, ImGui::GetContentRegionAvail().x - 76.0f));
        ImGui::InputTextWithHint("##NewMaskName", "Mask name...", m_NewMaskNameBuf, sizeof(m_NewMaskNameBuf));
        ImGui::SameLine(0.0f, 4.0f);
        if (EditorWidgets::AccentButton(KITE_ICON_PLUS " Mask##AddMask", EditorTheme::AccentPrimary, ImVec2(70.0f, ImGui::GetFrameHeight()))) {
            AvatarMaskDefinition m;
            m.Id = GenerateAnimationId();
            m.Name = m_NewMaskNameBuf[0] ? m_NewMaskNameBuf : ("Mask_" + std::to_string(def.Masks.size() + 1));
            m.DefaultIncluded = false;
            AddControllerMask(m);
        }
        ImGui::Spacing();

        if (def.Masks.empty()) {
            EditorWidgets::DrawEmptyState(EditorIconId::Joint, "No Avatar Masks",
                                          "Create a mask to isolate bones for layered blending or actions.");
            return;
        }

        for (const auto& m : def.Masks) {
            const bool sel = (m.Id == m_SelectedMaskId);
            if (ImGui::Selectable((m.Name + "##M_" + m.Id).c_str(), sel)) {
                m_SelectedMaskId = m.Id;
            }
        }

        const AvatarMaskDefinition* curPtr = m_SelectedMaskId.empty() ? nullptr : def.FindMask(m_SelectedMaskId);
        if (!curPtr && !def.Masks.empty()) {
            curPtr = &def.Masks.front();
            m_SelectedMaskId = curPtr->Id;
        }
        if (!curPtr) return;

        AvatarMaskDefinition cur = *curPtr;
        ImGui::Spacing();
        if (EditorWidgets::BeginComponentCardSvg("CtrlMaskEditCard", "Selected Mask", EditorIconId::Joint, true)) {
            if (EditorWidgets::BeginPropertyGrid("##CtrlMaskEditGrid", 0.44f)) {
                EditorWidgets::PropertyRow("Default Included");
                bool changed = ImGui::Checkbox("##MaskDef", &cur.DefaultIncluded);
                EditorWidgets::EndPropertyGrid();
                if (m_Skeleton) {
                    ImGui::Spacing();
                    ImGui::TextColored(EditorTheme::TextSecondary, "Joint Checklist (%zu bones)", m_Skeleton->GetBoneCount());
                    ImGui::SetNextItemWidth(std::max(80.0f, ImGui::GetContentRegionAvail().x));
                    ImGui::InputTextWithHint("##MaskBoneFilter", "Filter bones...", m_MaskBoneFilterBuf, sizeof(m_MaskBoneFilterBuf));
                    if (ImGui::SmallButton("All##MaskAll")) {
                        SetControllerMaskAllWeights(cur.Id, 1.0f);
                        EditorWidgets::EndComponentCard();
                        return;
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    if (ImGui::SmallButton("None##MaskNone")) {
                        SetControllerMaskAllWeights(cur.Id, 0.0f);
                        EditorWidgets::EndComponentCard();
                        return;
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    if (ImGui::SmallButton("Invert##MaskInvert")) {
                        InvertControllerMaskWeights(cur.Id);
                        EditorWidgets::EndComponentCard();
                        return;
                    }

                    std::string filterLow(m_MaskBoneFilterBuf);
                    std::transform(filterLow.begin(), filterLow.end(), filterLow.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    const auto& bones = m_Skeleton->GetBones();
                    std::vector<int> depths(bones.size(), 0);
                    auto computeDepth = [&](size_t idx) -> int {
                        int d = 0;
                        int p = bones[idx].ParentID;
                        int guard = 0;
                        while (p >= 0 && static_cast<size_t>(p) < bones.size() && guard++ < 64) {
                            ++d;
                            p = bones[static_cast<size_t>(p)].ParentID;
                        }
                        return d;
                    };
                    for (size_t bi = 0; bi < bones.size(); ++bi) {
                        depths[bi] = computeDepth(bi);
                    }

                    ImGui::BeginChild("##MaskJointList", ImVec2(0.0f, 220.0f), true);
                    for (size_t bi = 0; bi < bones.size(); ++bi) {
                        const auto& bone = bones[bi];
                        if (!filterLow.empty()) {
                            std::string bLow = bone.Name;
                            std::transform(bLow.begin(), bLow.end(), bLow.begin(),
                                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                            if (bLow.find(filterLow) == std::string::npos) continue;
                        }
                        ImGui::PushID(static_cast<int>(bi));
                        const float indentPx = filterLow.empty() ? std::min(64.0f, static_cast<float>(depths[bi]) * 10.0f) : 0.0f;
                        if (indentPx > 0.0f) ImGui::Indent(indentPx);
                        auto it = std::find_if(cur.BoneWeights.begin(), cur.BoneWeights.end(),
                            [&](const AvatarMaskWeight& bw) { return bw.BoneName == bone.Name; });
                        bool included = (it != cur.BoneWeights.end()) ? (it->Weight > 0.5f) : cur.DefaultIncluded;
                        if (ImGui::Checkbox(bone.Name.c_str(), &included)) {
                            if (it != cur.BoneWeights.end()) {
                                it->Weight = included ? 1.0f : 0.0f;
                            } else {
                                cur.BoneWeights.push_back({ bone.Name, included ? 1.0f : 0.0f });
                            }
                            changed = true;
                        }
                        if (ImGui::BeginPopupContextItem("##MaskBoneCtx")) {
                            if (ImGui::MenuItem("Include Branch")) {
                                SetControllerMaskBranchWeight(cur.Id, bone.Name, 1.0f);
                                ImGui::EndPopup();
                                if (indentPx > 0.0f) ImGui::Unindent(indentPx);
                                ImGui::PopID();
                                ImGui::EndChild();
                                EditorWidgets::EndComponentCard();
                                return;
                            }
                            if (ImGui::MenuItem("Exclude Branch")) {
                                SetControllerMaskBranchWeight(cur.Id, bone.Name, 0.0f);
                                ImGui::EndPopup();
                                if (indentPx > 0.0f) ImGui::Unindent(indentPx);
                                ImGui::PopID();
                                ImGui::EndChild();
                                EditorWidgets::EndComponentCard();
                                return;
                            }
                            ImGui::EndPopup();
                        }
                        const float btnRightX = std::max(140.0f, ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - 56.0f);
                        ImGui::SameLine(btnRightX);
                        if (ImGui::SmallButton("+Br##IncBr")) {
                            SetControllerMaskBranchWeight(cur.Id, bone.Name, 1.0f);
                            if (indentPx > 0.0f) ImGui::Unindent(indentPx);
                            ImGui::PopID();
                            ImGui::EndChild();
                            EditorWidgets::EndComponentCard();
                            return;
                        }
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Include bone & all children");
                        ImGui::SameLine(0.0f, 2.0f);
                        if (ImGui::SmallButton("-Br##ExcBr")) {
                            SetControllerMaskBranchWeight(cur.Id, bone.Name, 0.0f);
                            if (indentPx > 0.0f) ImGui::Unindent(indentPx);
                            ImGui::PopID();
                            ImGui::EndChild();
                            EditorWidgets::EndComponentCard();
                            return;
                        }
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Exclude bone & all children");
                        if (indentPx > 0.0f) ImGui::Unindent(indentPx);
                        ImGui::PopID();
                    }
                    ImGui::EndChild();
                }
                if (changed) {
                    UpdateControllerMask(cur);
                }
            }
            ImGui::Spacing();
            if (ImGui::SmallButton("Delete Mask")) {
                RemoveControllerMask(cur.Id);
                EditorWidgets::EndComponentCard();
                return;
            }
            EditorWidgets::EndComponentCard();
        }
    }

    void AnimationStudioPanel::RenderControllerLayersTab() {
        const auto& def = m_ControllerDoc.GetDefinition();
        ImGui::SetNextItemWidth(std::max(80.0f, ImGui::GetContentRegionAvail().x - 78.0f));
        ImGui::InputTextWithHint("##NewLayerName", "Layer name...", m_NewLayerNameBuf, sizeof(m_NewLayerNameBuf));
        ImGui::SameLine(0.0f, 4.0f);
        if (EditorWidgets::AccentButton(KITE_ICON_PLUS " Layer##AddLayer", EditorTheme::AccentPrimary, ImVec2(72.0f, ImGui::GetFrameHeight()))) {
            AnimationLayerDefinition l;
            l.Id = GenerateAnimationId();
            l.Name = m_NewLayerNameBuf[0] ? m_NewLayerNameBuf : ("Layer_" + std::to_string(def.Layers.size() + 1));
            l.Mode = AnimationLayerMode::Override;
            l.DefaultWeight = 1.0f;
            if (!m_CompatibleClipPaths.empty()) l.ClipRef = ToPreferredAssetRef(m_CompatibleClipPaths.front());
            AddControllerLayer(l);
        }
        ImGui::Spacing();

        if (def.Layers.empty()) {
            EditorWidgets::DrawEmptyState(EditorIconId::Animation, "No Layers",
                                          "Add override or additive layers to compose animations.");
            return;
        }

        for (size_t i = 0; i < def.Layers.size(); ++i) {
            const auto& l = def.Layers[i];
            ImGui::PushID(l.Id.c_str());
            if (ImGui::Selectable((std::to_string(i) + ": " + l.Name + "  [" + LayerModeLabel(l.Mode) + "]").c_str(), l.Id == m_SelectedLayerId, ImGuiSelectableFlags_AllowOverlap, ImVec2(std::max(60.0f, ImGui::GetContentRegionAvail().x - 54.0f), 0.0f))) {
                m_SelectedLayerId = l.Id;
            }
            ImGui::SameLine(0.0f, 2.0f);
            if (i > 0 && EditorWidgets::HudIconButton("##LayerUp", KITE_ICON_CHEVRON_UP, false, "Move Up", {}, ImVec2(22.0f, 20.0f))) {
                ReorderControllerLayers(i, i - 1);
                ImGui::PopID();
                return;
            }
            ImGui::SameLine(0.0f, 2.0f);
            if (i + 1 < def.Layers.size() && EditorWidgets::HudIconButton("##LayerDown", KITE_ICON_CHEVRON_DOWN, false, "Move Down", {}, ImVec2(22.0f, 20.0f))) {
                ReorderControllerLayers(i, i + 1);
                ImGui::PopID();
                return;
            }
            ImGui::PopID();
        }

        const AnimationLayerDefinition* curPtr = m_SelectedLayerId.empty() ? nullptr : def.FindLayer(m_SelectedLayerId);
        if (!curPtr && !def.Layers.empty()) {
            curPtr = &def.Layers.front();
            m_SelectedLayerId = curPtr->Id;
        }
        if (!curPtr) return;

        AnimationLayerDefinition l = *curPtr;
        ImGui::Spacing();
        if (EditorWidgets::BeginComponentCardSvg("CtrlLayerEditCard", "Selected Layer", EditorIconId::Animation, true)) {
            bool mod = false;
            if (EditorWidgets::BeginPropertyGrid("##CtrlLayerEditGrid", 0.40f)) {
                EditorWidgets::PropertyRow("Blend Mode");
                int lMode = static_cast<int>(l.Mode);
                const char* lModes[] = { "Override", "Additive" };
                if (ImGui::Combo("##LayerMode", &lMode, lModes, 2)) {
                    l.Mode = static_cast<AnimationLayerMode>(lMode);
                    mod = true;
                }
                EditorWidgets::PropertyRow("Default Weight");
                mod |= EditorWidgets::CleanSliderFloat("##LayerDefW", &l.DefaultWeight, 0.0f, 1.0f, "%.2f");
                EditorWidgets::PropertyRow("Weight Param");
                if (ImGui::BeginCombo("##LayerWeightParam", l.WeightParameter.empty() ? "<Fixed Default>" : l.WeightParameter.c_str())) {
                    if (ImGui::Selectable("<Fixed Default>", l.WeightParameter.empty())) {
                        l.WeightParameter.clear();
                        mod = true;
                    }
                    for (const auto& p : def.Parameters) {
                        if (p.Type != AnimatorParameterType::Float) continue;
                        if (ImGui::Selectable(p.Name.c_str(), l.WeightParameter == p.Name)) {
                            l.WeightParameter = p.Name;
                            mod = true;
                        }
                    }
                    ImGui::EndCombo();
                }
                EditorWidgets::PropertyRow("Avatar Mask");
                const auto* maskDef = l.MaskId.empty() ? nullptr : def.FindMask(l.MaskId);
                if (ImGui::BeginCombo("##LayerMask", maskDef ? maskDef->Name.c_str() : "<Whole Body>")) {
                    if (ImGui::Selectable("<Whole Body>", l.MaskId.empty())) {
                        l.MaskId.clear();
                        mod = true;
                    }
                    for (const auto& m : def.Masks) {
                        if (ImGui::Selectable(m.Name.c_str(), l.MaskId == m.Id)) {
                            l.MaskId = m.Id;
                            mod = true;
                        }
                    }
                    ImGui::EndCombo();
                }
                EditorWidgets::PropertyRow("Clip");
                if (ImGui::BeginCombo("##LayerClip", l.ClipRef.empty() ? "<None>" : StripAssetExtension(PathToUtf8(PathFromUtf8(l.ClipRef).filename())).c_str())) {
                    for (const auto& cp : m_CompatibleClipPaths) {
                        const std::string ref = ToPreferredAssetRef(cp);
                        if (ImGui::Selectable(StripAssetExtension(PathToUtf8(cp.filename())).c_str(), ref == l.ClipRef)) {
                            l.ClipRef = ref;
                            mod = true;
                        }
                    }
                    ImGui::EndCombo();
                }
                if (l.Mode == AnimationLayerMode::Additive) {
                    EditorWidgets::PropertyRow("Ref Clip");
                    if (ImGui::BeginCombo("##LayerRefClip", l.ReferencePoseClipRef.empty() ? "<Rig Bind Pose>" : StripAssetExtension(PathToUtf8(PathFromUtf8(l.ReferencePoseClipRef).filename())).c_str())) {
                        if (ImGui::Selectable("<Rig Bind Pose>", l.ReferencePoseClipRef.empty())) {
                            l.ReferencePoseClipRef.clear();
                            mod = true;
                        }
                        for (const auto& cp : m_CompatibleClipPaths) {
                            const std::string ref = ToPreferredAssetRef(cp);
                            if (ImGui::Selectable(StripAssetExtension(PathToUtf8(cp.filename())).c_str(), ref == l.ReferencePoseClipRef)) {
                                l.ReferencePoseClipRef = ref;
                                mod = true;
                            }
                        }
                        ImGui::EndCombo();
                    }
                }
                EditorWidgets::PropertyRow("Max LOD");
                int maxLod = static_cast<int>(l.MaxLOD);
                if (ImGui::SliderInt("##LayerMaxLOD", &maxLod, 0, 255)) {
                    l.MaxLOD = static_cast<uint8_t>(std::clamp(maxLod, 0, 255));
                    mod = true;
                }
                EditorWidgets::EndPropertyGrid();
            }
            if (mod) {
                UpdateControllerLayer(l);
            }
            ImGui::Spacing();
            if (ImGui::SmallButton("Delete Layer")) {
                RemoveControllerLayer(l.Id);
                EditorWidgets::EndComponentCard();
                return;
            }
            EditorWidgets::EndComponentCard();
        }

        const bool hasPoseNodes = !m_ControllerDoc.GetDefinition().PoseGraphNodes.empty();
        if (EditorWidgets::BeginComponentCardSvg("CtrlPoseVMCard", "PoseVM Nodes", EditorIconId::Settings, hasPoseNodes)) {
            static const char* kPoseVMNodeTypes[] = {
                "EvaluateSlot",
                "InvokeLinkedLayer",
                "ExecuteRigGraph",
                "SaveCachedPose",
                "UseCachedPose",
                "BlendByBool",
                "BlendByInt",
                "SelectPoseByEnum",
                "ApplyOffsetRootBone",
                "ApplyLocomotionWarping",
                "ApplyFootIK",
                "ApplyLookAtIK",
                "ApplyHandIK",
                "ApplyChainIK",
                "ApplySpringBones"
            };
            for (size_t pi = 0; pi < std::size(kPoseVMNodeTypes); ++pi) {
                if ((pi % 2) == 1) ImGui::SameLine();
                const std::string btn = std::string("+ ") + kPoseVMNodeTypes[pi] + "##PVMPal";
                if (ImGui::SmallButton(btn.c_str())) {
                    AddControllerPoseGraphNode(kPoseVMNodeTypes[pi], kPoseVMNodeTypes[pi],
                                                 std::string(kPoseVMNodeTypes[pi]) == "EvaluateSlot" ? "DefaultSlot" : "");
                }
            }
            const auto& nodes = m_ControllerDoc.GetDefinition().PoseGraphNodes;
            ImGui::Spacing();
            ImGui::TextColored(EditorTheme::TextSecondary, "PoseGraph Nodes: %zu  ·  LayerInterfaces: %zu",
                               nodes.size(), m_ControllerDoc.GetDefinition().LayerInterfaces.size());
            if (!m_ControllerDoc.GetDefinition().ImplementsInterfaceName.empty()) {
                ImGui::TextDisabled("Implements Interface: %s",
                                    m_ControllerDoc.GetDefinition().ImplementsInterfaceName.c_str());
            }

            if (!nodes.empty()) {
                if (m_SelectedPoseNodeIdx >= static_cast<int>(nodes.size())) {
                    m_SelectedPoseNodeIdx = static_cast<int>(nodes.size()) - 1;
                }
                ImGui::Spacing();
                for (size_t ni = 0; ni < nodes.size(); ++ni) {
                    const auto& n = nodes[ni];
                    ImGui::PushID(static_cast<int>(ni));
                    const std::string rowLbl = std::to_string(ni) + ": " + n.Name + "  [" + n.NodeType + "]";
                    if (ImGui::Selectable(rowLbl.c_str(), m_SelectedPoseNodeIdx == static_cast<int>(ni),
                                          ImGuiSelectableFlags_AllowOverlap,
                                          ImVec2(std::max(60.0f, ImGui::GetContentRegionAvail().x - 76.0f), 0.0f))) {
                        m_SelectedPoseNodeIdx = static_cast<int>(ni);
                    }
                    ImGui::SameLine(0.0f, 2.0f);
                    ImGui::BeginDisabled(ni == 0);
                    if (EditorWidgets::HudIconButton("##PVMUp", KITE_ICON_CHEVRON_UP, false, "Move Up", {}, ImVec2(22.0f, 20.0f))) {
                        ReorderControllerPoseGraphNodes(ni, ni - 1);
                        ImGui::EndDisabled();
                        ImGui::PopID();
                        EditorWidgets::EndComponentCard();
                        return;
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine(0.0f, 2.0f);
                    ImGui::BeginDisabled(ni + 1 >= nodes.size());
                    if (EditorWidgets::HudIconButton("##PVMDown", KITE_ICON_CHEVRON_DOWN, false, "Move Down", {}, ImVec2(22.0f, 20.0f))) {
                        ReorderControllerPoseGraphNodes(ni, ni + 1);
                        ImGui::EndDisabled();
                        ImGui::PopID();
                        EditorWidgets::EndComponentCard();
                        return;
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine(0.0f, 2.0f);
                    if (EditorWidgets::HudIconButton("##PVMDel", KITE_ICON_TRASH, false, "Delete Node", {}, ImVec2(22.0f, 20.0f))) {
                        RemoveControllerPoseGraphNode(ni);
                        ImGui::PopID();
                        EditorWidgets::EndComponentCard();
                        return;
                    }
                    ImGui::PopID();
                }

                if (m_SelectedPoseNodeIdx >= 0 && static_cast<size_t>(m_SelectedPoseNodeIdx) < nodes.size()) {
                    const size_t editIdx = static_cast<size_t>(m_SelectedPoseNodeIdx);
                    PoseGraphNodeDefinition edit = nodes[editIdx];
                    bool editMod = false;
                    ImGui::Spacing();
                    if (EditorWidgets::BeginPropertyGrid("##PVMEditGrid", 0.40f)) {
                        auto textRow = [&](const char* label, const char* id, const char* hint, std::string& field) {
                            EditorWidgets::PropertyRow(label);
                            char buf[256]{};
                            std::snprintf(buf, sizeof(buf), "%s", field.c_str());
                            const bool enter = ImGui::InputTextWithHint(id, hint, buf, sizeof(buf), ImGuiInputTextFlags_EnterReturnsTrue);
                            if (enter || ImGui::IsItemDeactivatedAfterEdit()) {
                                if (field != buf) {
                                    field = buf;
                                    editMod = true;
                                }
                            }
                        };
                        textRow("Name", "##PVMName", "Node name...", edit.Name);
                        textRow("TargetRef", "##PVMTarget", "Slot / RigGraph / Target...", edit.TargetRef);
                        textRow("Param Name", "##PVMParam", "Optional parameter...", edit.ParameterName);
                        textRow("Cache Name", "##PVMCache", "Optional cache name...", edit.CacheName);
                        EditorWidgets::PropertyRow("Blend Time");
                        editMod |= ImGui::DragFloat("##PVMBlend", &edit.BlendTimeSeconds, 0.02f, 0.0f, 5.0f, "%.2f s");
                        EditorWidgets::PropertyRow("Max LOD");
                        int maxLod = static_cast<int>(edit.MaxLOD);
                        if (ImGui::SliderInt("##PVMMaxLOD", &maxLod, 0, 255)) {
                            edit.MaxLOD = static_cast<uint8_t>(std::clamp(maxLod, 0, 255));
                            editMod = true;
                        }
                        EditorWidgets::EndPropertyGrid();
                    }
                    if (editMod) {
                        UpdateControllerPoseGraphNode(editIdx, edit);
                    }
                }
            }
            EditorWidgets::EndComponentCard();
        }
    }

    void AnimationStudioPanel::RenderControllerActionsTab() {
        const auto& def = m_ControllerDoc.GetDefinition();
        ImGui::SetNextItemWidth(std::max(80.0f, ImGui::GetContentRegionAvail().x - 84.0f));
        ImGui::InputTextWithHint("##NewActName", "Action name...", m_NewActionNameBuf, sizeof(m_NewActionNameBuf));
        ImGui::SameLine(0.0f, 4.0f);
        if (EditorWidgets::AccentButton(KITE_ICON_PLUS " Action##AddAct", EditorTheme::AccentPrimary, ImVec2(78.0f, ImGui::GetFrameHeight()))) {
            OneShotActionDefinition a;
            a.Id = GenerateAnimationId();
            a.Name = m_NewActionNameBuf[0] ? m_NewActionNameBuf : ("Action_" + std::to_string(def.Actions.size() + 1));
            a.FadeMode = TransitionBlendMode::Inertialize;
            if (!m_CompatibleClipPaths.empty()) a.ClipRef = ToPreferredAssetRef(m_CompatibleClipPaths.front());
            AddControllerAction(a);
        }
        ImGui::Spacing();

        if (def.Actions.empty()) {
            EditorWidgets::DrawEmptyState(EditorIconId::Play, "No One-Shot Actions",
                                          "Add an action to trigger layered or inertialized clips on demand.");
            return;
        }

        for (const auto& a : def.Actions) {
            if (ImGui::Selectable((a.Name + "  [" + BlendModeLabel(a.FadeMode) + "]").c_str(), a.Id == m_SelectedActionId)) {
                m_SelectedActionId = a.Id;
            }
        }

        const OneShotActionDefinition* curPtr = m_SelectedActionId.empty() ? nullptr : def.FindAction(m_SelectedActionId);
        if (!curPtr && !def.Actions.empty()) {
            curPtr = &def.Actions.front();
            m_SelectedActionId = curPtr->Id;
        }
        if (!curPtr) return;

        OneShotActionDefinition a = *curPtr;
        ImGui::Spacing();
        if (EditorWidgets::BeginComponentCardSvg("CtrlActionEditCard", "Selected Action", EditorIconId::Play, true)) {
            bool mod = false;
            if (EditorWidgets::BeginPropertyGrid("##CtrlActionEditGrid", 0.38f)) {
                EditorWidgets::PropertyRow("Fade Mode");
                int fMode = static_cast<int>(a.FadeMode);
                const char* fModes[] = { "Crossfade", "Inertialize" };
                if (ImGui::Combo("##ActFadeMode", &fMode, fModes, 2)) {
                    a.FadeMode = static_cast<TransitionBlendMode>(fMode);
                    mod = true;
                }
                EditorWidgets::PropertyRow("Priority");
                mod |= ImGui::InputInt("##ActPriority", &a.Priority);
                EditorWidgets::PropertyRow("Fade In");
                mod |= ImGui::DragFloat("##ActFadeIn", &a.FadeInSeconds, 0.02f, 0.0f, 3.0f, "%.2f s");
                EditorWidgets::PropertyRow("Fade Out");
                mod |= ImGui::DragFloat("##ActFadeOut", &a.FadeOutSeconds, 0.02f, 0.0f, 3.0f, "%.2f s");
                EditorWidgets::PropertyRow("Mask");
                const auto* maskDef = a.MaskId.empty() ? nullptr : def.FindMask(a.MaskId);
                if (ImGui::BeginCombo("##ActMask", maskDef ? maskDef->Name.c_str() : "<Whole Body>")) {
                    if (ImGui::Selectable("<Whole Body>", a.MaskId.empty())) { a.MaskId.clear(); mod = true; }
                    for (const auto& m : def.Masks) {
                        if (ImGui::Selectable(m.Name.c_str(), a.MaskId == m.Id)) { a.MaskId = m.Id; mod = true; }
                    }
                    ImGui::EndCombo();
                }
                EditorWidgets::PropertyRow("Clip");
                if (ImGui::BeginCombo("##ActClip", a.ClipRef.empty() ? "<None>" : StripAssetExtension(PathToUtf8(PathFromUtf8(a.ClipRef).filename())).c_str())) {
                    for (const auto& cp : m_CompatibleClipPaths) {
                        const std::string ref = ToPreferredAssetRef(cp);
                        if (ImGui::Selectable(StripAssetExtension(PathToUtf8(cp.filename())).c_str(), ref == a.ClipRef)) { a.ClipRef = ref; mod = true; }
                    }
                    ImGui::EndCombo();
                }
                EditorWidgets::EndPropertyGrid();
            }
            if (mod) {
                UpdateControllerAction(a);
            }
            ImGui::Spacing();
            if (EditorWidgets::AccentButton("Test Play", EditorTheme::AccentPrimary, ImVec2(92.0f, 24.0f))) {
                TriggerPreviewControllerAction(a.Name);
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (ImGui::SmallButton("Delete Action")) {
                RemoveControllerAction(a.Id);
                EditorWidgets::EndComponentCard();
                return;
            }
            EditorWidgets::EndComponentCard();
        }
    }

    void AnimationStudioPanel::RenderControllerTelemetrySection() {
        const auto& def = m_ControllerDoc.GetDefinition();
        const ControllerLiveTelemetry tel = GetControllerTelemetry();
        const float paneW = ImGui::GetContentRegionAvail().x;
        const ImVec2 startPos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 32.0f;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        ImFont* smallFont = ImGuiLayer::GetSmallFont() ? ImGuiLayer::GetSmallFont() : ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();

        // Clean 32px header matching DrawStudioPaneShell in RenderWorkspaceContents
        const char* hdr = "Live Runtime";
        const ImVec2 hSz = boldFont->CalcTextSizeA(fontSize, FLT_MAX, -1.0f, hdr);
        dl->AddText(boldFont, fontSize, ImVec2(startPos.x + 12.0f, startPos.y + (kHeaderH - hSz.y) * 0.5f),
                    EditorTheme::ToU32(EditorTheme::TextPrimary), hdr);

        const char* statusTxt = !m_ControllerErrors.empty() ? "Error" : (tel.HasValidProgram ? "Compiled" : "Idle");
        const ImVec4 statusCol = !m_ControllerErrors.empty() ? EditorTheme::StopRed : (tel.HasValidProgram ? EditorTheme::PlayGreen : EditorTheme::TextMuted);
        const float statusTextW = ImGui::CalcTextSize(statusTxt).x;
        ImGui::SetCursorPos(ImVec2(std::max(110.0f, paneW - statusTextW - 26.0f), (kHeaderH - 22.0f) * 0.5f));
        DrawStudioMetricPill(nullptr, statusTxt, &statusCol);

        ImGui::SetCursorPos(ImVec2(10.0f, kHeaderH + 8.0f));
        ImGui::BeginChild("##CtrlLiveRuntimeBody", ImVec2(std::max(40.0f, paneW - 20.0f), std::max(40.0f, ImGui::GetContentRegionAvail().y - 10.0f)), false);

        if (!m_ControllerErrors.empty()) {
            for (size_t ei = 0; ei < m_ControllerErrors.size(); ++ei) {
                const std::string bid = "##CtrlErr_" + std::to_string(ei);
                EditorWidgets::DrawValidationBadge(bid.c_str(), EditorWidgets::ValidationSeverity::Error, m_ControllerErrors[ei].c_str());
            }
            ImGui::Spacing();
        }

        // Active State card well with Warm Amber phase bar
        if (tel.HasValidProgram) {
            const ImVec2 wMin = ImGui::GetCursorScreenPos();
            const float ww = std::max(40.0f, ImGui::GetContentRegionAvail().x);
            const bool blending = (tel.IsTransitioning || tel.IsInertializing);
            const float wh = blending ? 62.0f : 44.0f;
            ImGui::Dummy(ImVec2(ww, wh));
            ImDrawList* bdl = ImGui::GetWindowDrawList();
            EditorWidgets::DrawRecessedWell(bdl, wMin, ImVec2(wMin.x + ww, wMin.y + wh), 5.0f, false, false);
            const char* stateLbl = tel.ActiveStateName.empty() ? "-" : tel.ActiveStateName.c_str();
            bdl->AddText(boldFont, fontSize, ImVec2(wMin.x + 10.0f, wMin.y + 7.0f),
                         EditorTheme::ToU32(EditorTheme::TextPrimary), stateLbl);
            char phBuf[24];
            std::snprintf(phBuf, sizeof(phBuf), "%.0f%%", std::clamp(tel.NormalizedPhase, 0.0f, 1.0f) * 100.0f);
            const ImVec2 phSz = smallFont->CalcTextSizeA(fontSize * 0.88f, FLT_MAX, -1.0f, phBuf);
            bdl->AddText(smallFont, fontSize * 0.88f, ImVec2(wMin.x + ww - phSz.x - 10.0f, wMin.y + 8.0f),
                         EditorTheme::ToU32(EditorTheme::TextSecondary), phBuf);
            const ImVec2 b0(wMin.x + 10.0f, wMin.y + 29.0f);
            const ImVec2 b1(wMin.x + ww - 10.0f, wMin.y + 34.0f);
            bdl->AddRectFilled(b0, b1, EditorTheme::ToU32(EditorTheme::BgElevated), 2.5f);
            const float f = std::clamp(tel.NormalizedPhase, 0.0f, 1.0f);
            if (f > 0.005f) {
                bdl->AddRectFilled(b0, ImVec2(b0.x + std::max(5.0f, (b1.x - b0.x) * f), b1.y),
                                   EditorTheme::ToU32(EditorTheme::AccentPrimary), 2.5f);
            }
            if (blending) {
                const float bp = std::clamp(tel.IsInertializing ? tel.InertializeProgress : tel.TransitionProgress, 0.0f, 1.0f);
                char trLbl[48];
                std::snprintf(trLbl, sizeof(trLbl), "%s  %.0f%%",
                              tel.IsInertializing ? "Inertializing" : "Crossfading", bp * 100.0f);
                bdl->AddText(smallFont, fontSize * 0.85f, ImVec2(wMin.x + 10.0f, wMin.y + 39.0f),
                             EditorTheme::ToU32(EditorTheme::CompileCyan), trLbl);
                const ImVec2 tb0(wMin.x + 10.0f, wMin.y + 53.0f);
                const ImVec2 tb1(wMin.x + ww - 10.0f, wMin.y + 56.0f);
                bdl->AddRectFilled(tb0, tb1, EditorTheme::ToU32(EditorTheme::BgElevated), 1.5f);
                if (bp > 0.005f) {
                    bdl->AddRectFilled(tb0, ImVec2(tb0.x + std::max(3.0f, (tb1.x - tb0.x) * bp), tb1.y),
                                       EditorTheme::ToU32(EditorTheme::CompileCyan), 1.5f);
                }
            }
            if (!tel.ActiveHierarchyPath.empty()) {
                ImGui::TextColored(EditorTheme::TextMuted, "%s", tel.ActiveHierarchyPath.c_str());
                if (const StateDefinition* activeStDef = def.FindStateByName(tel.ActiveStateName)) {
                    if (activeStDef->ParentSubMachineId != m_ActiveSubMachineId) {
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Jump##LiveTraceJump")) {
                            m_ControllerGraphSubMode = ControllerGraphSubMode::StateMachine;
                            EnterSubStateMachine(activeStDef->ParentSubMachineId);
                        }
                    }
                }
            }
            ImGui::Spacing();
        } else {
            EditorWidgets::DrawEmptyState(EditorIconId::Controller, "No Compiled Controller", "Add states and compile to inspect live runtime telemetry.");
        }

        // Solo Preview banner (when locked to a single state for BlendSpace / MotionMatching editing)
        if (!m_SoloPreviewStateId.empty()) {
            const StateDefinition* soloSt = def.FindState(m_SoloPreviewStateId);
            ImGui::TextColored(EditorTheme::WarningAmber, "Solo Preview: %s",
                               soloSt ? soloSt->Name.c_str() : m_SoloPreviewStateId.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Exit Solo##CtrlLiveSoloExit")) {
                ClearSoloPreviewState();
            }
            ImGui::Spacing();
        }

        // Linked Layer preview switcher (e.g. UE5 Lyra WeaponLocomotion: None <-> Pistol)
        if (m_PreviewControllerAnimator && m_LastValidProgram && !m_LastValidProgram->LinkedLayerSlots.empty() &&
            EditorWidgets::BeginComponentCardSvg("CtrlLinkedLayersCard", "Linked Layers", EditorIconId::Controller, true)) {
            const std::filesystem::path hostPath = m_ControllerDoc.GetFilePath().empty()
                ? std::filesystem::path{}
                : PathFromUtf8(m_ControllerDoc.GetFilePath()).lexically_normal();
            if (EditorWidgets::BeginPropertyGrid("##CtrlLinkedLayersGrid", 0.44f)) {
                for (const auto& slot : m_LastValidProgram->LinkedLayerSlots) {
                    ImGui::PushID(slot.SlotName.c_str());
                    EditorWidgets::PropertyRow(slot.SlotName.c_str());
                    const std::filesystem::path activePath = GetPreviewLinkedLayerPath(slot.SlotName);
                    const std::string curLabel = activePath.empty()
                        ? std::string("None (Host)")
                        : PathToUtf8(activePath.stem());
                    ImGui::SetNextItemWidth(-1.0f);
                    if (ImGui::BeginCombo("##LinkedLayerCombo", curLabel.c_str())) {
                        if (ImGui::Selectable("None (Host)", activePath.empty())) {
                            ClearPreviewLinkedLayer(slot.SlotName, 0.18f);
                        }
                        for (const auto& candPath : m_CompatibleControllerPaths) {
                            const std::filesystem::path normCand = candPath.lexically_normal();
                            if (!hostPath.empty() && normCand == hostPath) {
                                continue;
                            }
                            const bool isSelected = (!activePath.empty() && activePath.lexically_normal() == normCand);
                            const std::string itemLabel = PathToUtf8(candPath.stem());
                            if (ImGui::Selectable(itemLabel.c_str(), isSelected)) {
                                std::string linkErr;
                                SetPreviewLinkedLayer(slot.SlotName, candPath, 0.18f, &linkErr);
                            }
                        }
                        ImGui::EndCombo();
                    }
                    if (m_PreviewControllerAnimator->IsLayerLinked(slot.SlotName)) {
                        const std::string linkedState = m_PreviewControllerAnimator->GetLinkedLayerCurrentStateName(slot.SlotName);
                        EditorWidgets::PropertyRow("Active State");
                        ImGui::TextColored(EditorTheme::PlayGreen, "%s", linkedState.empty() ? "-" : linkedState.c_str());
                    }
                    ImGui::PopID();
                }
                EditorWidgets::EndPropertyGrid();
            }
            if (!m_PreviewLinkedLayerError.empty()) {
                EditorWidgets::DrawValidationBadge("##CtrlLinkedLayerErr", EditorWidgets::ValidationSeverity::Error, m_PreviewLinkedLayerError.c_str());
            }
            EditorWidgets::EndComponentCard();
        }

        // Live Parameter Drivers in clean PropertyGrid card
        if (m_PreviewControllerAnimator && !def.Parameters.empty() &&
            EditorWidgets::BeginComponentCardSvg("CtrlLiveParamsCard", "Live Parameters", EditorIconId::Controller, true)) {
            if (EditorWidgets::BeginPropertyGrid("##CtrlLiveParamsGrid", 0.44f)) {
                for (const auto& p : def.Parameters) {
                    ImGui::PushID(p.Id.c_str());
                    EditorWidgets::PropertyRow(p.Name.c_str());
                    if (p.Type == AnimatorParameterType::Float) {
                        float v = m_PreviewControllerAnimator->GetFloat(p.Name, 0.0f);
                        if (ImGui::DragFloat("##ValF", &v, 0.02f, 0.0f, 0.0f, "%.2f")) {
                            SetPreviewControllerParameterFloat(p.Name, v);
                        }
                    } else if (p.Type == AnimatorParameterType::Int) {
                        int v = m_PreviewControllerAnimator->GetInt(p.Name, 0);
                        if (ImGui::InputInt("##ValI", &v)) {
                            SetPreviewControllerParameterInt(p.Name, static_cast<int32_t>(v));
                        }
                    } else if (p.Type == AnimatorParameterType::Bool) {
                        bool v = m_PreviewControllerAnimator->GetBool(p.Name, false);
                        if (ImGui::Checkbox("##ValB", &v)) {
                            SetPreviewControllerParameterBool(p.Name, v);
                        }
                    } else if (p.Type == AnimatorParameterType::Trigger) {
                        if (EditorWidgets::AccentButton("Fire", EditorTheme::AccentPrimary, ImVec2(56.0f, ImGui::GetFrameHeight()))) {
                            TriggerPreviewControllerParameter(p.Name);
                        }
                    }
                    ImGui::PopID();
                }
                EditorWidgets::EndPropertyGrid();
            }
            ImGui::Spacing();
            if (ImGui::SmallButton("Reset Defaults##CtrlResetParams")) {
                ResetControllerPreviewParametersToDefaults();
            }
            EditorWidgets::EndComponentCard();
        }

        if (!tel.CurveValues.empty() &&
            EditorWidgets::BeginComponentCardSvg("CtrlCurvesCard", "Float Curves", EditorIconId::Animation, false)) {
            if (EditorWidgets::BeginPropertyGrid("##CtrlLiveCurvesGrid", 0.55f)) {
                for (const auto& [name, val] : tel.CurveValues) {
                    EditorWidgets::PropertyRow(name.c_str());
                    ImGui::TextColored(EditorTheme::TextSecondary, "%.3f", val);
                }
                EditorWidgets::EndPropertyGrid();
            }
            ImGui::Spacing();
            if (ImGui::SmallButton("Reset Defaults##CtrlResetParams")) {
                ResetControllerPreviewParametersToDefaults();
            }
            EditorWidgets::EndComponentCard();
        }

        if (!m_PreviewRecentEvents.empty() &&
            EditorWidgets::BeginComponentCardSvg("CtrlEventsCard", "Recent Events", EditorIconId::Info, false)) {
            for (auto it = m_PreviewRecentEvents.rbegin(); it != m_PreviewRecentEvents.rend(); ++it) {
                ImGui::TextColored(EditorTheme::TextSecondary, "%s", it->c_str());
            }
            EditorWidgets::EndComponentCard();
        }

        RenderPoseSearchDebuggerSection();
        RenderPoseSearchSchemaSection();
        RenderChooserTableSection();
        RenderMirrorDataTableSection();

        if (tel.HasValidProgram &&
            EditorWidgets::BeginComponentCardSvg("CtrlVMStatsCard", "VM Diagnostics", EditorIconId::Settings, false)) {
            ImGui::TextColored(EditorTheme::TextSecondary, "%u / %u active ops  ·  %u pruned  ·  %u regs",
                               tel.ExecutedOps, tel.TotalOps, tel.PrunedOps, tel.RequiredRegisters);
            EditorWidgets::EndComponentCard();
        }

        ImGui::EndChild();
    }

    void AnimationStudioPanel::RenderControllerFSMGraphPane(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 34.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimControllerFSMGraph", ImVec2(width, height), false,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(dl, panePos, ImVec2(panePos.x + width, panePos.y + height), kHeaderH);
        const auto& def = m_ControllerDoc.GetDefinition();

        // Clean 34px graph toolbar
        ImGui::SetCursorPos(ImVec2(10.0f, 5.0f));
        if (EditorWidgets::SegmentedTextButton("##SubModeFSM", nullptr, "FSM", true,
                                               "State Machine Graph", 42.0f, false, false)) {
            m_ControllerGraphSubMode = ControllerGraphSubMode::StateMachine;
        }
        ImGui::SameLine(0.0f, 1.0f);
        if (EditorWidgets::SegmentedTextButton("##SubModePose", nullptr, "Pose", false,
                                               "Visual PoseVM / AnimGraph Canvas", 46.0f, false, false)) {
            m_ControllerGraphSubMode = ControllerGraphSubMode::PoseGraph;
        }
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::SetNextItemWidth(120.0f);
        ImGui::InputTextWithHint("##NewStateName", "State name...", m_NewStateNameBuf, sizeof(m_NewStateNameBuf));
        ImGui::SameLine(0.0f, 5.0f);
        if (EditorWidgets::AccentButton(KITE_ICON_PLUS " State##FSM", EditorTheme::AccentPrimary, ImVec2(72.0f, 24.0f))) {
            StateDefinition s;
            s.Id = GenerateAnimationId();
            s.Name = m_NewStateNameBuf[0] ? m_NewStateNameBuf : ("State_" + std::to_string(def.States.size() + 1));
            s.NodeType = AnimationNodeType::Clip;
            s.ParentSubMachineId = m_ActiveSubMachineId;
            if (!m_CompatibleClipPaths.empty()) s.MotionAssetRef = ToPreferredAssetRef(m_CompatibleClipPaths.front());
            s.GraphPosition = { 40.0f + static_cast<float>(def.States.size()) * 220.0f, 40.0f };
            AddControllerState(s);
        }
        ImGui::SameLine(0.0f, 5.0f);
        if (EditorWidgets::HudIconButton("##FSMFrameAll", KITE_ICON_MAXIMIZE, false, "Frame All States", {}, ImVec2(26.0f, 24.0f))) {
            m_ControllerCanvas.FrameAll(BuildControllerCanvasModel(), 60.0f);
        }
        ImGui::SameLine(0.0f, 5.0f);
        if (EditorWidgets::SegmentedTextButton("##FSMAutoLayout", nullptr, "Layout", false,
                                               "Auto-arrange FSM states cleanly", 52.0f, false, false)) {
            AutoLayoutControllerStates();
        }
        ImGui::SameLine(0.0f, 5.0f);
        if (EditorWidgets::SegmentedTextButton("##FSMShowAllLabels", nullptr, "Labels", m_ControllerShowAllWireLabels,
                                               "Show condition labels on all transitions (OFF = focused state only)",
                                               54.0f, false, false)) {
            m_ControllerShowAllWireLabels = !m_ControllerShowAllWireLabels;
        }
        // Group selected regular states into a new Sub-State Machine
        std::vector<AnimationId> selectedGroupStateIds;
        for (uint64_t nid : m_ControllerCanvas.SelectedNodeIDs()) {
            CanvasNodeKind k = CanvasNodeKind::Invalid;
            size_t idx = 0;
            if (DecodeCanvasNodeId(nid, k, idx) && k == CanvasNodeKind::State && idx < def.States.size()) {
                selectedGroupStateIds.push_back(def.States[idx].Id);
            }
        }
        if (selectedGroupStateIds.empty() && m_ControllerDoc.GetSelection().Kind == ControllerSelectionKind::State &&
            def.FindState(m_ControllerDoc.GetSelection().SelectedId) != nullptr) {
            selectedGroupStateIds.push_back(m_ControllerDoc.GetSelection().SelectedId);
        }
        ImGui::SameLine(0.0f, 5.0f);
        ImGui::BeginDisabled(selectedGroupStateIds.empty());
        if (EditorWidgets::SegmentedTextButton("##FSMGroupSub", nullptr, "Group", false,
                                               "Group selected state(s) into a Sub-State Machine", 52.0f, false, false)) {
            GroupStatesIntoSubStateMachine(selectedGroupStateIds, "SubMachine_" + std::to_string(def.SubStateMachines.size() + 1));
        }
        ImGui::EndDisabled();

        if (width >= 600.0f) {
            std::string countText;
            auto appendPart = [&](size_t n, const char* singular, const char* plural) {
                if (n == 0) return;
                if (!countText.empty()) countText += " · ";
                countText += std::to_string(n) + " " + (n == 1 ? singular : plural);
            };
            appendPart(def.States.size(), "state", "states");
            appendPart(def.SubStateMachines.size(), "sub-FSM", "sub-FSM");
            appendPart(def.StateAliases.size(), "alias", "aliases");
            appendPart(def.Conduits.size(), "gate", "gates");
            appendPart(def.Transitions.size(), "transition", "transitions");
            if (countText.empty()) countText = "0 states";
            const float countPillW = ImGui::CalcTextSize(countText.c_str()).x + 18.0f;
            ImGui::SameLine(std::max(440.0f, width - countPillW - 10.0f));
            ImGui::SetCursorPosY(6.0f);
            DrawStudioMetricPill(nullptr, countText.c_str(), &EditorTheme::TextSecondary);
        }

        const bool showBreadcrumbBar = (!def.SubStateMachines.empty() || !m_ActiveSubMachineId.empty());
        const float breadcrumbH = showBreadcrumbBar ? 26.0f : 0.0f;
        if (showBreadcrumbBar) {
            ImGui::SetCursorPos(ImVec2(10.0f, kHeaderH + 2.0f));
            if (!m_ActiveSubMachineId.empty()) {
                if (ImGui::SmallButton("Up##SubFSMUp")) {
                    ExitToParentSubStateMachine();
                }
                ImGui::SameLine(0.0f, 6.0f);
            }
            const auto crumbs = GetSubMachineBreadcrumb();
            for (size_t ci = 0; ci < crumbs.size(); ++ci) {
                if (ci > 0) {
                    ImGui::SameLine(0.0f, 4.0f);
                    ImGui::TextDisabled(">");
                    ImGui::SameLine(0.0f, 4.0f);
                }
                const bool isLast = (ci + 1 == crumbs.size());
                const std::string btnLbl = crumbs[ci].second + "##SubCrumb_" + std::to_string(ci);
                if (isLast) {
                    ImGui::TextColored(EditorTheme::AccentPrimary, "%s", crumbs[ci].second.c_str());
                } else if (ImGui::SmallButton(btnLbl.c_str())) {
                    EnterSubStateMachine(crumbs[ci].first);
                }
            }
        }

        const float canvasTop = kHeaderH + breadcrumbH;
        ImGui::SetCursorPos(ImVec2(1.0f, canvasTop));
        ImGui::BeginChild("##AnimFSMCanvasWrap", ImVec2(std::max(32.0f, width - 2.0f), std::max(32.0f, height - canvasTop - 1.0f)), false);

        const NodeCanvasModel model = BuildControllerCanvasModel();
        NodeCanvasCallbacks cb;
        cb.CanConnect = [&](uint64_t fromID, std::string_view fromPin, uint64_t toID, std::string_view toPin, std::string* reason) -> bool {
            (void)fromPin; (void)toPin;
            CanvasNodeKind fromKind = CanvasNodeKind::Invalid;
            CanvasNodeKind toKind = CanvasNodeKind::Invalid;
            size_t fromIdx = 0;
            size_t toIdx = 0;
            if (!DecodeCanvasNodeId(fromID, fromKind, fromIdx) || !DecodeCanvasNodeId(toID, toKind, toIdx)) {
                return false;
            }
            if (toKind == CanvasNodeKind::AnyState) {
                if (reason) *reason = "Cannot transition into Any State";
                return false;
            }
            if (toKind == CanvasNodeKind::StateAlias) {
                if (reason) *reason = "Cannot transition into a State Alias";
                return false;
            }
            if (fromKind == CanvasNodeKind::SubEntry || fromKind == CanvasNodeKind::SubExit ||
                toKind == CanvasNodeKind::SubEntry) {
                return false;
            }
            if (toKind == CanvasNodeKind::SubExit) {
                return !m_ActiveSubMachineId.empty();
            }
            return true;
        };
        cb.OnConnect = [&](uint64_t fromID, std::string_view fromPin, uint64_t toID, std::string_view toPin, std::string* reason) -> bool {
            (void)fromPin; (void)toPin; (void)reason;
            CanvasNodeKind fromKind = CanvasNodeKind::Invalid;
            CanvasNodeKind toKind = CanvasNodeKind::Invalid;
            size_t fromIdx = 0;
            size_t toIdx = 0;
            if (!DecodeCanvasNodeId(fromID, fromKind, fromIdx) || !DecodeCanvasNodeId(toID, toKind, toIdx)) {
                return false;
            }
            if (toKind == CanvasNodeKind::SubExit) {
                if (m_ActiveSubMachineId.empty()) return false;
                m_PendingSubExitIsAnyState = (fromKind == CanvasNodeKind::AnyState);
                m_PendingSubExitFromId = m_PendingSubExitIsAnyState ? AnimationId{} : ResolveCanvasNodeAnimId(def, fromID);
                if (!m_PendingSubExitIsAnyState && m_PendingSubExitFromId.empty()) return false;
                m_OpenSubExitTargetPopup = true;
                return true;
            }
            const AnimationId toAnimId = ResolveCanvasNodeAnimId(def, toID);
            if (toAnimId.empty()) return false;
            TransitionDefinition tr;
            tr.Id = GenerateAnimationId();
            tr.IsAnyState = (fromKind == CanvasNodeKind::AnyState);
            if (tr.IsAnyState) {
                tr.ScopeSubMachineId = m_ActiveSubMachineId;
            } else {
                tr.FromState = ResolveCanvasNodeAnimId(def, fromID);
                if (tr.FromState.empty()) return false;
            }
            tr.ToState = toAnimId;
            tr.CrossfadeSeconds = 0.2f;
            tr.BlendMode = TransitionBlendMode::Crossfade;
            return AddControllerTransition(tr, reason);
        };
        cb.OnSelectionChanged = [&](const std::vector<uint64_t>& selIds) {
            if (selIds.empty()) return;
            const uint64_t nid = selIds.front();
            CanvasNodeKind kind = CanvasNodeKind::Invalid;
            size_t idx = 0;
            if (!DecodeCanvasNodeId(nid, kind, idx)) return;
            const auto& curDef = m_ControllerDoc.GetDefinition();
            if (kind == CanvasNodeKind::State && idx < curDef.States.size()) {
                m_ControllerDoc.SelectState(curDef.States[idx].Id);
                m_ControllerTab = ControllerAuthoringTab::Inspector;
            } else if (kind == CanvasNodeKind::StateAlias && idx < curDef.StateAliases.size()) {
                m_ControllerDoc.SelectStateAlias(curDef.StateAliases[idx].Id);
                m_ControllerTab = ControllerAuthoringTab::Inspector;
            } else if (kind == CanvasNodeKind::Conduit && idx < curDef.Conduits.size()) {
                m_ControllerDoc.SelectConduit(curDef.Conduits[idx].Id);
                m_ControllerTab = ControllerAuthoringTab::Inspector;
            } else if (kind == CanvasNodeKind::SubStateMachine && idx < curDef.SubStateMachines.size()) {
                m_ControllerDoc.SelectSubStateMachine(curDef.SubStateMachines[idx].Id);
                m_ControllerTab = ControllerAuthoringTab::Inspector;
            }
        };
        cb.OnWireSelected = [&](size_t wireIdx, const NodeCanvasWire& wire) {
            (void)wireIdx;
            if (wire.NonInteractive || wire.WireID == 0) return;
            if (wire.WireID - 1 < def.Transitions.size()) {
                m_ControllerDoc.SelectTransition(def.Transitions[wire.WireID - 1].Id);
                m_ControllerTab = ControllerAuthoringTab::Inspector;
            }
        };
        cb.OnDeleteSelected = [&](const std::vector<uint64_t>& selIds) {
            // Collect IDs first so erasing inside the loop does not shift indices.
            std::vector<AnimationId> stateIds;
            std::vector<AnimationId> aliasIds;
            std::vector<AnimationId> conduitIds;
            std::vector<AnimationId> subIds;
            bool removeAnyState = false;
            bool removeSubExit = false;
            const auto& curDef = m_ControllerDoc.GetDefinition();
            const AnimationId activeScope = (!m_ActiveSubMachineId.empty() && curDef.FindSubStateMachine(m_ActiveSubMachineId))
                ? m_ActiveSubMachineId
                : AnimationId{};
            for (uint64_t nid : selIds) {
                CanvasNodeKind kind = CanvasNodeKind::Invalid;
                size_t idx = 0;
                if (!DecodeCanvasNodeId(nid, kind, idx)) continue;
                if (kind == CanvasNodeKind::State && idx < curDef.States.size()) stateIds.push_back(curDef.States[idx].Id);
                else if (kind == CanvasNodeKind::StateAlias && idx < curDef.StateAliases.size()) aliasIds.push_back(curDef.StateAliases[idx].Id);
                else if (kind == CanvasNodeKind::Conduit && idx < curDef.Conduits.size()) conduitIds.push_back(curDef.Conduits[idx].Id);
                else if (kind == CanvasNodeKind::SubStateMachine && idx < curDef.SubStateMachines.size()) subIds.push_back(curDef.SubStateMachines[idx].Id);
                else if (kind == CanvasNodeKind::AnyState) removeAnyState = true;
                else if (kind == CanvasNodeKind::SubExit) removeSubExit = true;
            }
            for (const auto& id : stateIds) RemoveControllerState(id);
            for (const auto& id : aliasIds) RemoveControllerStateAlias(id);
            for (const auto& id : conduitIds) RemoveControllerConduit(id);
            for (const auto& id : subIds) RemoveControllerSubStateMachine(id);
            if (removeAnyState) {
                std::vector<AnimationId> anyTrIds;
                for (const auto& tr : m_ControllerDoc.GetDefinition().Transitions) {
                    if (tr.IsAnyState && tr.ScopeSubMachineId == activeScope) anyTrIds.push_back(tr.Id);
                }
                for (const auto& trId : anyTrIds) RemoveControllerTransition(trId);
                HideAnyStateInActiveScope();
            }
            if (removeSubExit && !activeScope.empty()) {
                m_VisibleSubExitScopes.erase(activeScope);
            }
        };
        cb.OnDeleteWire = [&](size_t wireIdx, const NodeCanvasWire& wire) {
            (void)wireIdx;
            if (wire.NonInteractive || wire.WireID == 0) return;
            if (wire.WireID - 1 < def.Transitions.size()) {
                RemoveControllerTransition(def.Transitions[wire.WireID - 1].Id);
            }
        };
        cb.OnNodeContextMenu = [&](uint64_t nid, ImVec2 screenPos) {
            (void)screenPos;
            m_ContextMenuNodeID = nid;
            m_OpenNodeContextMenu = true;
            CanvasNodeKind kind = CanvasNodeKind::Invalid;
            size_t idx = 0;
            if (!DecodeCanvasNodeId(nid, kind, idx)) return;
            const auto& curDef = m_ControllerDoc.GetDefinition();
            if (kind == CanvasNodeKind::State && idx < curDef.States.size()) {
                m_ControllerDoc.SelectState(curDef.States[idx].Id);
                m_ControllerTab = ControllerAuthoringTab::Inspector;
            } else if (kind == CanvasNodeKind::StateAlias && idx < curDef.StateAliases.size()) {
                m_ControllerDoc.SelectStateAlias(curDef.StateAliases[idx].Id);
                m_ControllerTab = ControllerAuthoringTab::Inspector;
            } else if (kind == CanvasNodeKind::Conduit && idx < curDef.Conduits.size()) {
                m_ControllerDoc.SelectConduit(curDef.Conduits[idx].Id);
                m_ControllerTab = ControllerAuthoringTab::Inspector;
            } else if (kind == CanvasNodeKind::SubStateMachine && idx < curDef.SubStateMachines.size()) {
                m_ControllerDoc.SelectSubStateMachine(curDef.SubStateMachines[idx].Id);
                m_ControllerTab = ControllerAuthoringTab::Inspector;
            }
        };
        cb.OnNodeDoubleClicked = [&](uint64_t nid) {
            CanvasNodeKind kind = CanvasNodeKind::Invalid;
            size_t idx = 0;
            if (!DecodeCanvasNodeId(nid, kind, idx)) return;
            const auto& curDef = m_ControllerDoc.GetDefinition();
            if (kind == CanvasNodeKind::State && idx < curDef.States.size()) {
                OpenStateClipInClipMode(curDef.States[idx].Id);
            } else if (kind == CanvasNodeKind::SubStateMachine && idx < curDef.SubStateMachines.size()) {
                EnterSubStateMachine(curDef.SubStateMachines[idx].Id);
            } else if (kind == CanvasNodeKind::SubExit) {
                ExitToParentSubStateMachine();
            }
        };
        cb.OnBeginMove = [&]() {
            if (!m_ControllerDoc.IsInTransaction()) {
                m_ControllerNodeDragActive = m_ControllerDoc.BeginTransaction();
            }
        };
        cb.OnMoveNodes = [&](const std::vector<std::pair<uint64_t, std::array<float, 2>>>& updates) {
            const AnimationId activeScope = (!m_ActiveSubMachineId.empty() && m_ControllerDoc.GetDefinition().FindSubStateMachine(m_ActiveSubMachineId))
                ? m_ActiveSubMachineId
                : AnimationId{};
            auto* cand = m_ControllerDoc.GetTransactionCandidate();
            for (const auto& [nid, pos] : updates) {
                CanvasNodeKind kind = CanvasNodeKind::Invalid;
                size_t idx = 0;
                if (!DecodeCanvasNodeId(nid, kind, idx)) continue;
                if (kind == CanvasNodeKind::AnyState) {
                    m_AnyStateGraphPosByScope[activeScope] = { pos[0], pos[1] };
                } else if (kind == CanvasNodeKind::SubExit) {
                    m_SubExitGraphPosByScope[activeScope] = { pos[0], pos[1] };
                } else if (kind == CanvasNodeKind::SubEntry) {
                    m_SubEntryGraphPosByScope[activeScope] = { pos[0], pos[1] };
                } else if (cand) {
                    if (kind == CanvasNodeKind::State && idx < cand->States.size()) {
                        cand->States[idx].GraphPosition = { pos[0], pos[1] };
                    } else if (kind == CanvasNodeKind::StateAlias && idx < cand->StateAliases.size()) {
                        cand->StateAliases[idx].GraphPosition = { pos[0], pos[1] };
                    } else if (kind == CanvasNodeKind::Conduit && idx < cand->Conduits.size()) {
                        cand->Conduits[idx].GraphPosition = { pos[0], pos[1] };
                    } else if (kind == CanvasNodeKind::SubStateMachine && idx < cand->SubStateMachines.size()) {
                        cand->SubStateMachines[idx].GraphPosition = { pos[0], pos[1] };
                    }
                }
            }
        };
        cb.OnEndMove = [&](bool cancelled) {
            if (!m_ControllerNodeDragActive) return;
            m_ControllerNodeDragActive = false;
            if (cancelled) {
                m_ControllerDoc.CancelTransaction();
            } else {
                if (auto* cand = m_ControllerDoc.GetTransactionCandidate()) {
                    if (!(*cand == m_ControllerDoc.GetDefinition())) {
                        ++cand->LayoutRevision;
                    }
                }
                m_ControllerDoc.CommitTransaction("Move FSM States");
                m_ControllerCompiledRev = m_ControllerDoc.GetCurrentRevision();
            }
        };

        cb.OnCreateNode = [&](const NodeCanvasCreateEntry& entry,
                              std::array<float, 2> graphPos,
                              std::optional<NodeCanvasPendingLink> pendingLink) -> uint64_t {
            if (entry.TypeID == "AnyState") {
                ShowAnyStateInActiveScope({ graphPos[0], graphPos[1] });
                if (pendingLink.has_value() && !pendingLink->SourceIsOutput) {
                    const AnimationId toId = ResolveCanvasNodeAnimId(m_ControllerDoc.GetDefinition(), pendingLink->SourceNodeID);
                    if (!toId.empty()) {
                        TransitionDefinition tr;
                        tr.Id = GenerateAnimationId();
                        tr.IsAnyState = true;
                        tr.ScopeSubMachineId = m_ActiveSubMachineId;
                        tr.ToState = toId;
                        tr.CrossfadeSeconds = 0.2f;
                        tr.BlendMode = TransitionBlendMode::Crossfade;
                        AddControllerTransition(tr);
                    }
                }
                return kCanvasNodeAnyState;
            }

            if (entry.TypeID == "ExitPortal") {
                if (m_ActiveSubMachineId.empty()) return 0;
                m_VisibleSubExitScopes.insert(m_ActiveSubMachineId);
                m_SubExitGraphPosByScope[m_ActiveSubMachineId] = { graphPos[0], graphPos[1] };
                if (pendingLink.has_value() && pendingLink->SourceIsOutput) {
                    m_PendingSubExitIsAnyState = (pendingLink->SourceNodeID == kCanvasNodeAnyState);
                    m_PendingSubExitFromId = m_PendingSubExitIsAnyState ? AnimationId{} : ResolveCanvasNodeAnimId(m_ControllerDoc.GetDefinition(), pendingLink->SourceNodeID);
                    if (m_PendingSubExitIsAnyState || !m_PendingSubExitFromId.empty()) {
                        m_OpenSubExitTargetPopup = true;
                    }
                }
                return kCanvasNodeSubExit;
            }

            if (entry.TypeID == "StateAlias") {
                StateAliasDefinition alias;
                alias.Id = GenerateAnimationId();
                alias.Name = "Alias_" + std::to_string(def.StateAliases.size() + 1);
                alias.ParentSubMachineId = m_ActiveSubMachineId;
                alias.GraphPosition = { graphPos[0], graphPos[1] };
                if (!AddControllerStateAlias(alias)) return 0;
                const auto& updatedDef = m_ControllerDoc.GetDefinition();
                size_t newIdx = 0;
                for (size_t i = 0; i < updatedDef.StateAliases.size(); ++i) {
                    if (updatedDef.StateAliases[i].Id == alias.Id) { newIdx = i; break; }
                }
                if (pendingLink.has_value() && !pendingLink->SourceIsOutput) {
                    const AnimationId toId = ResolveCanvasNodeAnimId(updatedDef, pendingLink->SourceNodeID);
                    if (!toId.empty()) {
                        TransitionDefinition tr;
                        tr.Id = GenerateAnimationId();
                        tr.FromState = alias.Id;
                        tr.ToState = toId;
                        tr.CrossfadeSeconds = 0.2f;
                        tr.BlendMode = TransitionBlendMode::Crossfade;
                        AddControllerTransition(tr);
                    }
                }
                m_ControllerTab = ControllerAuthoringTab::Inspector;
                return EncodeCanvasAliasId(newIdx);
            }

            if (entry.TypeID == "Conduit") {
                ConduitDefinition conduit;
                conduit.Id = GenerateAnimationId();
                conduit.Name = "Conduit_" + std::to_string(def.Conduits.size() + 1);
                conduit.ParentSubMachineId = m_ActiveSubMachineId;
                conduit.GraphPosition = { graphPos[0], graphPos[1] };
                if (!AddControllerConduit(conduit)) return 0;
                const auto& updatedDef = m_ControllerDoc.GetDefinition();
                size_t newIdx = 0;
                for (size_t i = 0; i < updatedDef.Conduits.size(); ++i) {
                    if (updatedDef.Conduits[i].Id == conduit.Id) { newIdx = i; break; }
                }
                if (pendingLink.has_value()) {
                    TransitionDefinition tr;
                    tr.Id = GenerateAnimationId();
                    tr.CrossfadeSeconds = 0.2f;
                    tr.BlendMode = TransitionBlendMode::Crossfade;
                    if (pendingLink->SourceIsOutput) {
                        tr.IsAnyState = (pendingLink->SourceNodeID == kCanvasNodeAnyState);
                        if (tr.IsAnyState) tr.ScopeSubMachineId = m_ActiveSubMachineId;
                        else tr.FromState = ResolveCanvasNodeAnimId(updatedDef, pendingLink->SourceNodeID);
                        tr.ToState = conduit.Id;
                        if (tr.IsAnyState || !tr.FromState.empty()) AddControllerTransition(tr);
                    } else {
                        const AnimationId toId = ResolveCanvasNodeAnimId(updatedDef, pendingLink->SourceNodeID);
                        if (!toId.empty()) {
                            tr.FromState = conduit.Id;
                            tr.ToState = toId;
                            AddControllerTransition(tr);
                        }
                    }
                }
                m_ControllerTab = ControllerAuthoringTab::Inspector;
                return EncodeCanvasConduitId(newIdx);
            }

            if (entry.TypeID == "SubStateMachine") {
                SubStateMachineDefinition sub;
                sub.Id = GenerateAnimationId();
                sub.Name = "SubMachine_" + std::to_string(def.SubStateMachines.size() + 1);
                sub.ParentSubMachineId = m_ActiveSubMachineId;
                sub.GraphPosition = { graphPos[0], graphPos[1] };
                if (!AddControllerSubStateMachine(sub)) return 0;
                const auto& updatedDef = m_ControllerDoc.GetDefinition();
                size_t newIdx = 0;
                for (size_t i = 0; i < updatedDef.SubStateMachines.size(); ++i) {
                    if (updatedDef.SubStateMachines[i].Id == sub.Id) { newIdx = i; break; }
                }
                if (pendingLink.has_value()) {
                    TransitionDefinition tr;
                    tr.Id = GenerateAnimationId();
                    tr.CrossfadeSeconds = 0.2f;
                    tr.BlendMode = TransitionBlendMode::Crossfade;
                    if (pendingLink->SourceIsOutput) {
                        tr.IsAnyState = (pendingLink->SourceNodeID == kCanvasNodeAnyState);
                        if (tr.IsAnyState) tr.ScopeSubMachineId = m_ActiveSubMachineId;
                        else tr.FromState = ResolveCanvasNodeAnimId(updatedDef, pendingLink->SourceNodeID);
                        tr.ToState = sub.Id;
                        if (tr.IsAnyState || !tr.FromState.empty()) AddControllerTransition(tr);
                    } else {
                        const AnimationId toId = ResolveCanvasNodeAnimId(updatedDef, pendingLink->SourceNodeID);
                        if (!toId.empty()) {
                            tr.FromState = sub.Id;
                            tr.ToState = toId;
                            AddControllerTransition(tr);
                        }
                    }
                }
                m_ControllerTab = ControllerAuthoringTab::Inspector;
                return EncodeCanvasSubMachineId(newIdx);
            }

            StateDefinition st;
            st.Id = GenerateAnimationId();
            std::string baseName = entry.TypeID.empty() ? "State" : entry.TypeID;
            std::string candidateName = baseName + "_" + std::to_string(def.States.size() + 1);
            int suffix = static_cast<int>(def.States.size()) + 2;
            while (def.FindStateByName(candidateName) != nullptr) {
                candidateName = baseName + "_" + std::to_string(suffix++);
            }
            st.Name = std::move(candidateName);
            st.ParentSubMachineId = m_ActiveSubMachineId;
            if (entry.TypeID == "BlendSpace1D") st.NodeType = AnimationNodeType::BlendSpace1D;
            else if (entry.TypeID == "BlendSpace2D") st.NodeType = AnimationNodeType::BlendSpace2D;
            else if (entry.TypeID == "MotionMatching") st.NodeType = AnimationNodeType::MotionMatching;
            else st.NodeType = AnimationNodeType::Clip;
            st.Loop = true;
            st.GraphPosition = { graphPos[0], graphPos[1] };
            if (st.NodeType == AnimationNodeType::Clip && !m_CompatibleClipPaths.empty()) {
                st.MotionAssetRef = ToPreferredAssetRef(m_CompatibleClipPaths.front());
            }
            if (!AddControllerState(st)) {
                return 0;
            }
            const auto& updatedDef = m_ControllerDoc.GetDefinition();
            size_t newIdx = 0;
            for (size_t i = 0; i < updatedDef.States.size(); ++i) {
                if (updatedDef.States[i].Id == st.Id) {
                    newIdx = i;
                    break;
                }
            }
            if (pendingLink.has_value()) {
                TransitionDefinition tr;
                tr.Id = GenerateAnimationId();
                tr.CrossfadeSeconds = 0.2f;
                tr.BlendMode = TransitionBlendMode::Crossfade;
                if (pendingLink->SourceIsOutput) {
                    tr.IsAnyState = (pendingLink->SourceNodeID == kCanvasNodeAnyState);
                    if (tr.IsAnyState) {
                        tr.ScopeSubMachineId = m_ActiveSubMachineId;
                    } else {
                        tr.FromState = ResolveCanvasNodeAnimId(updatedDef, pendingLink->SourceNodeID);
                    }
                    tr.ToState = st.Id;
                    if (tr.IsAnyState || !tr.FromState.empty()) {
                        AddControllerTransition(tr);
                    }
                } else {
                    const AnimationId toId = ResolveCanvasNodeAnimId(updatedDef, pendingLink->SourceNodeID);
                    if (!toId.empty()) {
                        tr.FromState = st.Id;
                        tr.ToState = toId;
                        AddControllerTransition(tr);
                    }
                }
            }
            m_ControllerTab = ControllerAuthoringTab::Inspector;
            return EncodeCanvasStateId(newIdx);
        };

        m_ControllerCanvas.Draw("##AnimFSMCanvas", model, cb);
        if (m_OpenNodeContextMenu) {
            ImGui::OpenPopup("##FSMNodeContextMenu");
            m_OpenNodeContextMenu = false;
        }
        if (ImGui::BeginPopup("##FSMNodeContextMenu")) {
            const auto& curDef = m_ControllerDoc.GetDefinition();
            CanvasNodeKind ctxKind = CanvasNodeKind::Invalid;
            size_t ctxIdx = 0;
            if (DecodeCanvasNodeId(m_ContextMenuNodeID, ctxKind, ctxIdx)) {
                AnimationId ctxAnimId;
                std::string ctxLabel;
                bool valid = true;
                if (ctxKind == CanvasNodeKind::State && ctxIdx < curDef.States.size()) {
                    ctxAnimId = curDef.States[ctxIdx].Id;
                    ctxLabel = curDef.States[ctxIdx].Name;
                } else if (ctxKind == CanvasNodeKind::SubStateMachine && ctxIdx < curDef.SubStateMachines.size()) {
                    ctxAnimId = curDef.SubStateMachines[ctxIdx].Id;
                    ctxLabel = curDef.SubStateMachines[ctxIdx].Name;
                } else if (ctxKind == CanvasNodeKind::StateAlias && ctxIdx < curDef.StateAliases.size()) {
                    ctxAnimId = curDef.StateAliases[ctxIdx].Id;
                    ctxLabel = curDef.StateAliases[ctxIdx].Name;
                } else if (ctxKind == CanvasNodeKind::Conduit && ctxIdx < curDef.Conduits.size()) {
                    ctxAnimId = curDef.Conduits[ctxIdx].Id;
                    ctxLabel = curDef.Conduits[ctxIdx].Name;
                } else if (ctxKind == CanvasNodeKind::AnyState) {
                    ctxLabel = "Any State";
                } else if (ctxKind == CanvasNodeKind::SubExit) {
                    ctxLabel = "Exit Portal";
                } else {
                    valid = false;
                }

                if (valid) {
                    ImGui::TextDisabled("%s", ctxLabel.c_str());
                    ImGui::Separator();

                    auto setAsScopeEntry = [&](const AnimationId& entryId) {
                        if (m_ActiveSubMachineId.empty()) {
                            SetControllerEntryState(entryId);
                        } else if (const auto* activeSub = curDef.FindSubStateMachine(m_ActiveSubMachineId)) {
                            SubStateMachineDefinition updated = *activeSub;
                            updated.EntryStateId = entryId;
                            UpdateControllerSubStateMachine(updated);
                        }
                    };

                    if (ctxKind == CanvasNodeKind::SubStateMachine) {
                        if (ImGui::MenuItem("Enter Sub-FSM")) {
                            EnterSubStateMachine(ctxAnimId);
                        }
                        if (ImGui::MenuItem("Set as Scope Entry")) {
                            setAsScopeEntry(ctxAnimId);
                        }
                    } else if (ctxKind == CanvasNodeKind::State) {
                        if (ImGui::MenuItem("Set as Scope Entry")) {
                            setAsScopeEntry(ctxAnimId);
                        }
                        if (ctxIdx < curDef.States.size() && curDef.States[ctxIdx].NodeType == AnimationNodeType::Clip) {
                            if (ImGui::MenuItem("Open in Clip Mode")) {
                                OpenStateClipInClipMode(ctxAnimId);
                            }
                        }
                    } else if (ctxKind == CanvasNodeKind::Conduit) {
                        if (ImGui::MenuItem("Set as Scope Entry")) {
                            setAsScopeEntry(ctxAnimId);
                        }
                    } else if (ctxKind == CanvasNodeKind::SubExit) {
                        if (ImGui::MenuItem("Up to Parent")) {
                            ExitToParentSubStateMachine();
                        }
                    }

                    const bool canStartTransition = (ctxKind == CanvasNodeKind::State ||
                                                     ctxKind == CanvasNodeKind::SubStateMachine ||
                                                     ctxKind == CanvasNodeKind::StateAlias ||
                                                     ctxKind == CanvasNodeKind::Conduit ||
                                                     ctxKind == CanvasNodeKind::AnyState);
                    if (canStartTransition && ImGui::BeginMenu("Add Transition to...")) {
                        bool anyTarget = false;
                        auto addTrTo = [&](const AnimationId& targetId) {
                            TransitionDefinition tr;
                            tr.Id = GenerateAnimationId();
                            tr.IsAnyState = (ctxKind == CanvasNodeKind::AnyState);
                            if (tr.IsAnyState) {
                                tr.ScopeSubMachineId = m_ActiveSubMachineId;
                            } else {
                                tr.FromState = ctxAnimId;
                            }
                            tr.ToState = targetId;
                            tr.CrossfadeSeconds = 0.2f;
                            tr.BlendMode = TransitionBlendMode::Crossfade;
                            AddControllerTransition(tr);
                        };
                        for (const auto& st : curDef.States) {
                            if (st.ParentSubMachineId != m_ActiveSubMachineId || st.Id == ctxAnimId) continue;
                            anyTarget = true;
                            const std::string lbl = st.Name + "##CtxTr_" + st.Id;
                            if (ImGui::MenuItem(lbl.c_str())) addTrTo(st.Id);
                        }
                        for (const auto& sub : curDef.SubStateMachines) {
                            if (sub.ParentSubMachineId != m_ActiveSubMachineId || sub.Id == ctxAnimId) continue;
                            anyTarget = true;
                            const std::string lbl = sub.Name + " (Sub-FSM)##CtxTr_" + sub.Id;
                            if (ImGui::MenuItem(lbl.c_str())) addTrTo(sub.Id);
                        }
                        for (const auto& cd : curDef.Conduits) {
                            if (cd.ParentSubMachineId != m_ActiveSubMachineId || cd.Id == ctxAnimId) continue;
                            anyTarget = true;
                            const std::string lbl = cd.Name + " (Gate)##CtxTr_" + cd.Id;
                            if (ImGui::MenuItem(lbl.c_str())) addTrTo(cd.Id);
                        }
                        if (!m_ActiveSubMachineId.empty()) {
                            if (anyTarget) ImGui::Separator();
                            anyTarget = true;
                            if (ImGui::MenuItem("(Up) Parent...##CtxTrUp")) {
                                m_PendingSubExitIsAnyState = (ctxKind == CanvasNodeKind::AnyState);
                                m_PendingSubExitFromId = m_PendingSubExitIsAnyState ? AnimationId{} : ctxAnimId;
                                m_OpenSubExitTargetPopup = true;
                            }
                        }
                        if (!anyTarget) {
                            ImGui::TextDisabled("No targets in this scope.");
                        }
                        ImGui::EndMenu();
                    }

                    if (ctxKind == CanvasNodeKind::State || ctxKind == CanvasNodeKind::SubStateMachine ||
                        ctxKind == CanvasNodeKind::StateAlias || ctxKind == CanvasNodeKind::Conduit) {
                        ImGui::Separator();
                        if (ImGui::MenuItem("Delete")) {
                            if (ctxKind == CanvasNodeKind::State) RemoveControllerState(ctxAnimId);
                            else if (ctxKind == CanvasNodeKind::SubStateMachine) RemoveControllerSubStateMachine(ctxAnimId);
                            else if (ctxKind == CanvasNodeKind::StateAlias) RemoveControllerStateAlias(ctxAnimId);
                            else if (ctxKind == CanvasNodeKind::Conduit) RemoveControllerConduit(ctxAnimId);
                        }
                    } else if (ctxKind == CanvasNodeKind::AnyState) {
                        ImGui::Separator();
                        if (ImGui::MenuItem("Remove Any State")) {
                            const AnimationId activeScope = (!m_ActiveSubMachineId.empty() && curDef.FindSubStateMachine(m_ActiveSubMachineId))
                                ? m_ActiveSubMachineId
                                : AnimationId{};
                            std::vector<AnimationId> anyTrIds;
                            for (const auto& tr : curDef.Transitions) {
                                if (tr.IsAnyState && tr.ScopeSubMachineId == activeScope) anyTrIds.push_back(tr.Id);
                            }
                            for (const auto& trId : anyTrIds) RemoveControllerTransition(trId);
                            HideAnyStateInActiveScope();
                        }
                    } else if (ctxKind == CanvasNodeKind::SubExit && !m_ActiveSubMachineId.empty()) {
                        ImGui::Separator();
                        if (ImGui::MenuItem("Hide Exit Portal")) {
                            m_VisibleSubExitScopes.erase(m_ActiveSubMachineId);
                        }
                    }
                }
            }
            ImGui::EndPopup();
        }
        if (m_OpenSubExitTargetPopup) {
            ImGui::OpenPopup("##SubExitTargetPopup");
            m_OpenSubExitTargetPopup = false;
        }
        if (ImGui::BeginPopup("##SubExitTargetPopup")) {
            const auto& curDef = m_ControllerDoc.GetDefinition();
            const SubStateMachineDefinition* activeSub = m_ActiveSubMachineId.empty()
                ? nullptr
                : curDef.FindSubStateMachine(m_ActiveSubMachineId);
            const AnimationId parentScope = activeSub ? activeSub->ParentSubMachineId : AnimationId{};
            const std::string parentLabel = parentScope.empty()
                ? "Root"
                : ResolveControllerNodeName(curDef, parentScope);

            ImGui::TextDisabled("Exit to %s Target", parentLabel.c_str());
            ImGui::Separator();

            auto emitExitTransition = [&](const AnimationId& targetId) {
                TransitionDefinition tr;
                tr.Id = GenerateAnimationId();
                tr.IsAnyState = m_PendingSubExitIsAnyState;
                if (tr.IsAnyState) {
                    tr.ScopeSubMachineId = m_ActiveSubMachineId;
                } else {
                    tr.FromState = m_PendingSubExitFromId;
                }
                tr.ToState = targetId;
                tr.CrossfadeSeconds = 0.2f;
                tr.BlendMode = TransitionBlendMode::Crossfade;
                AddControllerTransition(tr);
                m_PendingSubExitFromId.clear();
                m_PendingSubExitIsAnyState = false;
                ImGui::CloseCurrentPopup();
            };

            bool anyTarget = false;
            for (const auto& st : curDef.States) {
                if (st.ParentSubMachineId != parentScope) continue;
                anyTarget = true;
                const std::string lbl = st.Name + " (State)##SubExit_" + st.Id;
                if (ImGui::Selectable(lbl.c_str())) emitExitTransition(st.Id);
            }
            for (const auto& sub : curDef.SubStateMachines) {
                if (sub.ParentSubMachineId != parentScope || sub.Id == m_ActiveSubMachineId) continue;
                anyTarget = true;
                const std::string lbl = sub.Name + " (Sub-FSM)##SubExit_" + sub.Id;
                if (ImGui::Selectable(lbl.c_str())) emitExitTransition(sub.Id);
            }
            for (const auto& cd : curDef.Conduits) {
                if (cd.ParentSubMachineId != parentScope) continue;
                anyTarget = true;
                const std::string lbl = cd.Name + " (Gate)##SubExit_" + cd.Id;
                if (ImGui::Selectable(lbl.c_str())) emitExitTransition(cd.Id);
            }
            if (!anyTarget) {
                ImGui::TextDisabled("No target nodes in parent scope.");
            }
            ImGui::EndPopup();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("ANIM_SHELF_CLIP_PATH")) {
                if (payload->Data && payload->DataSize > 1) {
                    const std::filesystem::path droppedPath(PathFromUtf8(static_cast<const char*>(payload->Data)));
                    StateDefinition st;
                    st.Id = GenerateAnimationId();
                    st.Name = StripAssetExtension(PathToUtf8(droppedPath.filename()));
                    st.NodeType = AnimationNodeType::Clip;
                    st.ParentSubMachineId = m_ActiveSubMachineId;
                    st.MotionAssetRef = ToPreferredAssetRef(droppedPath);
                    st.Loop = true;
                    const ImVec2 dropG = m_ControllerCanvas.ScreenToGraph(ImGui::GetMousePos());
                    st.GraphPosition = glm::vec2(dropG.x, dropG.y);
                    AddControllerState(st);
                }
            }
            ImGui::EndDragDropTarget();
        }
        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    void AnimationStudioPanel::RenderControllerAuthoringPane(float height) {
        const float paneW = ImGui::GetContentRegionAvail().x;
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 34.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimControllerAuthoringPane", ImVec2(paneW, height), false);
        DrawStudioPaneShell(ImGui::GetWindowDrawList(), panePos, ImVec2(panePos.x + paneW, panePos.y + height), kHeaderH);

        ImGui::SetCursorPos(ImVec2(4.0f, 2.0f));
        static const StudioTabItem kCtrlTabs[] = {
            { "Inspector", nullptr, false },
            { "Params",    nullptr, false },
            { "Masks",     nullptr, false },
            { "Layers",    nullptr, false },
            { "Actions",   nullptr, false }
        };
        int activeTab = static_cast<int>(m_ControllerTab);
        if (DrawUnderlineTabStrip("##CtrlAuthTabs", kCtrlTabs, 5, activeTab, 30.0f)) {
            m_ControllerTab = static_cast<ControllerAuthoringTab>(activeTab);
        }

        ImGui::SetCursorPos(ImVec2(paneW - 32.0f, 5.0f));
        if (EditorWidgets::HudIconButton("##CtrlReloadBtn", KITE_ICON_REFRESH, false, "Reload Controller", {}, ImVec2(24.0f, 24.0f))) {
            ReloadControllerDocument(false);
        }

        ImGui::SetCursorPos(ImVec2(10.0f, kHeaderH + 8.0f));
        ImGui::BeginChild("##AnimCtrlAuthBody", ImVec2(std::max(40.0f, paneW - 20.0f), std::max(40.0f, height - kHeaderH - 12.0f)), false);
        switch (m_ControllerTab) {
            case ControllerAuthoringTab::Inspector:  RenderControllerInspectorTab(); break;
            case ControllerAuthoringTab::Parameters: RenderControllerParametersTab(); break;
            case ControllerAuthoringTab::Masks:      RenderControllerMasksTab(); break;
            case ControllerAuthoringTab::Layers:     RenderControllerLayersTab(); break;
            case ControllerAuthoringTab::Actions:    RenderControllerActionsTab(); break;
        }
        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();

        if (m_RequestOpenPoseDbModal) {
            ImGui::OpenPopup("Build PoseSearchDatabase##BuildPoseSearchDbModal");
            m_RequestOpenPoseDbModal = false;
        }
        if (ImGui::BeginPopupModal("Build PoseSearchDatabase##BuildPoseSearchDbModal", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            if (!m_PoseDbModalInitialized) {
                std::snprintf(m_PoseDbNameBuf, sizeof(m_PoseDbNameBuf), "%s", "LocomotionPoseDB");
                m_PoseDbPelvisBone.clear();
                m_PoseDbLeftFootBone.clear();
                m_PoseDbRightFootBone.clear();
                if (m_Skeleton) {
                    auto pickBone = [&](std::initializer_list<const char*> tokens) -> std::string {
                        for (const auto& b : m_Skeleton->GetBones()) {
                            std::string low = b.Name;
                            std::transform(low.begin(), low.end(), low.begin(),
                                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                            for (const char* tok : tokens) {
                                if (low == tok) return b.Name;
                            }
                        }
                        for (const auto& b : m_Skeleton->GetBones()) {
                            std::string low = b.Name;
                            std::transform(low.begin(), low.end(), low.begin(),
                                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                            for (const char* tok : tokens) {
                                if (low.find(tok) != std::string::npos) return b.Name;
                            }
                        }
                        return {};
                    };
                    m_PoseDbPelvisBone = pickBone({ "pelvis", "hips" });
                    m_PoseDbLeftFootBone = pickBone({ "foot_l", "leftfoot", "l_foot" });
                    m_PoseDbRightFootBone = pickBone({ "foot_r", "rightfoot", "r_foot" });
                }
                m_PoseDbSelectedClips.assign(m_CompatibleClipPaths.size(), 0);
                size_t locoCount = 0;
                for (size_t i = 0; i < m_CompatibleClipPaths.size(); ++i) {
                    std::string stem = StripAssetExtension(PathToUtf8(m_CompatibleClipPaths[i].filename()));
                    std::transform(stem.begin(), stem.end(), stem.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    if (stem.find("walk") != std::string::npos ||
                        stem.find("jog") != std::string::npos ||
                        stem.find("run") != std::string::npos ||
                        stem.find("idle") != std::string::npos) {
                        m_PoseDbSelectedClips[i] = 1;
                        ++locoCount;
                    }
                }
                if (locoCount == 0 && !m_PoseDbSelectedClips.empty()) {
                    std::fill(m_PoseDbSelectedClips.begin(), m_PoseDbSelectedClips.end(), uint8_t(1));
                }
                m_PoseDbModalInitialized = true;
            }
            if (m_PoseDbSelectedClips.size() != m_CompatibleClipPaths.size()) {
                m_PoseDbSelectedClips.resize(m_CompatibleClipPaths.size(), 0);
            }

            ImGui::SetNextItemWidth(320.0f);
            ImGui::InputText("Database Name##PSDBName", m_PoseDbNameBuf, sizeof(m_PoseDbNameBuf));

            if (m_Skeleton) {
                auto boneCombo = [&](const char* lbl, std::string& target) {
                    ImGui::SetNextItemWidth(220.0f);
                    if (ImGui::BeginCombo(lbl, target.empty() ? "<Select Bone>" : target.c_str())) {
                        for (const auto& b : m_Skeleton->GetBones()) {
                            if (ImGui::Selectable(b.Name.c_str(), target == b.Name)) {
                                target = b.Name;
                            }
                        }
                        ImGui::EndCombo();
                    }
                };
                boneCombo("Pelvis Bone##PSDB", m_PoseDbPelvisBone);
                boneCombo("Left Foot Bone##PSDB", m_PoseDbLeftFootBone);
                boneCombo("Right Foot Bone##PSDB", m_PoseDbRightFootBone);
            }

            ImGui::Separator();
            ImGui::Text("Clips (%zu compatible):", m_CompatibleClipPaths.size());
            ImGui::SameLine();
            if (ImGui::SmallButton("All##PSDBAll")) {
                std::fill(m_PoseDbSelectedClips.begin(), m_PoseDbSelectedClips.end(), uint8_t(1));
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Locomotion##PSDBLoco")) {
                for (size_t i = 0; i < m_CompatibleClipPaths.size(); ++i) {
                    std::string stem = StripAssetExtension(PathToUtf8(m_CompatibleClipPaths[i].filename()));
                    std::transform(stem.begin(), stem.end(), stem.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    m_PoseDbSelectedClips[i] = (stem.find("walk") != std::string::npos ||
                                                stem.find("jog") != std::string::npos ||
                                                stem.find("run") != std::string::npos ||
                                                stem.find("idle") != std::string::npos) ? 1 : 0;
                }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear##PSDBClear")) {
                std::fill(m_PoseDbSelectedClips.begin(), m_PoseDbSelectedClips.end(), uint8_t(0));
            }

            ImGui::BeginChild("##PSDBClipList", ImVec2(420.0f, 150.0f), true);
            for (size_t i = 0; i < m_CompatibleClipPaths.size(); ++i) {
                bool sel = (m_PoseDbSelectedClips[i] != 0);
                const std::string lbl = StripAssetExtension(PathToUtf8(m_CompatibleClipPaths[i].filename()));
                if (ImGui::Checkbox(lbl.c_str(), &sel)) {
                    m_PoseDbSelectedClips[i] = sel ? 1 : 0;
                }
            }
            ImGui::EndChild();

            ImGui::Separator();
            ImGui::SetNextItemWidth(110.0f);
            ImGui::DragFloat("Sample Rate##PSDB", &m_PoseDbSampleRate, 1.0f, 10.0f, 120.0f, "%.0f Hz");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(110.0f);
            ImGui::DragFloat("Inertialize##PSDB", &m_PoseDbInertializeSec, 0.02f, 0.0f, 1.0f, "%.2f s");

            ImGui::SetNextItemWidth(110.0f);
            ImGui::DragFloat("Traj Wt##PSDB", &m_PoseDbTrajectoryWeight, 0.05f, 0.0f, 10.0f, "%.2f");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(110.0f);
            ImGui::DragFloat("Pose Wt##PSDB", &m_PoseDbPoseWeight, 0.05f, 0.0f, 10.0f, "%.2f");

            ImGui::SetNextItemWidth(110.0f);
            ImGui::DragFloat("Vel Wt##PSDB", &m_PoseDbVelocityWeight, 0.05f, 0.0f, 10.0f, "%.2f");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(110.0f);
            ImGui::DragFloat("Cont. Bias##PSDB", &m_PoseDbContinuingBias, 0.01f, -2.0f, 0.0f, "%.2f");

            if (!m_PoseDbModalError.empty()) {
                ImGui::TextColored(EditorTheme::StopRed, "%s", m_PoseDbModalError.c_str());
            }

            ImGui::Spacing();
            if (EditorWidgets::AccentButton("Build & Assign##PSDBBuild", EditorTheme::AccentPrimary, ImVec2(140.0f, 26.0f))) {
                PoseSearchDatabaseDefinition dbDef;
                dbDef.Name = m_PoseDbNameBuf[0] ? m_PoseDbNameBuf : "LocomotionPoseDB";
                dbDef.PelvisBoneName = m_PoseDbPelvisBone.empty() ? "Hips" : m_PoseDbPelvisBone;
                dbDef.LeftFootBoneName = m_PoseDbLeftFootBone.empty() ? "LeftFoot" : m_PoseDbLeftFootBone;
                dbDef.RightFootBoneName = m_PoseDbRightFootBone.empty() ? "RightFoot" : m_PoseDbRightFootBone;
                dbDef.SampleRate = std::clamp(m_PoseDbSampleRate, 10.0f, 120.0f);
                dbDef.TrajectoryWeight = std::max(0.0f, m_PoseDbTrajectoryWeight);
                dbDef.PoseWeight = std::max(0.0f, m_PoseDbPoseWeight);
                dbDef.VelocityWeight = std::max(0.0f, m_PoseDbVelocityWeight);
                dbDef.ContinuingPoseBias = m_PoseDbContinuingBias;
                dbDef.InertializeDuration = std::max(0.0f, m_PoseDbInertializeSec);
                for (size_t i = 0; i < m_CompatibleClipPaths.size(); ++i) {
                    if (m_PoseDbSelectedClips[i] != 0) {
                        dbDef.ClipRefs.push_back(ToPreferredAssetRef(m_CompatibleClipPaths[i]));
                    }
                }
                std::filesystem::path baseDir;
                if (!m_ControllerDoc.GetFilePath().empty()) {
                    baseDir = PathFromUtf8(m_ControllerDoc.GetFilePath()).parent_path();
                } else if (!m_SkeletonPath.empty()) {
                    baseDir = m_SkeletonPath.parent_path();
                } else {
                    baseDir = FileSystem::GetAssetDirectory();
                }
                const std::filesystem::path outPath = baseDir / (dbDef.Name + ".kiteasset");
                std::string buildErr;
                if (BuildAndSavePoseSearchDatabase(dbDef, outPath, &buildErr)) {
                    if (const StateDefinition* targetSt = m_ControllerDoc.GetDefinition().FindState(m_PoseDbTargetStateId)) {
                        StateDefinition edited = *targetSt;
                        edited.NodeType = AnimationNodeType::MotionMatching;
                        edited.MotionAssetRef = ToPreferredAssetRef(outPath);
                        UpdateControllerState(edited);
                    }
                    m_PoseDbModalError.clear();
                    ImGui::CloseCurrentPopup();
                } else {
                    m_PoseDbModalError = buildErr.empty() ? "Failed building PoseSearchDatabase." : buildErr;
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel##PSDBCancel", ImVec2(80.0f, 26.0f))) {
                m_PoseDbModalError.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }

    void AnimationStudioPanel::RenderControllerMode(float height) {
        ImGui::BeginChild("##AnimControllerCompact", ImVec2(0.0f, height), true);
        RenderControllerAuthoringPane(height * 0.62f);
        ImGui::BeginChild("##AnimControllerCompactTelemetry", ImVec2(0.0f, 0.0f), true);
        RenderControllerTelemetrySection();
        ImGui::EndChild();
        ImGui::EndChild();
    }

    bool AnimationStudioPanel::AddControllerPoseGraphNode(const std::string& nodeType,
                                                          const std::string& name,
                                                          const std::string& targetRef,
                                                          std::string* outError) {
        if (nodeType.empty()) {
            if (outError) *outError = "PoseGraph nodeType cannot be empty";
            return false;
        }
        PoseGraphNodeDefinition pgNode;
        pgNode.Id = GenerateAnimationId();
        pgNode.Name = name.empty() ? nodeType : name;
        pgNode.NodeType = nodeType;
        pgNode.TargetRef = targetRef;
        size_t newIdx = 0;
        const bool ok = m_ControllerDoc.Modify("Add PoseVM Node", [&](AnimatorControllerDefinition& d) {
            newIdx = d.PoseGraphNodes.size();
            d.PoseGraphNodes.push_back(std::move(pgNode));
            ++d.LayoutRevision;
            return true;
        }, outError);
        if (ok) {
            m_SelectedPoseNodeIdx = static_cast<int>(newIdx);
            RefreshControllerAfterUndoRedo();
        }
        return ok;
    }

    bool AnimationStudioPanel::UpdateControllerPoseGraphNode(size_t index,
                                                             const PoseGraphNodeDefinition& updated,
                                                             std::string* outError) {
        if (index >= m_ControllerDoc.GetDefinition().PoseGraphNodes.size()) {
            if (outError) *outError = "PoseGraph node index out of range";
            return false;
        }
        if (updated.NodeType.empty()) {
            if (outError) *outError = "PoseGraph nodeType cannot be empty";
            return false;
        }
        const bool ok = m_ControllerDoc.Modify("Edit PoseVM Node", [&](AnimatorControllerDefinition& d) {
            if (index >= d.PoseGraphNodes.size()) return false;
            PoseGraphNodeDefinition copy = updated;
            if (copy.Id.empty()) copy.Id = d.PoseGraphNodes[index].Id;
            d.PoseGraphNodes[index] = std::move(copy);
            ++d.LayoutRevision;
            return true;
        }, outError);
        if (ok) {
            RefreshControllerAfterUndoRedo();
        }
        return ok;
    }

    bool AnimationStudioPanel::RemoveControllerPoseGraphNode(size_t index, std::string* outError) {
        if (index >= m_ControllerDoc.GetDefinition().PoseGraphNodes.size()) {
            if (outError) *outError = "PoseGraph node index out of range";
            return false;
        }
        const bool ok = m_ControllerDoc.Modify("Remove PoseVM Node", [&](AnimatorControllerDefinition& d) {
            if (index >= d.PoseGraphNodes.size()) return false;
            const AnimationId removedId = d.PoseGraphNodes[index].Id;
            d.PoseGraphNodes.erase(d.PoseGraphNodes.begin() + static_cast<ptrdiff_t>(index));
            d.PoseGraphLinks.erase(
                std::remove_if(d.PoseGraphLinks.begin(), d.PoseGraphLinks.end(),
                               [&](const PoseGraphLinkDefinition& lk) {
                                   return lk.FromNodeId == removedId || lk.ToNodeId == removedId;
                               }),
                d.PoseGraphLinks.end());
            ++d.LayoutRevision;
            return true;
        }, outError);
        if (ok) {
            const int newCount = static_cast<int>(m_ControllerDoc.GetDefinition().PoseGraphNodes.size());
            if (newCount == 0) {
                m_SelectedPoseNodeIdx = -1;
            } else if (m_SelectedPoseNodeIdx >= newCount) {
                m_SelectedPoseNodeIdx = newCount - 1;
            }
            RefreshControllerAfterUndoRedo();
        }
        return ok;
    }

    bool AnimationStudioPanel::ReorderControllerPoseGraphNodes(size_t fromIndex, size_t toIndex, std::string* outError) {
        const size_t count = m_ControllerDoc.GetDefinition().PoseGraphNodes.size();
        if (fromIndex >= count || toIndex >= count) {
            if (outError) *outError = "PoseGraph reorder indices out of range";
            return false;
        }
        if (fromIndex == toIndex) return true;
        const bool ok = m_ControllerDoc.Modify("Reorder PoseVM Nodes", [&](AnimatorControllerDefinition& d) {
            if (fromIndex >= d.PoseGraphNodes.size() || toIndex >= d.PoseGraphNodes.size()) return false;
            PoseGraphNodeDefinition item = std::move(d.PoseGraphNodes[fromIndex]);
            d.PoseGraphNodes.erase(d.PoseGraphNodes.begin() + static_cast<ptrdiff_t>(fromIndex));
            d.PoseGraphNodes.insert(d.PoseGraphNodes.begin() + static_cast<ptrdiff_t>(toIndex), std::move(item));
            ++d.LayoutRevision;
            return true;
        }, outError);
        if (ok) {
            m_SelectedPoseNodeIdx = static_cast<int>(toIndex);
            RefreshControllerAfterUndoRedo();
        }
        return ok;
    }

} // namespace Kite
