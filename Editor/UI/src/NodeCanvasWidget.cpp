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

#include <Kite/NodeCanvasWidget.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace Kite {
namespace {

    constexpr float kHeaderHeightGraph = 28.0f;
    constexpr float kSubtitleHeightGraph = 16.0f;
    constexpr float kPinRowHeightGraph = 24.0f;
    constexpr float kBodyPadYGraph = 8.0f;
    constexpr float kDiagnosticStripGraph = 20.0f;
    constexpr float kPinRadiusGraph = 5.5f;
    constexpr float kRightPanDragThresholdPx = 4.0f;

    ImVec2 AddVec2(ImVec2 a, ImVec2 b) { return {a.x + b.x, a.y + b.y}; }
    ImVec2 SubVec2(ImVec2 a, ImVec2 b) { return {a.x - b.x, a.y - b.y}; }
    ImVec2 MulVec2(ImVec2 a, float s) { return {a.x * s, a.y * s}; }

    bool RectContains(ImVec2 rMin, ImVec2 rMax, ImVec2 p) {
        return p.x >= rMin.x && p.x <= rMax.x && p.y >= rMin.y && p.y <= rMax.y;
    }

    bool RectsOverlap(ImVec2 aMin, ImVec2 aMax, ImVec2 bMin, ImVec2 bMax) {
        return aMin.x <= bMax.x && aMax.x >= bMin.x && aMin.y <= bMax.y && aMax.y >= bMin.y;
    }

    float PositiveMod(float value, float period) {
        if (period <= 1e-4f) return 0.0f;
        float r = std::fmod(value, period);
        return r < 0.0f ? r + period : r;
    }

    ImU32 ScaleAlpha(ImU32 col, float alphaScale) {
        const ImU32 a = (col >> IM_COL32_A_SHIFT) & 0xFFu;
        const ImU32 scaled = static_cast<ImU32>(std::clamp(static_cast<float>(a) * alphaScale, 0.0f, 255.0f));
        return (col & ~(0xFFu << IM_COL32_A_SHIFT)) | (scaled << IM_COL32_A_SHIFT);
    }

    ImVec2 EvalCubicBezier(ImVec2 p1, ImVec2 p2, ImVec2 p3, ImVec2 p4, float t) {
        const float u = 1.0f - t;
        const float u2 = u * u;
        const float t2 = t * t;
        const float w1 = u2 * u;
        const float w2 = 3.0f * u2 * t;
        const float w3 = 3.0f * u * t2;
        const float w4 = t2 * t;
        return {
            w1 * p1.x + w2 * p2.x + w3 * p3.x + w4 * p4.x,
            w1 * p1.y + w2 * p2.y + w3 * p3.y + w4 * p4.y
        };
    }

    ImVec2 EvalCubicBezierTangent(ImVec2 p1, ImVec2 p2, ImVec2 p3, ImVec2 p4, float t) {
        const float u = 1.0f - t;
        const float a = 3.0f * u * u;
        const float b = 6.0f * u * t;
        const float c = 3.0f * t * t;
        const ImVec2 raw{
            a * (p2.x - p1.x) + b * (p3.x - p2.x) + c * (p4.x - p3.x),
            a * (p2.y - p1.y) + b * (p3.y - p2.y) + c * (p4.y - p3.y)
        };
        const float len = std::hypot(raw.x, raw.y);
        if (len > 1e-4f) {
            return { raw.x / len, raw.y / len };
        }
        return { 1.0f, 0.0f };
    }

    float PointSegmentDistSq2D(ImVec2 p, ImVec2 a, ImVec2 b) {
        const ImVec2 ab{ b.x - a.x, b.y - a.y };
        const float lenSq = ab.x * ab.x + ab.y * ab.y;
        if (lenSq <= 1e-6f) {
            const float dx = p.x - a.x;
            const float dy = p.y - a.y;
            return dx * dx + dy * dy;
        }
        const float t = std::clamp(((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / lenSq, 0.0f, 1.0f);
        const float cx = a.x + ab.x * t - p.x;
        const float cy = a.y + ab.y * t - p.y;
        return cx * cx + cy * cy;
    }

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

}

    ImU32 NodeCanvasWidget::ColorForValueTypeTag(std::string_view typeTag) {
        if (typeTag == "Float" || typeTag == "float") return IM_COL32(142, 214, 128, 255);
        if (typeTag == "Float2" || typeTag == "float2") return IM_COL32(104, 206, 224, 255);
        if (typeTag == "Float3" || typeTag == "float3") return IM_COL32(236, 194, 96, 255);
        if (typeTag == "Float4" || typeTag == "float4") return IM_COL32(232, 122, 146, 255);
        return IM_COL32(198, 204, 214, 255);
    }

    void NodeCanvasWidget::SetSelection(std::vector<uint64_t> selectedIDs) {
        m_SelectedNodeIDs.clear();
        m_SelectedNodeIDs.reserve(selectedIDs.size());
        for (uint64_t id : selectedIDs) {
            if (id != 0 && std::find(m_SelectedNodeIDs.begin(), m_SelectedNodeIDs.end(), id) == m_SelectedNodeIDs.end()) {
                m_SelectedNodeIDs.push_back(id);
            }
        }
    }

    void NodeCanvasWidget::FocusNode(uint64_t nodeID, float targetZoom) {
        m_PendingFrameAll = false;
        m_PendingFocusNodeID = nodeID;
        m_PendingFocusZoom = targetZoom;
        if (m_HasValidCanvasRect) {
            ApplyPendingFocus();
        }
    }

    void NodeCanvasWidget::OpenCreatePopupAtGraphPos(ImVec2 graphPos,
                                                     std::optional<NodeCanvasPendingLink> pendingLink) {
        m_CreatePopupPending = true;
        m_CreateGraphPos = graphPos;
        m_CreatePendingLink = std::move(pendingLink);
    }

    void NodeCanvasWidget::FrameAll(const NodeCanvasModel& model, float paddingGraph) {
        if (model.Nodes.empty()) return;
        if (!m_HasValidCanvasRect) {
            m_PendingFocusNodeID.reset();
            m_PendingFrameAll = true;
            m_PendingFramePadding = paddingGraph;
            return;
        }
        m_PendingFrameAll = false;
        BuildLayouts(model);
        if (m_Layouts.empty()) return;

        ImVec2 minG = m_Layouts.front().GraphPos;
        ImVec2 maxG = AddVec2(m_Layouts.front().GraphPos, m_Layouts.front().GraphSize);
        for (const auto& layout : m_Layouts) {
            minG.x = std::min(minG.x, layout.GraphPos.x);
            minG.y = std::min(minG.y, layout.GraphPos.y);
            maxG.x = std::max(maxG.x, layout.GraphPos.x + layout.GraphSize.x);
            maxG.y = std::max(maxG.y, layout.GraphPos.y + layout.GraphSize.y);
        }

        const ImVec2 canvasSize = SubVec2(m_CanvasMax, m_CanvasMin);
        const float spanX = std::max(1.0f, (maxG.x - minG.x) + paddingGraph * 2.0f);
        const float spanY = std::max(1.0f, (maxG.y - minG.y) + paddingGraph * 2.0f);
        const float fitZoom = std::clamp(std::min(canvasSize.x / spanX, canvasSize.y / spanY),
                                         m_View.MinZoom, std::min(1.0f, m_View.MaxZoom));
        m_View.Zoom = fitZoom;
        const ImVec2 centerG{(minG.x + maxG.x) * 0.5f, (minG.y + maxG.y) * 0.5f};
        m_View.Pan = SubVec2(MulVec2(canvasSize, 0.5f), MulVec2(centerG, m_View.Zoom));
        m_PendingFocusNodeID.reset();
        BuildLayouts(model);
    }

    ImVec2 NodeCanvasWidget::GraphToScreen(ImVec2 graphPos) const noexcept {
        return AddVec2(m_CanvasMin, AddVec2(m_View.Pan, MulVec2(graphPos, m_View.Zoom)));
    }

    ImVec2 NodeCanvasWidget::ScreenToGraph(ImVec2 screenPos) const noexcept {
        const float invZ = 1.0f / std::max(1e-4f, m_View.Zoom);
        return MulVec2(SubVec2(SubVec2(screenPos, m_CanvasMin), m_View.Pan), invZ);
    }

    std::optional<ImVec4> NodeCanvasWidget::GetNodeScreenRect(uint64_t nodeID) const {
        if (const auto* layout = FindLayout(nodeID)) {
            return ImVec4{layout->ScreenMin.x, layout->ScreenMin.y, layout->ScreenMax.x, layout->ScreenMax.y};
        }
        return std::nullopt;
    }

    std::optional<ImVec2> NodeCanvasWidget::GetPinScreenPos(uint64_t nodeID, bool isOutput, std::string_view pinName) const {
        if (const auto* pin = FindPinLayout(nodeID, isOutput, pinName)) {
            return pin->ScreenCenter;
        }
        return std::nullopt;
    }

    std::optional<ImVec4> NodeCanvasWidget::GetPinInlineRect(uint64_t nodeID, std::string_view pinName) const {
        if (const auto* pin = FindPinLayout(nodeID, false, pinName)) {
            if (pin->HasInlineRect) {
                return pin->InlineScreenRect;
            }
        }
        return std::nullopt;
    }

    uint64_t NodeCanvasWidget::AcceptExternalDrop(std::string_view payloadType,
                                                  std::string_view payloadData,
                                                  ImVec2 screenPos,
                                                  const NodeCanvasCallbacks& callbacks) const {
        if (!callbacks.OnDropPayload) return 0;
        const ImVec2 graphPos = ScreenToGraph(screenPos);
        return callbacks.OnDropPayload(payloadType, payloadData, {graphPos.x, graphPos.y});
    }

    bool NodeCanvasWidget::IsNodeSelected(uint64_t nodeID, const NodeCanvasNode& node) const {
        return node.Selected ||
               std::find(m_SelectedNodeIDs.begin(), m_SelectedNodeIDs.end(), nodeID) != m_SelectedNodeIDs.end();
    }

    void NodeCanvasWidget::CommitSelection(std::vector<uint64_t> nextSelection, const NodeCanvasCallbacks& callbacks) {
        SetSelection(std::move(nextSelection));
        if (callbacks.OnSelectionChanged) {
            callbacks.OnSelectionChanged(m_SelectedNodeIDs);
        }
    }

    const NodeCanvasWidget::NodeLayout* NodeCanvasWidget::FindLayout(uint64_t nodeID) const {
        for (const auto& layout : m_Layouts) {
            if (layout.ID == nodeID) return &layout;
        }
        return nullptr;
    }

    const NodeCanvasWidget::PinLayout* NodeCanvasWidget::FindPinLayout(uint64_t nodeID, bool isOutput, std::string_view pinName) const {
        const auto* node = FindLayout(nodeID);
        if (!node) return nullptr;
        const auto& pins = isOutput ? node->Outputs : node->Inputs;
        for (const auto& pin : pins) {
            if (pin.Name == pinName) return &pin;
        }
        return nullptr;
    }

    bool NodeCanvasWidget::EvaluateWireCompatibility(const WireDragState& drag,
                                                     const PinLayout& candidate,
                                                     const NodeCanvasCallbacks& callbacks,
                                                     std::string* outReason) const {
        if (candidate.IsOutput == drag.SourceIsOutput || candidate.NodeID == drag.SourceNodeID) {
            if (outReason) *outReason = candidate.NodeID == drag.SourceNodeID ? "Cannot connect a node to itself" : "Pins have matching direction";
            return false;
        }
        const uint64_t fromNode = drag.SourceIsOutput ? drag.SourceNodeID : candidate.NodeID;
        const std::string_view fromPin = drag.SourceIsOutput ? std::string_view{drag.SourcePin} : std::string_view{candidate.Name};
        const uint64_t toNode = drag.SourceIsOutput ? candidate.NodeID : drag.SourceNodeID;
        const std::string_view toPin = drag.SourceIsOutput ? std::string_view{candidate.Name} : std::string_view{drag.SourcePin};

        if (callbacks.CanConnect) {
            return callbacks.CanConnect(fromNode, fromPin, toNode, toPin, outReason);
        }
        const auto* fromLayout = FindPinLayout(fromNode, true, fromPin);
        const auto* toLayout = FindPinLayout(toNode, false, toPin);
        if (!fromLayout || !toLayout) return false;
        const bool ok = (fromLayout->TypeTag == toLayout->TypeTag) ||
                        fromLayout->TypeTag == "Float" || fromLayout->TypeTag == "float";
        if (!ok && outReason) *outReason = "Incompatible pin types";
        return ok;
    }

    void NodeCanvasWidget::BuildLayouts(const NodeCanvasModel& model) {
        m_Layouts.clear();
        m_Layouts.reserve(model.Nodes.size());

        const float z = m_View.Zoom;
        for (const auto& node : model.Nodes) {
            NodeLayout layout;
            layout.ID = node.ID;
            layout.GraphPos = ImVec2{node.Position[0], node.Position[1]};
            layout.Selected = IsNodeSelected(node.ID, node);

            bool hasWideInline = false;
            for (const auto& p : node.Inputs) {
                if (p.EditableDefault && !p.Connected && p.ComponentCount >= 3) {
                    hasWideInline = true;
                    break;
                }
            }
            const float subH = node.Subtitle.empty() ? 0.0f : kSubtitleHeightGraph;
            const float widthG = std::max(hasWideInline ? 248.0f : 204.0f, node.MinWidth);
            const size_t rows = std::max<size_t>(1, std::max(node.Inputs.size(), node.Outputs.size()));
            const float diagG = node.HasError ? kDiagnosticStripGraph : 0.0f;
            const float heightG = model.StateMachineEdgeRouting
                ? (kHeaderHeightGraph + subH + (node.HasError ? kDiagnosticStripGraph : 6.0f))
                : (kHeaderHeightGraph + subH + kBodyPadYGraph * 2.0f +
                   static_cast<float>(rows) * kPinRowHeightGraph + diagG);
            layout.GraphSize = ImVec2{widthG, heightG};
            layout.ScreenMin = GraphToScreen(layout.GraphPos);
            layout.ScreenMax = GraphToScreen(AddVec2(layout.GraphPos, layout.GraphSize));

            const float pinRadiusS = std::max(3.0f, kPinRadiusGraph * z);
            const float firstRowCenterG = node.Position[1] + kHeaderHeightGraph + subH + kBodyPadYGraph + kPinRowHeightGraph * 0.5f;

            layout.Inputs.reserve(node.Inputs.size());
            for (size_t i = 0; i < node.Inputs.size(); ++i) {
                const auto& p = node.Inputs[i];
                const float rowYG = model.StateMachineEdgeRouting
                    ? (node.Position[1] + heightG * 0.5f +
                       (node.Inputs.size() > 1 ? (static_cast<float>(i) - 0.5f * static_cast<float>(node.Inputs.size() - 1)) * 14.0f : 0.0f))
                    : (firstRowCenterG + static_cast<float>(i) * kPinRowHeightGraph);
                const ImVec2 centerS = GraphToScreen({node.Position[0], rowYG});
                PinLayout pl;
                pl.NodeID = node.ID;
                pl.Name = p.Name;
                pl.IsOutput = false;
                pl.ScreenCenter = centerS;
                pl.Radius = pinRadiusS;
                pl.Color = p.Color;
                pl.Connected = p.Connected;
                pl.TypeTag = p.TypeTag;
                pl.InlineSummary = p.InlineSummary;
                pl.EditableDefault = p.EditableDefault;
                pl.ComponentCount = p.ComponentCount;
                pl.DefaultValues = p.DefaultValues;
                if (!model.StateMachineEdgeRouting && p.EditableDefault && !p.Connected && p.ComponentCount > 0 && z >= 0.60f) {
                    const float inlineW = std::max(54.0f, (widthG * 0.50f) * z);
                    const float inlineH = std::max(14.0f, 18.0f * z);
                    const float inlineX = layout.ScreenMin.x + (widthG * 0.44f) * z;
                    const float inlineY = centerS.y - inlineH * 0.5f;
                    pl.InlineScreenRect = ImVec4{inlineX, inlineY, inlineX + inlineW, inlineY + inlineH};
                    pl.HasInlineRect = RectContains(m_CanvasMin, m_CanvasMax, {inlineX, inlineY}) &&
                                       RectContains(m_CanvasMin, m_CanvasMax, {inlineX + inlineW, inlineY + inlineH});
                }
                layout.Inputs.push_back(std::move(pl));
            }

            layout.Outputs.reserve(node.Outputs.size());
            for (size_t i = 0; i < node.Outputs.size(); ++i) {
                const auto& p = node.Outputs[i];
                const float rowYG = model.StateMachineEdgeRouting
                    ? (node.Position[1] + heightG * 0.5f +
                       (node.Outputs.size() > 1 ? (static_cast<float>(i) - 0.5f * static_cast<float>(node.Outputs.size() - 1)) * 14.0f : 0.0f))
                    : (firstRowCenterG + static_cast<float>(i) * kPinRowHeightGraph);
                const ImVec2 centerS = GraphToScreen({node.Position[0] + widthG, rowYG});
                layout.Outputs.push_back({node.ID, p.Name, true, centerS, pinRadiusS, p.Color, p.Connected, p.TypeTag, p.InlineSummary});
            }

            m_Layouts.push_back(std::move(layout));
        }
    }

    void NodeCanvasWidget::ApplyPendingFocus() {
        if (!m_PendingFocusNodeID || !m_HasValidCanvasRect) return;
        const auto* layout = FindLayout(*m_PendingFocusNodeID);
        if (!layout) {
            m_PendingFocusNodeID.reset();
            return;
        }
        if (m_PendingFocusZoom > 0.0f) {
            m_View.Zoom = std::clamp(m_PendingFocusZoom, m_View.MinZoom, m_View.MaxZoom);
        }
        const ImVec2 canvasSize = SubVec2(m_CanvasMax, m_CanvasMin);
        const ImVec2 nodeCenterG = AddVec2(layout->GraphPos, MulVec2(layout->GraphSize, 0.5f));
        m_View.Pan = SubVec2(MulVec2(canvasSize, 0.5f), MulVec2(nodeCenterG, m_View.Zoom));
        m_PendingFocusNodeID.reset();
        m_PendingFocusZoom = -1.0f;
    }

    void NodeCanvasWidget::DrawGrid(ImDrawList* drawList) const {
        drawList->AddRectFilled(m_CanvasMin, m_CanvasMax, IM_COL32(22, 24, 29, 255));

        const float minorPx = std::max(4.0f, m_View.GridMinorStep * m_View.Zoom);
        const float majorPx = minorPx * std::max(2.0f, m_View.GridMajorMultiplier);
        const float minorAlpha = std::clamp((m_View.Zoom - 0.30f) / 0.45f, 0.0f, 1.0f);

        if (minorAlpha > 0.02f) {
            const ImU32 minorCol = ScaleAlpha(IM_COL32(42, 46, 55, 255), minorAlpha);
            const float startX = m_CanvasMin.x + PositiveMod(m_View.Pan.x, minorPx);
            const float startY = m_CanvasMin.y + PositiveMod(m_View.Pan.y, minorPx);
            for (float x = startX; x < m_CanvasMax.x; x += minorPx) {
                drawList->AddLine({x, m_CanvasMin.y}, {x, m_CanvasMax.y}, minorCol, 1.0f);
            }
            for (float y = startY; y < m_CanvasMax.y; y += minorPx) {
                drawList->AddLine({m_CanvasMin.x, y}, {m_CanvasMax.x, y}, minorCol, 1.0f);
            }
        }

        const ImU32 majorCol = IM_COL32(58, 63, 76, 255);
        const float majorX = m_CanvasMin.x + PositiveMod(m_View.Pan.x, majorPx);
        const float majorY = m_CanvasMin.y + PositiveMod(m_View.Pan.y, majorPx);
        for (float x = majorX; x < m_CanvasMax.x; x += majorPx) {
            drawList->AddLine({x, m_CanvasMin.y}, {x, m_CanvasMax.y}, majorCol, 1.2f);
        }
        for (float y = majorY; y < m_CanvasMax.y; y += majorPx) {
            drawList->AddLine({m_CanvasMin.x, y}, {m_CanvasMax.x, y}, majorCol, 1.2f);
        }
    }

    bool NodeCanvasWidget::ComputeWireGeometry(size_t wireIndex, const NodeCanvasModel& model, WireGeometry& outGeom) const {
        if (wireIndex >= model.Wires.size()) return false;
        const auto& wire = model.Wires[wireIndex];
        const float z = m_View.Zoom;

        bool hasReverse = false;
        size_t sameDirCount = 0;
        size_t sameDirRank = 0;
        if (wire.FromNodeID != wire.ToNodeID) {
            for (size_t i = 0; i < model.Wires.size(); ++i) {
                const auto& other = model.Wires[i];
                if (other.FromNodeID == wire.ToNodeID && other.ToNodeID == wire.FromNodeID) {
                    hasReverse = true;
                }
                if (other.FromNodeID == wire.FromNodeID && other.ToNodeID == wire.ToNodeID) {
                    if (i == wireIndex) sameDirRank = sameDirCount;
                    ++sameDirCount;
                }
            }
        }

        if (model.StateMachineEdgeRouting && wire.FromNodeID != wire.ToNodeID) {
            const NodeLayout* fromLayout = FindLayout(wire.FromNodeID);
            const NodeLayout* toLayout = FindLayout(wire.ToNodeID);
            if (fromLayout && toLayout) {
                const ImVec2 cA = MulVec2(AddVec2(fromLayout->ScreenMin, fromLayout->ScreenMax), 0.5f);
                const ImVec2 cB = MulVec2(AddVec2(toLayout->ScreenMin, toLayout->ScreenMax), 0.5f);
                const ImVec2 cd = SubVec2(cB, cA);
                const float cLen = std::hypot(cd.x, cd.y);
                const ImVec2 cDir = (cLen > 1e-3f) ? ImVec2{ cd.x / cLen, cd.y / cLen } : ImVec2{ 1.0f, 0.0f };
                const ImVec2 cPerp{ -cDir.y, cDir.x };

                float laneOffset = 0.0f;
                if (hasReverse) {
                    laneOffset += 10.0f * z;
                }
                if (sameDirCount > 1) {
                    laneOffset += (static_cast<float>(sameDirRank) - 0.5f * static_cast<float>(sameDirCount - 1)) * 12.0f * z;
                }

                auto intersectRayFromInsideRect = [](ImVec2 origin, ImVec2 rDir, ImVec2 rMin, ImVec2 rMax) -> ImVec2 {
                    const float pad = 2.0f;
                    const float loX = std::min(rMin.x + pad, rMax.x);
                    const float hiX = std::max(rMax.x - pad, rMin.x);
                    const float loY = std::min(rMin.y + pad, rMax.y);
                    const float hiY = std::max(rMax.y - pad, rMin.y);
                    origin.x = std::clamp(origin.x, loX, hiX);
                    origin.y = std::clamp(origin.y, loY, hiY);

                    float tx = FLT_MAX;
                    if (rDir.x > 1e-5f) tx = (rMax.x - origin.x) / rDir.x;
                    else if (rDir.x < -1e-5f) tx = (rMin.x - origin.x) / rDir.x;

                    float ty = FLT_MAX;
                    if (rDir.y > 1e-5f) ty = (rMax.y - origin.y) / rDir.y;
                    else if (rDir.y < -1e-5f) ty = (rMin.y - origin.y) / rDir.y;

                    const float tExit = std::max(0.0f, std::min(tx, ty)) + 2.0f;
                    return AddVec2(origin, MulVec2(rDir, tExit));
                };

                const ImVec2 oA = AddVec2(cA, MulVec2(cPerp, laneOffset));
                const ImVec2 oB = AddVec2(cB, MulVec2(cPerp, laneOffset));
                const ImVec2 sp1 = intersectRayFromInsideRect(oA, cDir, fromLayout->ScreenMin, fromLayout->ScreenMax);
                const ImVec2 sp4 = intersectRayFromInsideRect(oB, { -cDir.x, -cDir.y }, toLayout->ScreenMin, toLayout->ScreenMax);

                outGeom.P1 = sp1;
                outGeom.P2 = AddVec2(sp1, MulVec2(SubVec2(sp4, sp1), 0.3333f));
                outGeom.P3 = AddVec2(sp1, MulVec2(SubVec2(sp4, sp1), 0.6667f));
                outGeom.P4 = sp4;
                const float arrowT = hasReverse ? 0.56f : 0.50f;
                outGeom.Midpoint = EvalCubicBezier(outGeom.P1, outGeom.P2, outGeom.P3, outGeom.P4, arrowT);
                outGeom.MidTangent = cDir;
                outGeom.Perp = cPerp;
                return true;
            }
        }

        const auto* fromPin = FindPinLayout(wire.FromNodeID, true, wire.FromPin);
        const auto* toPin = FindPinLayout(wire.ToNodeID, false, wire.ToPin);
        if (!fromPin || !toPin) return false;

        ImVec2 p1 = fromPin->ScreenCenter;
        ImVec2 p4 = toPin->ScreenCenter;

        if (wire.FromNodeID == wire.ToNodeID) {
            size_t sameSelfCount = 0;
            size_t selfRank = 0;
            for (size_t i = 0; i < model.Wires.size(); ++i) {
                if (model.Wires[i].FromNodeID == wire.FromNodeID && model.Wires[i].ToNodeID == wire.ToNodeID) {
                    if (i == wireIndex) selfRank = sameSelfCount;
                    ++sameSelfCount;
                }
            }
            const float arcLift = (72.0f + static_cast<float>(selfRank) * 24.0f) * z;
            const float arcOut = 54.0f * z;
            const ImVec2 p2{ p1.x + arcOut, p1.y - arcLift };
            const ImVec2 p3{ p4.x - arcOut, p4.y - arcLift };
            outGeom.P1 = p1;
            outGeom.P2 = p2;
            outGeom.P3 = p3;
            outGeom.P4 = p4;
            outGeom.Midpoint = EvalCubicBezier(p1, p2, p3, p4, 0.5f);
            outGeom.MidTangent = EvalCubicBezierTangent(p1, p2, p3, p4, 0.5f);
            outGeom.Perp = { 0.0f, -1.0f };
            return true;
        }

        const ImVec2 delta = SubVec2(p4, p1);
        const float chordLen = std::hypot(delta.x, delta.y);
        const ImVec2 dir = (chordLen > 1e-3f)
            ? ImVec2{ delta.x / chordLen, delta.y / chordLen }
            : ImVec2{ 1.0f, 0.0f };
        const ImVec2 perp{ -dir.y, dir.x };

        float signedOffset = 0.0f;
        if (hasReverse) {
            signedOffset += 30.0f * z;
        }
        if (sameDirCount > 1) {
            signedOffset += (static_cast<float>(sameDirRank) - 0.5f * static_cast<float>(sameDirCount - 1)) * 18.0f * z;
        }

        p1 = AddVec2(p1, MulVec2(perp, signedOffset * 0.25f));
        p4 = AddVec2(p4, MulVec2(perp, signedOffset * 0.25f));
        const float dx = std::max(45.0f * z, std::abs(p4.x - p1.x) * 0.5f);
        const ImVec2 p2 = AddVec2({ p1.x + dx, p1.y }, MulVec2(perp, signedOffset));
        const ImVec2 p3 = AddVec2({ p4.x - dx, p4.y }, MulVec2(perp, signedOffset));

        outGeom.P1 = p1;
        outGeom.P2 = p2;
        outGeom.P3 = p3;
        outGeom.P4 = p4;
        outGeom.Midpoint = EvalCubicBezier(p1, p2, p3, p4, 0.5f);
        outGeom.MidTangent = EvalCubicBezierTangent(p1, p2, p3, p4, 0.5f);
        outGeom.Perp = perp;
        return true;
    }

    std::optional<ImVec2> NodeCanvasWidget::GetWireMidpointScreenPos(size_t wireIndex, const NodeCanvasModel& model) const {
        WireGeometry geom;
        if (!ComputeWireGeometry(wireIndex, model, geom)) return std::nullopt;
        return geom.Midpoint;
    }

    std::optional<size_t> NodeCanvasWidget::HitTestWire(ImVec2 screenPos, const NodeCanvasModel& model, float maxDistPx) const {
        const float maxSq = maxDistPx * maxDistPx;
        float bestSq = maxSq;
        std::optional<size_t> bestIdx;
        constexpr int kSegments = 16;
        for (size_t wi = 0; wi < model.Wires.size(); ++wi) {
            if (model.Wires[wi].NonInteractive) continue;
            WireGeometry geom;
            if (!ComputeWireGeometry(wi, model, geom)) continue;
            ImVec2 prev = geom.P1;
            for (int s = 1; s <= kSegments; ++s) {
                const float t = static_cast<float>(s) / static_cast<float>(kSegments);
                const ImVec2 cur = EvalCubicBezier(geom.P1, geom.P2, geom.P3, geom.P4, t);
                const float dSq = PointSegmentDistSq2D(screenPos, prev, cur);
                if (dSq <= bestSq) {
                    bestSq = dSq;
                    bestIdx = wi;
                }
                prev = cur;
            }
        }
        return bestIdx;
    }

    void NodeCanvasWidget::DrawWires(ImDrawList* drawList, const NodeCanvasModel& model) const {
        const float thickness = std::clamp(2.2f * m_View.Zoom, 1.4f, 4.5f);
        ImFont* font = ImGui::GetFont();
        const float labelFontSize = std::clamp(ImGui::GetFontSize() * m_View.Zoom * 0.85f, 7.0f, 18.0f);

        std::vector<uint64_t> focusedNodes = m_SelectedNodeIDs;
        for (const auto& node : model.Nodes) {
            if (node.Selected && std::find(focusedNodes.begin(), focusedNodes.end(), node.ID) == focusedNodes.end()) {
                focusedNodes.push_back(node.ID);
            }
        }
        if (m_HoveredNodeID.has_value() &&
            std::find(focusedNodes.begin(), focusedNodes.end(), *m_HoveredNodeID) == focusedNodes.end()) {
            focusedNodes.push_back(*m_HoveredNodeID);
        }
        bool anyWireSelected = false;
        for (const auto& w : model.Wires) {
            if (w.Selected) { anyWireSelected = true; break; }
        }
        const bool hasFocusContext = !focusedNodes.empty() || m_SelectedWireIndex.has_value() ||
                                     m_HoveredWireIndex.has_value() || anyWireSelected;

        std::vector<ImVec4> placedLabelRects;
        placedLabelRects.reserve(model.Wires.size());

        auto drawSingleWire = [&](size_t wi, bool prominentPass) {
            const auto& wire = model.Wires[wi];
            const bool isSelected = wire.Selected || (m_SelectedWireIndex && *m_SelectedWireIndex == wi);
            const bool isHovered = (m_HoveredWireIndex && *m_HoveredWireIndex == wi);
            const bool isFading = (wire.FadeHighlight > 0.0f);
            const bool isConnectedToFocus =
                std::find(focusedNodes.begin(), focusedNodes.end(), wire.FromNodeID) != focusedNodes.end() ||
                std::find(focusedNodes.begin(), focusedNodes.end(), wire.ToNodeID) != focusedNodes.end();
            const bool isProminent = isSelected || isHovered || isFading || isConnectedToFocus;

            if (isProminent != prominentPass) return;

            WireGeometry geom;
            if (!ComputeWireGeometry(wi, model, geom)) return;

            const bool isDimmed = model.FocusDimUnrelatedWires && hasFocusContext && !isProminent;
            const float curThickness = isDimmed ? (thickness * 0.85f) : thickness;

            if (wire.Dashed) {
                ImU32 dashCol = wire.Color;
                if (isDimmed) {
                    dashCol = ScaleAlpha(dashCol, 0.28f);
                } else if (isConnectedToFocus) {
                    dashCol = ScaleAlpha(dashCol, 1.0f);
                }
                constexpr int kDashSteps = 20;
                const float dashThickness = std::max(1.0f, curThickness * 0.8f);
                for (int s = 0; s < kDashSteps; s += 2) {
                    const float t0 = static_cast<float>(s) / static_cast<float>(kDashSteps);
                    const float t1 = static_cast<float>(std::min(s + 1, kDashSteps)) / static_cast<float>(kDashSteps);
                    drawList->AddLine(EvalCubicBezier(geom.P1, geom.P2, geom.P3, geom.P4, t0),
                                      EvalCubicBezier(geom.P1, geom.P2, geom.P3, geom.P4, t1),
                                      dashCol, dashThickness);
                }
                if (wire.Directed) {
                    const float arrowLen = std::clamp(8.5f * m_View.Zoom, 5.0f, 14.0f);
                    const float arrowHalfW = arrowLen * 0.50f;
                    const ImVec2 fwd = geom.MidTangent;
                    const ImVec2 right{ -fwd.y, fwd.x };
                    const ImVec2 tip = AddVec2(geom.Midpoint, MulVec2(fwd, arrowLen * 0.55f));
                    const ImVec2 baseCenter = SubVec2(geom.Midpoint, MulVec2(fwd, arrowLen * 0.45f));
                    const ImVec2 b0 = AddVec2(baseCenter, MulVec2(right, arrowHalfW));
                    const ImVec2 b1 = SubVec2(baseCenter, MulVec2(right, arrowHalfW));
                    drawList->AddTriangleFilled(tip, b0, b1, dashCol);
                }
                return;
            }

            if (isSelected) {
                drawList->AddBezierCubic(geom.P1, geom.P2, geom.P3, geom.P4, IM_COL32(255, 224, 128, 130), curThickness + 3.5f);
            } else if (isFading) {
                drawList->AddBezierCubic(geom.P1, geom.P2, geom.P3, geom.P4, IM_COL32(82, 236, 175, 110), curThickness + 3.0f);
            } else if (isHovered) {
                drawList->AddBezierCubic(geom.P1, geom.P2, geom.P3, geom.P4, IM_COL32(200, 220, 255, 90), curThickness + 2.0f);
            }

            ImU32 strokeCol = isFading
                ? IM_COL32(88, 240, 175, 255)
                : (isSelected ? IM_COL32(255, 212, 84, 255) : wire.Color);
            if (isDimmed) {
                strokeCol = ScaleAlpha(strokeCol, 0.24f);
            }
            drawList->AddBezierCubic(geom.P1, geom.P2, geom.P3, geom.P4, strokeCol, curThickness);

            if (wire.Directed) {
                const float arrowLen = std::clamp(10.0f * m_View.Zoom, 6.0f, 16.0f);
                const float arrowHalfW = arrowLen * 0.55f;
                const ImVec2 fwd = geom.MidTangent;
                const ImVec2 right{ -fwd.y, fwd.x };
                const ImVec2 tip = AddVec2(geom.Midpoint, MulVec2(fwd, arrowLen * 0.55f));
                const ImVec2 baseCenter = SubVec2(geom.Midpoint, MulVec2(fwd, arrowLen * 0.45f));
                const ImVec2 b0 = AddVec2(baseCenter, MulVec2(right, arrowHalfW));
                const ImVec2 b1 = SubVec2(baseCenter, MulVec2(right, arrowHalfW));
                drawList->AddTriangleFilled(tip, b0, b1, strokeCol);
            }

            if (isFading) {
                const float tFade = std::clamp(wire.FadeHighlight, 0.0f, 1.0f);
                const ImVec2 fadePt = EvalCubicBezier(geom.P1, geom.P2, geom.P3, geom.P4, tFade);
                drawList->AddCircleFilled(fadePt, std::clamp(5.0f * m_View.Zoom, 3.5f, 8.0f), IM_COL32(255, 240, 130, 255));
            }

            const bool shouldShowLabel = !model.ShowWireLabelsOnlyWhenFocused ||
                                         isProminent ||
                                         (!hasFocusContext && model.Wires.size() <= 6);
            if (shouldShowLabel && !wire.Label.empty() && m_View.Zoom >= 0.45f) {
                bool hasReverse = false;
                if (wire.FromNodeID != wire.ToNodeID) {
                    for (const auto& other : model.Wires) {
                        if (other.FromNodeID == wire.ToNodeID && other.ToNodeID == wire.FromNodeID) {
                            hasReverse = true;
                            break;
                        }
                    }
                }
                const float tLabel = model.StateMachineEdgeRouting
                    ? (hasReverse ? 0.42f : 0.50f)
                    : (hasReverse ? 0.34f : 0.50f);
                const ImVec2 anchor = EvalCubicBezier(geom.P1, geom.P2, geom.P3, geom.P4, tLabel);
                const ImVec2 txtSize = font->CalcTextSizeA(labelFontSize, FLT_MAX, 0.0f, wire.Label.c_str());
                const float lateralOffset = model.StateMachineEdgeRouting
                    ? ((hasReverse ? 11.0f : 12.0f) * m_View.Zoom)
                    : ((hasReverse ? 10.0f : 12.0f) * m_View.Zoom);
                const ImVec2 baseCenter = AddVec2(anchor, MulVec2(geom.Perp, lateralOffset));
                const float halfW = txtSize.x * 0.5f + 5.0f;
                const float halfH = txtSize.y * 0.5f + 2.0f;
                const float rectH = halfH * 2.0f;

                ImVec2 lblCenter = baseCenter;
                auto overlapsAny = [&](const ImVec2& c) {
                    const float minX = c.x - halfW - 2.0f;
                    const float minY = c.y - halfH - 2.0f;
                    const float maxX = c.x + halfW + 2.0f;
                    const float maxY = c.y + halfH + 2.0f;
                    for (const auto& r : placedLabelRects) {
                        if (maxX > r.x && minX < r.z && maxY > r.y && minY < r.w) {
                            return true;
                        }
                    }
                    return false;
                };
                if (overlapsAny(lblCenter)) {
                    for (int iter = 1; iter <= 6; ++iter) {
                        const int step = (iter + 1) / 2;
                        const float sign = (iter & 1) ? 1.0f : -1.0f;
                        const ImVec2 candidate{ baseCenter.x, baseCenter.y + sign * static_cast<float>(step) * (rectH + 4.0f) };
                        if (!overlapsAny(candidate)) {
                            lblCenter = candidate;
                            break;
                        }
                    }
                }

                const ImVec2 bgMin{ lblCenter.x - halfW, lblCenter.y - halfH };
                const ImVec2 bgMax{ lblCenter.x + halfW, lblCenter.y + halfH };
                placedLabelRects.push_back(ImVec4{ bgMin.x, bgMin.y, bgMax.x, bgMax.y });

                const ImU32 borderCol = isSelected
                    ? IM_COL32(235, 170, 56, 235)
                    : (isHovered ? IM_COL32(140, 152, 170, 210) : IM_COL32(58, 64, 74, 200));
                drawList->AddRectFilled(bgMin, bgMax, IM_COL32(18, 20, 24, 225), 3.0f);
                drawList->AddRect(bgMin, bgMax, borderCol, 3.0f, 0, 1.0f);
                drawList->AddText(font, labelFontSize, { bgMin.x + 5.0f, bgMin.y + 2.0f }, IM_COL32(226, 232, 240, 240), wire.Label.c_str());
            }
        };

        // Pass 1: dimmed / background wires. Pass 2: prominent / focused wires on top.
        for (size_t wi = 0; wi < model.Wires.size(); ++wi) {
            drawSingleWire(wi, false);
        }
        for (size_t wi = 0; wi < model.Wires.size(); ++wi) {
            drawSingleWire(wi, true);
        }
    }

    void NodeCanvasWidget::DrawNodes(ImDrawList* drawList,
                                     const NodeCanvasModel& model,
                                     const NodeCanvasCallbacks& callbacks) const {
        const float z = m_View.Zoom;
        const float rounding = std::max(3.0f, 6.0f * z);
        const float fontSize = std::clamp(ImGui::GetFontSize() * z, 7.0f, 28.0f);
        const float smallFontSize = std::max(6.5f, fontSize * 0.85f);
        ImFont* font = ImGui::GetFont();

        for (size_t i = 0; i < model.Nodes.size() && i < m_Layouts.size(); ++i) {
            const auto& node = model.Nodes[i];
            const auto& layout = m_Layouts[i];

            if (!RectsOverlap(layout.ScreenMin, layout.ScreenMax, m_CanvasMin, m_CanvasMax)) {
                continue;
            }

            const float headerBottomY = layout.ScreenMin.y + kHeaderHeightGraph * z;
            const bool hovered = m_HoveredNodeID && *m_HoveredNodeID == node.ID;

            drawList->AddRectFilled(AddVec2(layout.ScreenMin, {3.0f * z, 4.0f * z}),
                                    AddVec2(layout.ScreenMax, {3.0f * z, 4.0f * z}),
                                    IM_COL32(0, 0, 0, 95), rounding);

            drawList->AddRectFilled(layout.ScreenMin, layout.ScreenMax, IM_COL32(34, 37, 44, 244), rounding);
            drawList->AddRectFilled(layout.ScreenMin, {layout.ScreenMax.x, headerBottomY},
                                    node.HeaderColor, rounding, ImDrawFlags_RoundCornersTop);
            drawList->AddLine({layout.ScreenMin.x, headerBottomY}, {layout.ScreenMax.x, headerBottomY},
                              IM_COL32(18, 20, 24, 220), 1.0f);

            ImU32 borderCol = IM_COL32(72, 78, 90, 255);
            float borderThick = std::max(1.0f, 1.2f * z);
            if (node.HasError) {
                borderCol = IM_COL32(236, 84, 84, 255);
                borderThick = std::max(1.8f, 2.2f * z);
            } else if (layout.Selected) {
                borderCol = IM_COL32(246, 178, 68, 255);
                borderThick = std::max(2.0f, 2.4f * z);
            } else if (node.IsActive) {
                borderCol = IM_COL32(72, 230, 145, 255);
                borderThick = std::max(2.0f, 2.4f * z);
            } else if (hovered) {
                borderCol = IM_COL32(138, 152, 178, 255);
                borderThick = std::max(1.4f, 1.6f * z);
            }
            drawList->AddRect(layout.ScreenMin, layout.ScreenMax, borderCol, rounding, 0, borderThick);

            if (node.IsActive && node.NormalizedPhase >= 0.0f) {
                const float phase = std::clamp(node.NormalizedPhase, 0.0f, 1.0f);
                const float barH = std::max(2.5f, 3.5f * z);
                const float span = std::max(1.0f, layout.ScreenMax.x - layout.ScreenMin.x);
                drawList->AddRectFilled(
                    { layout.ScreenMin.x, headerBottomY - barH },
                    { layout.ScreenMin.x + span * phase, headerBottomY },
                    IM_COL32(72, 232, 145, 235));
            }

            drawList->PushClipRect(layout.ScreenMin, layout.ScreenMax, true);

            const ImVec2 titlePos{layout.ScreenMin.x + 10.0f * z,
                                  layout.ScreenMin.y + std::max(2.0f, (kHeaderHeightGraph * z - fontSize) * 0.5f)};
            drawList->AddText(font, fontSize, titlePos, IM_COL32(242, 245, 250, 255), node.Title.c_str());

            if (!node.Subtitle.empty()) {
                const float subTopY = headerBottomY;
                const float subBottomY = headerBottomY + kSubtitleHeightGraph * z;
                const float subFontSize = smallFontSize * 0.90f;
                drawList->AddRectFilled({layout.ScreenMin.x, subTopY}, {layout.ScreenMax.x, subBottomY},
                                        IM_COL32(25, 28, 34, 235));
                drawList->AddLine({layout.ScreenMin.x, subBottomY}, {layout.ScreenMax.x, subBottomY},
                                  IM_COL32(46, 50, 60, 180), 1.0f);
                const ImVec2 subPos{layout.ScreenMin.x + 10.0f * z,
                                    subTopY + std::max(0.0f, (kSubtitleHeightGraph * z - subFontSize) * 0.5f)};
                drawList->AddText(font, subFontSize, subPos, IM_COL32(168, 178, 196, 240), node.Subtitle.c_str());
            }

            if (!model.StateMachineEdgeRouting) {
                for (const auto& pin : layout.Inputs) {
                    const float labelX = pin.ScreenCenter.x + pin.Radius + 6.0f * z;
                    const float labelY = pin.ScreenCenter.y - smallFontSize * 0.5f;
                    drawList->AddText(font, smallFontSize, {labelX, labelY}, IM_COL32(215, 220, 228, 255), pin.Name.c_str());
                    if (!pin.Connected && !pin.HasInlineRect && !pin.InlineSummary.empty()) {
                        const ImVec2 nameSize = font->CalcTextSizeA(smallFontSize, FLT_MAX, 0.0f, pin.Name.c_str());
                        drawList->AddText(font, smallFontSize * 0.92f,
                                          {labelX + nameSize.x + 6.0f * z, labelY},
                                          IM_COL32(142, 154, 172, 230), pin.InlineSummary.c_str());
                    }
                }

                for (const auto& pin : layout.Outputs) {
                    const ImVec2 nameSize = font->CalcTextSizeA(smallFontSize, FLT_MAX, 0.0f, pin.Name.c_str());
                    const float labelX = pin.ScreenCenter.x - pin.Radius - 6.0f * z - nameSize.x;
                    const float labelY = pin.ScreenCenter.y - smallFontSize * 0.5f;
                    drawList->AddText(font, smallFontSize, {labelX, labelY}, IM_COL32(215, 220, 228, 255), pin.Name.c_str());
                }
            }

            if (node.HasError && !node.DiagnosticText.empty()) {
                const float stripY = layout.ScreenMax.y - kDiagnosticStripGraph * z;
                drawList->AddRectFilled({layout.ScreenMin.x, stripY}, layout.ScreenMax,
                                        IM_COL32(115, 32, 36, 220), rounding, ImDrawFlags_RoundCornersBottom);
                drawList->AddText(font, smallFontSize * 0.92f,
                                  {layout.ScreenMin.x + 8.0f * z, stripY + 2.0f * z},
                                  IM_COL32(255, 220, 220, 255), node.DiagnosticText.c_str());
            }

            drawList->PopClipRect();

            if (model.StateMachineEdgeRouting) {
                if (!layout.Outputs.empty()) {
                    const auto& outPin = layout.Outputs.front();
                    const bool hoveredThisPin = m_HoveredPin && m_HoveredPin->NodeID == outPin.NodeID &&
                                                m_HoveredPin->IsOutput == outPin.IsOutput && m_HoveredPin->Name == outPin.Name;
                    const bool showHandle = hovered || layout.Selected || hoveredThisPin ||
                                            (m_DraggingWire && m_DraggingWire->SourceNodeID == node.ID);
                    if (showHandle) {
                        const float hR = std::max(6.0f, 7.0f * z);
                        const float plusHalf = hR * 0.48f;
                        const bool activeHandle = hoveredThisPin || (m_DraggingWire && m_DraggingWire->SourceNodeID == node.ID);
                        const ImU32 ringCol = activeHandle
                            ? IM_COL32(236, 176, 68, 240)
                            : IM_COL32(168, 182, 204, 220);
                        drawList->AddCircleFilled(outPin.ScreenCenter, hR, IM_COL32(24, 27, 34, 245));
                        drawList->AddCircle(outPin.ScreenCenter, hR, ringCol, 0, std::max(1.4f, 1.6f * z));
                        drawList->AddLine({outPin.ScreenCenter.x - plusHalf, outPin.ScreenCenter.y},
                                          {outPin.ScreenCenter.x + plusHalf, outPin.ScreenCenter.y},
                                          ringCol, std::max(1.3f, 1.5f * z));
                        drawList->AddLine({outPin.ScreenCenter.x, outPin.ScreenCenter.y - plusHalf},
                                          {outPin.ScreenCenter.x, outPin.ScreenCenter.y + plusHalf},
                                          ringCol, std::max(1.3f, 1.5f * z));
                    }
                }
                if (m_DraggingWire && node.ID != m_DraggingWire->SourceNodeID && !layout.Inputs.empty()) {
                    if (EvaluateWireCompatibility(*m_DraggingWire, layout.Inputs.front(), callbacks)) {
                        drawList->AddRect(SubVec2(layout.ScreenMin, {2.0f, 2.0f}),
                                          AddVec2(layout.ScreenMax, {2.0f, 2.0f}),
                                          IM_COL32(246, 196, 88, hovered ? 230 : 110),
                                          rounding + 2.0f, 0, hovered ? 2.4f : 1.5f);
                    }
                }
                continue;
            }

            auto drawPinSocket = [&](const PinLayout& pin) {
                const bool hoveredThisPin = m_HoveredPin && m_HoveredPin->NodeID == pin.NodeID &&
                                            m_HoveredPin->IsOutput == pin.IsOutput && m_HoveredPin->Name == pin.Name;
                ImU32 pinCol = pin.Color;
                float drawRadius = pin.Radius;

                if (m_DraggingWire) {
                    if (pin.NodeID == m_DraggingWire->SourceNodeID &&
                        pin.IsOutput == m_DraggingWire->SourceIsOutput &&
                        pin.Name == m_DraggingWire->SourcePin) {
                        drawRadius *= 1.25f;
                    } else if (pin.IsOutput != m_DraggingWire->SourceIsOutput && pin.NodeID != m_DraggingWire->SourceNodeID) {
                        if (EvaluateWireCompatibility(*m_DraggingWire, pin, callbacks)) {
                            drawList->AddCircle(pin.ScreenCenter, pin.Radius * 1.75f,
                                                ScaleAlpha(pin.Color, hoveredThisPin ? 0.95f : 0.60f), 0, 1.8f);
                            if (hoveredThisPin) drawRadius *= 1.3f;
                        } else {
                            pinCol = ScaleAlpha(pinCol, 0.28f);
                            if (hoveredThisPin) {
                                drawList->AddCircle(pin.ScreenCenter, pin.Radius * 1.6f, IM_COL32(236, 84, 84, 240), 0, 2.0f);
                            }
                        }
                    } else {
                        pinCol = ScaleAlpha(pinCol, 0.28f);
                    }
                } else if (hoveredThisPin) {
                    drawRadius *= 1.25f;
                }

                drawList->AddCircleFilled(pin.ScreenCenter, drawRadius + 1.2f, IM_COL32(20, 22, 26, 255));
                if (pin.Connected) {
                    drawList->AddCircleFilled(pin.ScreenCenter, drawRadius, pinCol);
                } else {
                    drawList->AddCircle(pin.ScreenCenter, std::max(1.5f, drawRadius - 0.5f), pinCol, 0, std::max(1.4f, 1.8f * z));
                }
            };

            for (const auto& pin : layout.Inputs) drawPinSocket(pin);
            for (const auto& pin : layout.Outputs) drawPinSocket(pin);
        }
    }

    void NodeCanvasWidget::DrawInlinePinWidgets(const NodeCanvasCallbacks& callbacks) {
        if (!callbacks.OnEditPinDefault) return;

        const ImVec2 savedCursor = ImGui::GetCursorScreenPos();
        bool anyInlineActiveNow = false;

        for (const auto& layout : m_Layouts) {
            if (!RectsOverlap(layout.ScreenMin, layout.ScreenMax, m_CanvasMin, m_CanvasMax)) {
                continue;
            }
            for (const auto& pin : layout.Inputs) {
                if (!pin.HasInlineRect || pin.ComponentCount <= 0) continue;

                const ImVec2 pos{pin.InlineScreenRect.x, pin.InlineScreenRect.y};
                const float width = pin.InlineScreenRect.z - pin.InlineScreenRect.x;
                ImGui::SetCursorScreenPos(pos);
                ImGui::PushID(static_cast<int>(layout.ID));
                ImGui::PushID(pin.Name.c_str());
                ImGui::SetNextItemWidth(width);

                std::array<float, 4> vals = pin.DefaultValues;
                bool changed = false;
                if (pin.ComponentCount == 1) {
                    changed = ImGui::DragFloat("##val", &vals[0], 0.01f, -1e6f, 1e6f, "%.2f");
                } else if (pin.ComponentCount == 2) {
                    changed = ImGui::DragFloat2("##val", vals.data(), 0.01f, -1e6f, 1e6f, "%.2f");
                } else if (pin.ComponentCount == 3) {
                    changed = ImGui::DragFloat3("##val", vals.data(), 0.01f, -1e6f, 1e6f, "%.2f");
                } else {
                    changed = ImGui::DragFloat4("##val", vals.data(), 0.01f, -1e6f, 1e6f, "%.2f");
                }

                if (ImGui::IsItemActivated()) {
                    if (m_InlineEditActive && callbacks.OnEndPinEdit) {
                        callbacks.OnEndPinEdit(false);
                    }
                    m_InlineEditActive = true;
                    m_InlineEditNodeID = layout.ID;
                    m_InlineEditPin = pin.Name;
                    if (callbacks.OnBeginPinEdit) callbacks.OnBeginPinEdit();
                }

                if (changed) {
                    callbacks.OnEditPinDefault(layout.ID, pin.Name, vals, pin.ComponentCount);
                }

                if (m_InlineEditActive && m_InlineEditNodeID == layout.ID && m_InlineEditPin == pin.Name) {
                    if (ImGui::IsItemDeactivatedAfterEdit()) {
                        if (callbacks.OnEndPinEdit) callbacks.OnEndPinEdit(false);
                        m_InlineEditActive = false;
                        m_InlineEditPin.clear();
                    } else if (ImGui::IsItemDeactivated()) {
                        if (callbacks.OnEndPinEdit) callbacks.OnEndPinEdit(false);
                        m_InlineEditActive = false;
                        m_InlineEditPin.clear();
                    } else if (ImGui::IsItemActive()) {
                        anyInlineActiveNow = true;
                    }
                }

                ImGui::PopID();
                ImGui::PopID();
            }
        }

        if (m_InlineEditActive && !anyInlineActiveNow) {
            if (callbacks.OnEndPinEdit) callbacks.OnEndPinEdit(false);
            m_InlineEditActive = false;
            m_InlineEditPin.clear();
        }

        // Return cursor strictly inside already-established canvas bounds with a zero-size Dummy so
        // Dear ImGui clears IsSetPos cleanly without extending window/child scroll boundaries.
        ImGui::SetCursorScreenPos(m_CanvasMin);
        ImGui::Dummy({0.0f, 0.0f});
        (void)savedCursor;
    }

    void NodeCanvasWidget::DrawCreatePopup(const NodeCanvasModel& model, const NodeCanvasCallbacks& callbacks) {
        if (m_CreatePopupPending) {
            ImGui::OpenPopup("##NodeCanvasCreatePopup");
            m_CreatePopupPending = false;
            m_FocusCreateSearch = true;
            m_CreateSearchBuf[0] = '\0';
        }

        m_CreatePopupOpen = false;
        if (!ImGui::BeginPopup("##NodeCanvasCreatePopup")) {
            m_CreatePendingLink.reset();
            return;
        }
        m_CreatePopupOpen = true;

        ImGui::TextDisabled("Create Node");
        if (m_FocusCreateSearch) {
            ImGui::SetKeyboardFocusHere();
            m_FocusCreateSearch = false;
        }
        ImGui::SetNextItemWidth(240.0f);
        const bool enterPressed = ImGui::InputTextWithHint(
            "##SearchNodes", "Search nodes...", m_CreateSearchBuf, sizeof(m_CreateSearchBuf),
            ImGuiInputTextFlags_EnterReturnsTrue);

        ImGui::Separator();
        const std::string_view query{m_CreateSearchBuf};
        std::vector<const NodeCanvasCreateEntry*> matches;
        matches.reserve(model.Catalog.size());
        for (const auto& entry : model.Catalog) {
            if (ContainsCaseInsensitive(entry.DisplayName, query) ||
                ContainsCaseInsensitive(entry.TypeID, query) ||
                ContainsCaseInsensitive(entry.Category, query) ||
                ContainsCaseInsensitive(entry.Keywords, query)) {
                matches.push_back(&entry);
            }
        }

        if (ImGui::BeginChild("##CreateList", ImVec2(240.0f, 220.0f), ImGuiChildFlags_None)) {
            if (matches.empty()) {
                ImGui::TextDisabled("No matching nodes");
            } else {
                const NodeCanvasCreateEntry* chosen = nullptr;
                for (size_t i = 0; i < matches.size(); ++i) {
                    const auto* entry = matches[i];
                    ImGui::PushID(static_cast<int>(i));
                    const std::string label = entry->Category.empty()
                        ? entry->DisplayName
                        : (entry->DisplayName + " [" + entry->Category + "]");
                    if (ImGui::Selectable(label.c_str(), i == 0 && enterPressed)) {
                        chosen = entry;
                    }
                    ImGui::PopID();
                }
                if (enterPressed && !chosen && !matches.empty()) {
                    chosen = matches.front();
                }
                if (chosen && callbacks.OnCreateNode) {
                    callbacks.OnCreateNode(*chosen, {m_CreateGraphPos.x, m_CreateGraphPos.y}, m_CreatePendingLink);
                    m_CreatePendingLink.reset();
                    ImGui::CloseCurrentPopup();
                }
            }
        }
        ImGui::EndChild();
        ImGui::EndPopup();
    }

    void NodeCanvasWidget::Draw(const char* id, const NodeCanvasModel& model, const NodeCanvasCallbacks& callbacks) {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const ImVec2 childSize{std::max(1.0f, avail.x), std::max(1.0f, avail.y)};

        const bool visible = ImGui::BeginChild(id, childSize, ImGuiChildFlags_None,
                                               ImGuiWindowFlags_NoScrollbar |
                                               ImGuiWindowFlags_NoScrollWithMouse |
                                               ImGuiWindowFlags_NoMove);
        if (!visible) {
            ImGui::EndChild();
            return;
        }

        m_CanvasMin = ImGui::GetCursorScreenPos();
        const ImVec2 innerAvail = ImGui::GetContentRegionAvail();
        const ImVec2 canvasSize{std::max(1.0f, innerAvail.x), std::max(1.0f, innerAvail.y)};
        m_CanvasMax = AddVec2(m_CanvasMin, canvasSize);
        m_HasValidCanvasRect = true;

        m_SelectedNodeIDs.erase(
            std::remove_if(m_SelectedNodeIDs.begin(), m_SelectedNodeIDs.end(),
                           [&](uint64_t sid) {
                               return std::none_of(model.Nodes.begin(), model.Nodes.end(),
                                                   [&](const auto& n) { return n.ID == sid; });
                           }),
            m_SelectedNodeIDs.end());
        if (m_SelectedWireIndex && *m_SelectedWireIndex >= model.Wires.size()) {
            m_SelectedWireIndex.reset();
        }

        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton("##NodeCanvasSurface", canvasSize,
                               ImGuiButtonFlags_MouseButtonLeft |
                               ImGuiButtonFlags_MouseButtonMiddle |
                               ImGuiButtonFlags_MouseButtonRight |
                               ImGuiButtonFlags_AllowOverlap);
        const bool canvasHovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem);
        const bool canvasActive = ImGui::IsItemActive();

        // Accept Drag-and-Drop payloads from Palette / Blackboard directly at cursor graph coordinate
        if (ImGui::BeginDragDropTarget()) {
            const ImVec2 graphPos = ScreenToGraph(ImGui::GetIO().MousePos);
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("KITE_NODE_TYPE")) {
                if (callbacks.OnDropPayload && payload->Data && payload->DataSize > 0) {
                    const std::string_view typeStr(static_cast<const char*>(payload->Data),
                                                   strnlen(static_cast<const char*>(payload->Data), payload->DataSize));
                    callbacks.OnDropPayload("KITE_NODE_TYPE", typeStr, {graphPos.x, graphPos.y});
                }
            }
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("KITE_MAT_PARAM")) {
                if (callbacks.OnDropPayload && payload->Data && payload->DataSize > 0) {
                    const std::string_view paramStr(static_cast<const char*>(payload->Data),
                                                    strnlen(static_cast<const char*>(payload->Data), payload->DataSize));
                    callbacks.OnDropPayload("KITE_MAT_PARAM", paramStr, {graphPos.x, graphPos.y});
                }
            }
            ImGui::EndDragDropTarget();
        }

        BuildLayouts(model);
        if (m_PendingFrameAll) {
            FrameAll(model, m_PendingFramePadding);
        } else if (m_PendingFocusNodeID) {
            ApplyPendingFocus();
            BuildLayouts(model);
        }

        const ImGuiIO& io = ImGui::GetIO();
        const ImVec2 mousePos = io.MousePos;

        // Hit-test pins, nodes, and transition wires (topmost visual order)
        m_HoveredPin.reset();
        m_HoveredNodeID.reset();
        m_HoveredWireIndex.reset();
        if ((canvasHovered || m_DraggingWire.has_value()) && RectContains(m_CanvasMin, m_CanvasMax, mousePos)) {
            float bestPinDistSq = 1e9f;
            for (auto it = m_Layouts.rbegin(); it != m_Layouts.rend(); ++it) {
                auto checkPinList = [&](const std::vector<PinLayout>& pins, float hitScale) {
                    for (const auto& pin : pins) {
                        const float hitR = std::max(model.StateMachineEdgeRouting ? 12.0f : 10.0f, pin.Radius * hitScale);
                        const float dx = mousePos.x - pin.ScreenCenter.x;
                        const float dy = mousePos.y - pin.ScreenCenter.y;
                        const float dSq = dx * dx + dy * dy;
                        if (dSq <= hitR * hitR && dSq < bestPinDistSq) {
                            bestPinDistSq = dSq;
                            m_HoveredPin = HoveredPinRef{pin.NodeID, pin.Name, pin.IsOutput, pin.Connected, pin.ScreenCenter, pin.Color};
                        }
                    }
                };
                if (model.StateMachineEdgeRouting) {
                    checkPinList(it->Outputs, 2.4f);
                } else {
                    checkPinList(it->Inputs, 2.2f);
                    checkPinList(it->Outputs, 2.2f);
                }
                if (!m_HoveredNodeID && RectContains(it->ScreenMin, it->ScreenMax, mousePos)) {
                    m_HoveredNodeID = it->ID;
                }
            }
            if (!m_HoveredPin && !m_HoveredNodeID) {
                m_HoveredWireIndex = HitTestWire(mousePos, model, 10.0f);
            }
        }

        // Cursor-centered wheel zoom
        if (canvasHovered && !m_CreatePopupOpen && std::abs(io.MouseWheel) > 0.0f) {
            const float oldZoom = m_View.Zoom;
            const float newZoom = std::clamp(oldZoom * std::pow(1.12f, io.MouseWheel),
                                             m_View.MinZoom, m_View.MaxZoom);
            if (std::abs(newZoom - oldZoom) > 1e-6f) {
                const ImVec2 mouseLocal = SubVec2(mousePos, m_CanvasMin);
                const ImVec2 graphUnderCursor = MulVec2(SubVec2(mouseLocal, m_View.Pan), 1.0f / std::max(1e-4f, oldZoom));
                m_View.Zoom = newZoom;
                m_View.Pan = SubVec2(mouseLocal, MulVec2(graphUnderCursor, newZoom));
                BuildLayouts(model);
            }
        }

        // Pan: Middle Mouse, Alt+Left, or Right Mouse once dragged beyond threshold
        if (canvasActive && (ImGui::IsMouseClicked(ImGuiMouseButton_Middle) ||
                             (io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !m_HoveredPin))) {
            m_IsPanning = true;
            m_PanFromRightMouse = false;
            m_PanPressScreen = mousePos;
        } else if (canvasActive && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            m_PanFromRightMouse = true;
            m_IsPanning = false;
            m_PanPressScreen = mousePos;
        }

        if (m_PanFromRightMouse) {
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
                const bool wasClickWithoutDrag = !m_IsPanning;
                m_PanFromRightMouse = false;
                m_IsPanning = false;
                if (wasClickWithoutDrag && !m_DraggingWire) {
                    if (m_HoveredNodeID && callbacks.OnNodeContextMenu) {
                        callbacks.OnNodeContextMenu(*m_HoveredNodeID, mousePos);
                    } else if (m_HoveredPin && m_HoveredPin->Connected && callbacks.OnDisconnectPin) {
                        callbacks.OnDisconnectPin(m_HoveredPin->NodeID, m_HoveredPin->IsOutput, m_HoveredPin->Name);
                    } else if (!m_HoveredPin && !m_HoveredNodeID && !model.Catalog.empty()) {
                        OpenCreatePopupAtGraphPos(ScreenToGraph(mousePos), std::nullopt);
                    }
                }
            } else if (!m_IsPanning) {
                const ImVec2 d = SubVec2(mousePos, m_PanPressScreen);
                if (d.x * d.x + d.y * d.y >= kRightPanDragThresholdPx * kRightPanDragThresholdPx) {
                    m_IsPanning = true;
                }
            }
        }

        if (m_IsPanning) {
            if (!m_PanFromRightMouse &&
                !ImGui::IsMouseDown(ImGuiMouseButton_Middle) &&
                !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                m_IsPanning = false;
            } else {
                m_View.Pan = AddVec2(m_View.Pan, io.MouseDelta);
                BuildLayouts(model);
            }
        }

        // Spacebar shortcut opens Create Node popup at cursor (or canvas center if outside)
        if (!io.WantTextInput && !m_CreatePopupOpen && !m_DraggingWire && !model.Catalog.empty() &&
            (canvasHovered || ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows)) &&
            ImGui::IsKeyPressed(ImGuiKey_Space)) {
            const ImVec2 spawnScreen = RectContains(m_CanvasMin, m_CanvasMax, mousePos)
                ? mousePos
                : AddVec2(m_CanvasMin, MulVec2(canvasSize, 0.5f));
            OpenCreatePopupAtGraphPos(ScreenToGraph(spawnScreen), std::nullopt);
        }

        // Double-click node triggers node action (e.g. FSM State -> Clip Mode jump)
        if (canvasHovered && !m_HoveredPin && m_HoveredNodeID && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            if (callbacks.OnNodeDoubleClicked) {
                callbacks.OnNodeDoubleClicked(*m_HoveredNodeID);
            }
        }

        // Left press on pin (wire drag or Alt+Click disconnect) vs node vs wire vs background marquee
        if (canvasActive && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (m_HoveredPin) {
                if (io.KeyAlt) {
                    if (m_HoveredPin->Connected && callbacks.OnDisconnectPin) {
                        callbacks.OnDisconnectPin(m_HoveredPin->NodeID, m_HoveredPin->IsOutput, m_HoveredPin->Name);
                    }
                } else {
                    m_DraggingWire = WireDragState{
                        m_HoveredPin->NodeID, m_HoveredPin->Name, m_HoveredPin->IsOutput,
                        m_HoveredPin->ScreenCenter, m_HoveredPin->Color
                    };
                    m_LastRejectReason.clear();
                }
            } else if (!io.KeyAlt && m_HoveredNodeID) {
                m_SelectedWireIndex.reset();
                const uint64_t clickedID = *m_HoveredNodeID;
                std::vector<uint64_t> nextSel = m_SelectedNodeIDs;
                const auto existingIt = std::find(nextSel.begin(), nextSel.end(), clickedID);
                if (io.KeyCtrl) {
                    if (existingIt != nextSel.end()) {
                        nextSel.erase(existingIt);
                    } else {
                        nextSel.push_back(clickedID);
                    }
                    CommitSelection(std::move(nextSel), callbacks);
                } else if (existingIt == nextSel.end()) {
                    nextSel = {clickedID};
                    CommitSelection(std::move(nextSel), callbacks);
                }

                m_PressedOnNode = true;
                m_DragMoveStarted = false;
                m_DragStartMouseScreen = mousePos;
                m_DragInitialPositions.clear();
                for (const auto& node : model.Nodes) {
                    if (std::find(m_SelectedNodeIDs.begin(), m_SelectedNodeIDs.end(), node.ID) != m_SelectedNodeIDs.end()) {
                        m_DragInitialPositions.emplace_back(node.ID, node.Position);
                    }
                }
                if (m_DragInitialPositions.empty()) {
                    for (const auto& node : model.Nodes) {
                        if (node.ID == clickedID) {
                            m_DragInitialPositions.emplace_back(node.ID, node.Position);
                            break;
                        }
                    }
                }
            } else if (!io.KeyAlt && m_HoveredWireIndex && *m_HoveredWireIndex < model.Wires.size()) {
                m_SelectedWireIndex = m_HoveredWireIndex;
                if (!m_SelectedNodeIDs.empty()) {
                    CommitSelection({}, callbacks);
                }
                if (callbacks.OnWireSelected) {
                    callbacks.OnWireSelected(*m_HoveredWireIndex, model.Wires[*m_HoveredWireIndex]);
                }
            } else if (!io.KeyAlt) {
                m_SelectedWireIndex.reset();
                m_IsBoxSelecting = true;
                m_BoxAdditive = io.KeyCtrl;
                m_BoxStartScreen = mousePos;
                m_BoxEndScreen = mousePos;
                m_BoxBaseSelection = m_SelectedNodeIDs;
                if (!m_BoxAdditive && !m_SelectedNodeIDs.empty()) {
                    CommitSelection({}, callbacks);
                }
            }
        }

        // Active wire drag handling
        if (m_DraggingWire) {
            if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                m_DraggingWire.reset();
            } else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                if (m_HoveredPin) {
                    const bool sameExactPin = (m_HoveredPin->NodeID == m_DraggingWire->SourceNodeID &&
                                               m_HoveredPin->IsOutput == m_DraggingWire->SourceIsOutput &&
                                               m_HoveredPin->Name == m_DraggingWire->SourcePin);
                    if (!sameExactPin) {
                        if (m_HoveredPin->NodeID == m_DraggingWire->SourceNodeID) {
                            m_LastRejectReason = "Cannot connect a node to itself";
                        } else if (m_HoveredPin->IsOutput == m_DraggingWire->SourceIsOutput) {
                            m_LastRejectReason = "Cannot connect pins of matching direction";
                        } else {
                            const uint64_t fromNode = m_DraggingWire->SourceIsOutput ? m_DraggingWire->SourceNodeID : m_HoveredPin->NodeID;
                            const std::string fromPin = m_DraggingWire->SourceIsOutput ? m_DraggingWire->SourcePin : m_HoveredPin->Name;
                            const uint64_t toNode = m_DraggingWire->SourceIsOutput ? m_HoveredPin->NodeID : m_DraggingWire->SourceNodeID;
                            const std::string toPin = m_DraggingWire->SourceIsOutput ? m_HoveredPin->Name : m_DraggingWire->SourcePin;

                            if (callbacks.OnConnect) {
                                std::string reason;
                                if (!callbacks.OnConnect(fromNode, fromPin, toNode, toPin, &reason)) {
                                    m_LastRejectReason = !reason.empty() ? std::move(reason) : "Connection rejected";
                                } else {
                                    m_LastRejectReason.clear();
                                }
                            }
                        }
                    }
                } else if (model.StateMachineEdgeRouting && m_HoveredNodeID) {
                    if (*m_HoveredNodeID == m_DraggingWire->SourceNodeID) {
                        m_LastRejectReason = "Cannot connect a node to itself";
                    } else if (m_DraggingWire->SourceIsOutput) {
                        std::string reason;
                        bool allowed = true;
                        if (callbacks.CanConnect) {
                            allowed = callbacks.CanConnect(m_DraggingWire->SourceNodeID, m_DraggingWire->SourcePin,
                                                           *m_HoveredNodeID, "In", &reason);
                        }
                        if (!allowed) {
                            m_LastRejectReason = !reason.empty() ? std::move(reason) : "Connection rejected";
                        } else if (callbacks.OnConnect) {
                            if (!callbacks.OnConnect(m_DraggingWire->SourceNodeID, m_DraggingWire->SourcePin,
                                                     *m_HoveredNodeID, "In", &reason)) {
                                m_LastRejectReason = !reason.empty() ? std::move(reason) : "Connection rejected";
                            } else {
                                m_LastRejectReason.clear();
                            }
                        }
                    }
                } else if (!m_HoveredNodeID && model.OpenCreateMenuOnWireDrop && !model.Catalog.empty()) {
                    OpenCreatePopupAtGraphPos(
                        ScreenToGraph(mousePos),
                        NodeCanvasPendingLink{m_DraggingWire->SourceNodeID, m_DraggingWire->SourcePin, m_DraggingWire->SourceIsOutput});
                }
                m_DraggingWire.reset();
            }
        }

        // Active node drag
        if (m_PressedOnNode) {
            if (m_DragMoveStarted && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                if (callbacks.OnMoveNodes) callbacks.OnMoveNodes(m_DragInitialPositions);
                if (callbacks.OnEndMove) callbacks.OnEndMove(true);
                m_PressedOnNode = false;
                m_DragMoveStarted = false;
                m_DragInitialPositions.clear();
            } else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                if (m_DragMoveStarted && callbacks.OnEndMove) callbacks.OnEndMove(false);
                m_PressedOnNode = false;
                m_DragMoveStarted = false;
                m_DragInitialPositions.clear();
            } else if (!m_DragInitialPositions.empty()) {
                const ImVec2 deltaS = SubVec2(mousePos, m_DragStartMouseScreen);
                const float distSq = deltaS.x * deltaS.x + deltaS.y * deltaS.y;
                if (!m_DragMoveStarted && distSq > 1e-4f) {
                    m_DragMoveStarted = true;
                    if (callbacks.OnBeginMove) callbacks.OnBeginMove();
                }
                if (m_DragMoveStarted && callbacks.OnMoveNodes) {
                    const float invZ = 1.0f / std::max(1e-4f, m_View.Zoom);
                    const ImVec2 deltaG = MulVec2(deltaS, invZ);
                    std::vector<std::pair<uint64_t, std::array<float, 2>>> updates;
                    updates.reserve(m_DragInitialPositions.size());
                    for (const auto& [nid, initPos] : m_DragInitialPositions) {
                        updates.emplace_back(nid, std::array<float, 2>{initPos[0] + deltaG.x, initPos[1] + deltaG.y});
                    }
                    callbacks.OnMoveNodes(updates);
                    for (const auto& [nid, pos] : updates) {
                        for (auto& layout : m_Layouts) {
                            if (layout.ID == nid) {
                                layout.GraphPos = ImVec2{pos[0], pos[1]};
                                layout.ScreenMin = GraphToScreen(layout.GraphPos);
                                layout.ScreenMax = GraphToScreen(AddVec2(layout.GraphPos, layout.GraphSize));
                                break;
                            }
                        }
                    }
                }
            }
        }

        // Active marquee box selection
        if (m_IsBoxSelecting) {
            m_BoxEndScreen = mousePos;
            const ImVec2 boxMin{std::min(m_BoxStartScreen.x, m_BoxEndScreen.x), std::min(m_BoxStartScreen.y, m_BoxEndScreen.y)};
            const ImVec2 boxMax{std::max(m_BoxStartScreen.x, m_BoxEndScreen.x), std::max(m_BoxStartScreen.y, m_BoxEndScreen.y)};

            std::vector<uint64_t> boxHits;
            for (const auto& layout : m_Layouts) {
                if (RectsOverlap(boxMin, boxMax, layout.ScreenMin, layout.ScreenMax)) {
                    boxHits.push_back(layout.ID);
                }
            }

            std::vector<uint64_t> nextSel;
            if (m_BoxAdditive) {
                nextSel = m_BoxBaseSelection;
                for (uint64_t hit : boxHits) {
                    if (std::find(nextSel.begin(), nextSel.end(), hit) == nextSel.end()) nextSel.push_back(hit);
                }
            } else {
                nextSel = std::move(boxHits);
            }

            if (nextSel != m_SelectedNodeIDs) {
                CommitSelection(std::move(nextSel), callbacks);
            }

            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                m_IsBoxSelecting = false;
                m_BoxBaseSelection.clear();
            }
        }

        // Keyboard Delete for selected nodes or selected wire
        if (!io.WantTextInput && !m_CreatePopupOpen &&
            (canvasHovered || ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows)) &&
            ImGui::IsKeyPressed(ImGuiKey_Delete)) {
            if (!m_SelectedNodeIDs.empty() && callbacks.OnDeleteSelected) {
                callbacks.OnDeleteSelected(m_SelectedNodeIDs);
            } else if (m_SelectedWireIndex && *m_SelectedWireIndex < model.Wires.size() && callbacks.OnDeleteWire) {
                const size_t idx = *m_SelectedWireIndex;
                const NodeCanvasWire copy = model.Wires[idx];
                m_SelectedWireIndex.reset();
                callbacks.OnDeleteWire(idx, copy);
            }
        }

        // Render grid, wires, nodes, and interactive preview overlays
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(m_CanvasMin, m_CanvasMax, true);
        drawList->ChannelsSplit(3);

        drawList->ChannelsSetCurrent(0);
        DrawGrid(drawList);
        DrawWires(drawList, model);

        drawList->ChannelsSetCurrent(1);
        DrawNodes(drawList, model, callbacks);

        drawList->ChannelsSetCurrent(2);
        if (m_IsBoxSelecting) {
            const ImVec2 bMin{std::min(m_BoxStartScreen.x, m_BoxEndScreen.x), std::min(m_BoxStartScreen.y, m_BoxEndScreen.y)};
            const ImVec2 bMax{std::max(m_BoxStartScreen.x, m_BoxEndScreen.x), std::max(m_BoxStartScreen.y, m_BoxEndScreen.y)};
            drawList->AddRectFilled(bMin, bMax, IM_COL32(84, 152, 236, 48), 2.0f);
            drawList->AddRect(bMin, bMax, IM_COL32(118, 184, 255, 220), 2.0f, 0, 1.4f);
        }

        if (m_DraggingWire) {
            ImVec2 endPos = mousePos;
            ImU32 previewCol = m_DraggingWire->Color;
            std::string hoverReason;
            if (m_HoveredPin) {
                const auto* targetPin = FindPinLayout(m_HoveredPin->NodeID, m_HoveredPin->IsOutput, m_HoveredPin->Name);
                if (targetPin) {
                    if (EvaluateWireCompatibility(*m_DraggingWire, *targetPin, callbacks, &hoverReason)) {
                        endPos = targetPin->ScreenCenter;
                    } else if (m_HoveredPin->NodeID != m_DraggingWire->SourceNodeID ||
                               m_HoveredPin->IsOutput != m_DraggingWire->SourceIsOutput) {
                        previewCol = IM_COL32(236, 84, 84, 255);
                        endPos = targetPin->ScreenCenter;
                    }
                }
            } else if (model.StateMachineEdgeRouting && m_HoveredNodeID && *m_HoveredNodeID != m_DraggingWire->SourceNodeID) {
                const NodeLayout* targetLayout = FindLayout(*m_HoveredNodeID);
                if (targetLayout) {
                    endPos = { targetLayout->ScreenMin.x, (targetLayout->ScreenMin.y + targetLayout->ScreenMax.y) * 0.5f };
                    if (callbacks.CanConnect &&
                        !callbacks.CanConnect(m_DraggingWire->SourceNodeID, m_DraggingWire->SourcePin,
                                              *m_HoveredNodeID, "In", &hoverReason)) {
                        previewCol = IM_COL32(236, 84, 84, 255);
                    }
                }
            }
            const ImVec2 p1 = m_DraggingWire->SourceIsOutput ? m_DraggingWire->StartScreenPos : endPos;
            const ImVec2 p4 = m_DraggingWire->SourceIsOutput ? endPos : m_DraggingWire->StartScreenPos;
            const float dx = std::max(45.0f * m_View.Zoom, std::abs(p4.x - p1.x) * 0.5f);
            drawList->AddBezierCubic(p1, {p1.x + dx, p1.y}, {p4.x - dx, p4.y}, p4,
                                     previewCol, std::clamp(2.5f * m_View.Zoom, 1.8f, 4.8f));
            if (!hoverReason.empty()) {
                ImGui::BeginTooltip();
                ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "%s", hoverReason.c_str());
                ImGui::EndTooltip();
            }
        }

        drawList->ChannelsMerge();
        drawList->PopClipRect();

        if (m_HoveredWireIndex.has_value() &&
            *m_HoveredWireIndex < model.Wires.size() &&
            !m_DraggingWire && !m_DragMoveStarted && !m_CreatePopupOpen) {
            const std::string& tip = model.Wires[*m_HoveredWireIndex].Tooltip;
            if (!tip.empty()) {
                ImGui::BeginTooltip();
                ImGui::TextUnformatted(tip.c_str());
                ImGui::EndTooltip();
            }
        }

        // Render interactive inline pin widgets inside node cards cleanly on top
        DrawInlinePinWidgets(callbacks);
        DrawCreatePopup(model, callbacks);

        ImGui::EndChild();
    }

}
