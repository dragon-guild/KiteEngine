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

#include <queue>
#include <unordered_set>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    bool WouldPoseGraphLinkCreateCycle(const AnimatorControllerDefinition& def,
                                       const AnimationId& fromNodeId,
                                       const AnimationId& toNodeId) {
        if (fromNodeId == toNodeId) return true;
        // BFS from toNodeId following existing outgoing links; if we reach fromNodeId, adding from->to creates a cycle.
        std::unordered_map<AnimationId, std::vector<AnimationId>> adj;
        for (const auto& lk : def.PoseGraphLinks) {
            adj[lk.FromNodeId].push_back(lk.ToNodeId);
        }
        std::unordered_set<AnimationId> visited;
        std::queue<AnimationId> q;
        q.push(toNodeId);
        visited.insert(toNodeId);
        while (!q.empty()) {
            const AnimationId cur = q.front();
            q.pop();
            auto it = adj.find(cur);
            if (it == adj.end()) continue;
            for (const auto& nxt : it->second) {
                if (nxt == fromNodeId) return true;
                if (visited.insert(nxt).second) {
                    q.push(nxt);
                }
            }
        }
        return false;
    }

    bool IsRootStateMachineNodeType(std::string_view nt) noexcept {
        return nt == "StateMachine" || nt == "BasePose";
    }

    bool IsOutputPoseNodeType(std::string_view nt) noexcept {
        return nt == "OutputPose";
    }

    void PopulatePoseNodePins(const PoseGraphNodeDefinition& n, NodeCanvasNode& outNode) {
        const ImU32 posePinCol = NodeCanvasWidget::ColorForValueTypeTag("Pose");
        const std::string& nt = n.NodeType;
        if (IsRootStateMachineNodeType(nt)) {
            outNode.Outputs.push_back({ "Pose", "Pose", posePinCol, false, "Base" });
            return;
        }
        if (IsOutputPoseNodeType(nt)) {
            outNode.Inputs.push_back({ "Input", "Pose", posePinCol, false, "Final" });
            return;
        }
        if (nt == "SampleClip" || nt == "UseCachedPose") {
            outNode.Outputs.push_back({ "Pose", "Pose", posePinCol, false, n.TargetRef.empty() ? n.CacheName : PathToUtf8(PathFromUtf8(n.TargetRef).stem()) });
            return;
        }
        if (nt == "SaveCachedPose") {
            outNode.Inputs.push_back({ "Input", "Pose", posePinCol, false, "" });
            outNode.Outputs.push_back({ "Pose", "Pose", posePinCol, false, n.CacheName.empty() ? n.Name : n.CacheName });
            return;
        }
        if (nt == "BlendByBool") {
            outNode.Inputs.push_back({ "Case0", "Pose", posePinCol, false, "False" });
            outNode.Inputs.push_back({ "Case1", "Pose", posePinCol, false, "True" });
            outNode.Outputs.push_back({ "Pose", "Pose", posePinCol, false, n.ParameterName });
            return;
        }
        if (nt == "BlendByInt" || nt == "SelectPoseByEnum") {
            const size_t caseCount = std::max<size_t>(2, n.CaseRefs.size() > 0 ? n.CaseRefs.size() : 3);
            for (size_t ci = 0; ci < caseCount; ++ci) {
                outNode.Inputs.push_back({ "Case" + std::to_string(ci), "Pose", posePinCol, false, "" });
            }
            outNode.Outputs.push_back({ "Pose", "Pose", posePinCol, false, n.ParameterName });
            return;
        }
        if (nt == "BlendAdditive" || nt == "BlendOverride" ||
            nt == "BlendLayerAdditive" || nt == "BlendLayerOverride") {
            outNode.Inputs.push_back({ "Base", "Pose", posePinCol, false, "" });
            outNode.Inputs.push_back({ "Overlay", "Pose", posePinCol, false, "" });
            outNode.Outputs.push_back({ "Pose", "Pose", posePinCol, false, n.ParameterName });
            return;
        }
        // Unary PoseVM nodes (Slots, LinkedLayer, RigGraph, Retarget, Procedural IK/Spring)
        outNode.Inputs.push_back({ "Input", "Pose", posePinCol, false, "" });
        outNode.Outputs.push_back({ "Pose", "Pose", posePinCol, false, n.TargetRef });
    }

    ImU32 PoseNodeHeaderColor(std::string_view nt) {
        if (IsRootStateMachineNodeType(nt) || IsOutputPoseNodeType(nt)) {
            return EditorTheme::ToU32(EditorTheme::PlayGreen);
        }
        if (nt == "SaveCachedPose" || nt == "UseCachedPose") {
            return EditorTheme::ToU32(EditorTheme::CompileCyan);
        }
        if (nt == "BlendByBool" || nt == "BlendByInt" || nt == "SelectPoseByEnum" ||
            nt == "BlendAdditive" || nt == "BlendOverride" ||
            nt == "BlendLayerAdditive" || nt == "BlendLayerOverride") {
            return EditorTheme::ToU32(EditorTheme::CatAnimation);
        }
        if (nt == "EvaluateSlot" || nt == "EvaluateSlotAdditive" ||
            nt == "InvokeLinkedLayer" || nt == "InvokeLinkedLayerAdditive" ||
            nt == "ExecuteRigGraph" || nt == "RuntimeRetarget") {
            return EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::AccentPrimary, 0.72f));
        }
        return EditorTheme::ToU32(EditorTheme::BgHeader);
    }

    const char* PoseNodeCategory(std::string_view nt) noexcept {
        if (IsRootStateMachineNodeType(nt) || IsOutputPoseNodeType(nt) || nt == "SampleClip") return "Flow";
        if (nt == "SaveCachedPose" || nt == "UseCachedPose") return "Cache";
        if (nt.find("Blend") != std::string_view::npos || nt == "SelectPoseByEnum") return "Blend";
        if (nt.find("Slot") != std::string_view::npos || nt.find("LinkedLayer") != std::string_view::npos ||
            nt == "ExecuteRigGraph" || nt == "RuntimeRetarget") return "Slots & Rig";
        return "Procedural IK";
    }

} // namespace

    bool AnimationStudioPanel::InitializeDefaultPoseGraph(std::string* outError) {
        const bool ok = m_ControllerDoc.Modify("Initialize Pose Graph", [&](AnimatorControllerDefinition& def) {
            bool hasRoot = false;
            bool hasOut = false;
            AnimationId rootId;
            AnimationId outId;
            for (const auto& n : def.PoseGraphNodes) {
                if (IsRootStateMachineNodeType(n.NodeType)) { hasRoot = true; rootId = n.Id; }
                if (IsOutputPoseNodeType(n.NodeType)) { hasOut = true; outId = n.Id; }
            }
            if (!hasRoot) {
                PoseGraphNodeDefinition root;
                root.Id = "pg_root_sm";
                while (std::any_of(def.PoseGraphNodes.begin(), def.PoseGraphNodes.end(),
                                   [&](const auto& n) { return n.Id == root.Id; })) {
                    root.Id = GenerateAnimationId();
                }
                root.Name = "StateMachine";
                root.NodeType = "StateMachine";
                root.GraphPosition = { 80.0f, 180.0f };
                rootId = root.Id;
                def.PoseGraphNodes.insert(def.PoseGraphNodes.begin(), std::move(root));
            }
            if (!hasOut) {
                PoseGraphNodeDefinition out;
                out.Id = "pg_output_pose";
                while (std::any_of(def.PoseGraphNodes.begin(), def.PoseGraphNodes.end(),
                                   [&](const auto& n) { return n.Id == out.Id; })) {
                    out.Id = GenerateAnimationId();
                }
                out.Name = "Output Pose";
                out.NodeType = "OutputPose";
                out.GraphPosition = { 460.0f, 180.0f };
                outId = out.Id;
                def.PoseGraphNodes.push_back(std::move(out));
            }
            if (def.PoseGraphLinks.empty() && def.PoseGraphNodes.size() == 2 && !rootId.empty() && !outId.empty()) {
                PoseGraphLinkDefinition lk;
                lk.Id = GenerateAnimationId();
                lk.FromNodeId = rootId;
                lk.ToNodeId = outId;
                lk.InputPin = "Input";
                def.PoseGraphLinks.push_back(std::move(lk));
            }
            ++def.LayoutRevision;
            return true;
        }, outError);
        if (ok) {
            RefreshControllerAfterUndoRedo();
            m_PoseGraphCanvas.FrameAll(BuildPoseGraphCanvasModel(), 60.0f);
        }
        return ok;
    }

    bool AnimationStudioPanel::AddControllerPoseGraphLink(const AnimationId& fromNodeId,
                                                          const AnimationId& toNodeId,
                                                          const std::string& inputPin,
                                                          std::string* outError) {
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        };
        const auto& curDef = m_ControllerDoc.GetDefinition();
        auto findNode = [&](const AnimationId& id) -> const PoseGraphNodeDefinition* {
            for (const auto& n : curDef.PoseGraphNodes) {
                if (n.Id == id) return &n;
            }
            return nullptr;
        };
        if (!findNode(fromNodeId) || !findNode(toNodeId)) {
            return fail("PoseGraph link endpoint node not found.");
        }
        if (WouldPoseGraphLinkCreateCycle(curDef, fromNodeId, toNodeId)) {
            return fail("Cannot connect PoseGraph nodes: link would create a cycle.");
        }
        const std::string pin = inputPin.empty() ? "Input" : inputPin;
        const bool ok = m_ControllerDoc.Modify("Connect PoseGraph Nodes", [&](AnimatorControllerDefinition& def) {
            // Single driver per input pin: replace existing link targeting (toNodeId, pin).
            def.PoseGraphLinks.erase(
                std::remove_if(def.PoseGraphLinks.begin(), def.PoseGraphLinks.end(),
                               [&](const PoseGraphLinkDefinition& lk) {
                                   return lk.ToNodeId == toNodeId &&
                                          (lk.InputPin == pin || (lk.InputPin.empty() && pin == "Input"));
                               }),
                def.PoseGraphLinks.end());
            PoseGraphLinkDefinition lk;
            lk.Id = GenerateAnimationId();
            lk.FromNodeId = fromNodeId;
            lk.ToNodeId = toNodeId;
            lk.InputPin = pin;
            def.PoseGraphLinks.push_back(std::move(lk));
            ++def.LayoutRevision;
            return true;
        }, outError);
        if (ok) {
            RefreshControllerAfterUndoRedo();
            m_StatusIsError = false;
        }
        return ok;
    }

    bool AnimationStudioPanel::RemoveControllerPoseGraphLink(const AnimationId& linkId, std::string* outError) {
        bool found = false;
        const bool ok = m_ControllerDoc.Modify("Disconnect PoseGraph Link", [&](AnimatorControllerDefinition& def) {
            const size_t before = def.PoseGraphLinks.size();
            def.PoseGraphLinks.erase(
                std::remove_if(def.PoseGraphLinks.begin(), def.PoseGraphLinks.end(),
                               [&](const PoseGraphLinkDefinition& lk) { return lk.Id == linkId; }),
                def.PoseGraphLinks.end());
            found = (def.PoseGraphLinks.size() != before);
            if (found) ++def.LayoutRevision;
            return found;
        }, outError);
        if (ok && found) {
            RefreshControllerAfterUndoRedo();
            m_StatusIsError = false;
            return true;
        }
        return false;
    }

    bool AnimationStudioPanel::MoveControllerPoseGraphNodePositions(
        const std::vector<std::pair<AnimationId, glm::vec2>>& positions,
        std::string* outError) {
        if (positions.empty()) return true;
        const bool ok = m_ControllerDoc.Modify("Move PoseGraph Nodes", [&](AnimatorControllerDefinition& def) {
            bool changed = false;
            for (const auto& [nid, pos] : positions) {
                if (!std::isfinite(pos.x) || !std::isfinite(pos.y)) return false;
                for (auto& n : def.PoseGraphNodes) {
                    if (n.Id == nid && (n.GraphPosition.x != pos.x || n.GraphPosition.y != pos.y)) {
                        n.GraphPosition = pos;
                        changed = true;
                        break;
                    }
                }
            }
            if (changed) ++def.LayoutRevision;
            return true;
        }, outError);
        if (ok) m_ControllerCompiledRev = m_ControllerDoc.GetCurrentRevision();
        return ok;
    }

    NodeCanvasModel AnimationStudioPanel::BuildPoseGraphCanvasModel() const {
        NodeCanvasModel model;
        model.StateMachineEdgeRouting = false;
        model.FocusDimUnrelatedWires = false;
        model.ShowWireLabelsOnlyWhenFocused = false;
        model.OpenCreateMenuOnWireDrop = true;

        const auto& def = m_ControllerDoc.GetDefinition();
        const auto& sel = m_ControllerDoc.GetSelection();
        const ImU32 posePinCol = NodeCanvasWidget::ColorForValueTypeTag("Pose");

        bool hasRootNode = false;
        bool hasOutputNode = false;
        std::unordered_map<AnimationId, uint64_t> idToCanvas;
        idToCanvas.reserve(def.PoseGraphNodes.size());

        for (size_t i = 0; i < def.PoseGraphNodes.size(); ++i) {
            const auto& n = def.PoseGraphNodes[i];
            if (IsRootStateMachineNodeType(n.NodeType)) hasRootNode = true;
            if (IsOutputPoseNodeType(n.NodeType)) hasOutputNode = true;

            const uint64_t cid = EncodeCanvasPoseNodeId(i);
            idToCanvas[n.Id] = cid;

            NodeCanvasNode node;
            node.ID = cid;
            node.Title = n.Name.empty() ? n.NodeType : n.Name;
            std::string sub = n.NodeType;
            bool compiledActive = false;
            if (m_LastValidProgram) {
                auto itOp = m_LastValidProgram->PoseNodeToOpIndex.find(n.Id);
                if (itOp != m_LastValidProgram->PoseNodeToOpIndex.end()) {
                    if (itOp->second >= 0) {
                        compiledActive = true;
                        sub += (n.MaxLOD < 255) ? (" · LOD<=" + std::to_string(n.MaxLOD)) : " · Active";
                    } else {
                        sub += " · Pass";
                    }
                }
            }
            node.Subtitle = std::move(sub);
            node.Position = { n.GraphPosition.x, n.GraphPosition.y };
            node.MinWidth = 192.0f;
            node.HeaderColor = PoseNodeHeaderColor(n.NodeType);
            node.Selected = (sel.Kind == ControllerSelectionKind::PoseGraphNode && sel.SelectedId == n.Id);
            node.IsActive = compiledActive;
            node.HasError = std::find(m_ControllerErrorNodeIds.begin(), m_ControllerErrorNodeIds.end(), n.Id) != m_ControllerErrorNodeIds.end();
            PopulatePoseNodePins(n, node);
            model.Nodes.push_back(std::move(node));
        }

        if (!hasRootNode) {
            NodeCanvasNode rootNode;
            rootNode.ID = kCanvasNodePoseRootSM;
            rootNode.Title = "Root StateMachine";
            rootNode.Subtitle = "Virtual Base Pose";
            rootNode.Position = { 60.0f, 180.0f };
            rootNode.MinWidth = 186.0f;
            rootNode.HeaderColor = EditorTheme::ToU32(EditorTheme::PlayGreen);
            rootNode.IsActive = (m_LastValidProgram != nullptr);
            rootNode.Outputs.push_back({ "Pose", "Pose", posePinCol, false, "Base" });
            model.Nodes.push_back(std::move(rootNode));
        }

        if (!hasOutputNode) {
            NodeCanvasNode outNode;
            outNode.ID = kCanvasNodePoseOutput;
            outNode.Title = "Output Pose";
            outNode.Subtitle = "Virtual Final Sink";
            outNode.Position = { 260.0f + static_cast<float>(def.PoseGraphNodes.size()) * 230.0f, 180.0f };
            outNode.MinWidth = 176.0f;
            outNode.HeaderColor = EditorTheme::ToU32(EditorTheme::PlayGreen);
            outNode.IsActive = (m_LastValidProgram != nullptr);
            outNode.Inputs.push_back({ "Input", "Pose", posePinCol, false, "Final" });
            model.Nodes.push_back(std::move(outNode));
        }

        if (!def.PoseGraphLinks.empty()) {
            for (size_t li = 0; li < def.PoseGraphLinks.size(); ++li) {
                const auto& lk = def.PoseGraphLinks[li];
                auto itF = idToCanvas.find(lk.FromNodeId);
                auto itT = idToCanvas.find(lk.ToNodeId);
                if (itF == idToCanvas.end() || itT == idToCanvas.end()) continue;

                const std::string toPin = lk.InputPin.empty() ? "Input" : lk.InputPin;
                NodeCanvasWire w;
                w.WireID = static_cast<uint64_t>(1 + li);
                w.FromNodeID = itF->second;
                w.FromPin = "Pose";
                w.ToNodeID = itT->second;
                w.ToPin = toPin;
                w.Directed = true;
                w.Color = posePinCol;

                for (auto& n : model.Nodes) {
                    if (n.ID == w.FromNodeID && !n.Outputs.empty()) n.Outputs.front().Connected = true;
                    if (n.ID == w.ToNodeID) {
                        for (auto& inp : n.Inputs) {
                            if (inp.Name == toPin) { inp.Connected = true; break; }
                        }
                    }
                }
                model.Wires.push_back(std::move(w));
            }
        } else if (!def.PoseGraphNodes.empty()) {
            // Legacy sequential order preview wires (read-only WireID = 0).
            uint64_t prevId = hasRootNode ? 0 : kCanvasNodePoseRootSM;
            for (size_t i = 0; i < def.PoseGraphNodes.size(); ++i) {
                const uint64_t curId = EncodeCanvasPoseNodeId(i);
                if (prevId != 0 && prevId != curId) {
                    NodeCanvasWire w;
                    w.WireID = 0;
                    w.FromNodeID = prevId;
                    w.FromPin = "Pose";
                    w.ToNodeID = curId;
                    w.ToPin = "Input";
                    w.Directed = true;
                    w.Color = EditorTheme::ToU32(EditorTheme::TextMuted);
                    w.Label = "implicit";
                    model.Wires.push_back(std::move(w));
                }
                prevId = curId;
            }
            if (!hasOutputNode && prevId != 0) {
                NodeCanvasWire w;
                w.WireID = 0;
                w.FromNodeID = prevId;
                w.FromPin = "Pose";
                w.ToNodeID = kCanvasNodePoseOutput;
                w.ToPin = "Input";
                w.Directed = true;
                w.Color = EditorTheme::ToU32(EditorTheme::TextMuted);
                w.Label = "implicit";
                model.Wires.push_back(std::move(w));
            }
        }

        static const char* kCatalogTypes[] = {
            "StateMachine", "OutputPose", "SampleClip",
            "SaveCachedPose", "UseCachedPose",
            "BlendByBool", "BlendByInt", "SelectPoseByEnum",
            "BlendAdditive", "BlendOverride",
            "EvaluateSlot", "InvokeLinkedLayer", "ExecuteRigGraph", "RuntimeRetarget",
            "ApplyLocalBoneOverride", "ApplyOffsetRootBone", "ApplyLocomotionWarping",
            "ApplyFootIK", "ApplyLookAtIK", "ApplyHandIK", "ApplyChainIK", "ApplySpringBones"
        };
        model.Catalog.reserve(std::size(kCatalogTypes));
        for (const char* t : kCatalogTypes) {
            model.Catalog.push_back({ t, t, PoseNodeCategory(t), t, std::nullopt });
        }
        return model;
    }

    void AnimationStudioPanel::RenderControllerPoseGraphPane(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 34.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimControllerPoseGraph", ImVec2(width, height), false,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        DrawStudioPaneShell(ImGui::GetWindowDrawList(), panePos, ImVec2(panePos.x + width, panePos.y + height), kHeaderH);
        const auto& def = m_ControllerDoc.GetDefinition();

        ImGui::SetCursorPos(ImVec2(10.0f, 5.0f));
        if (EditorWidgets::SegmentedTextButton("##PoseSubModeFSM", nullptr, "FSM", false,
                                               "State Machine Graph", 42.0f, false, false)) {
            m_ControllerGraphSubMode = ControllerGraphSubMode::StateMachine;
        }
        ImGui::SameLine(0.0f, 1.0f);
        if (EditorWidgets::SegmentedTextButton("##PoseSubModePose", nullptr, "Pose", true,
                                               "Visual PoseVM / AnimGraph Canvas", 46.0f, false, false)) {
            m_ControllerGraphSubMode = ControllerGraphSubMode::PoseGraph;
        }
        ImGui::SameLine(0.0f, 8.0f);
        if (EditorWidgets::AccentButton("Init Graph##PoseInit", EditorTheme::AccentPrimary, ImVec2(78.0f, 24.0f))) {
            InitializeDefaultPoseGraph();
        }
        ImGui::SameLine(0.0f, 5.0f);
        if (EditorWidgets::HudIconButton("##PoseFrameAll", KITE_ICON_MAXIMIZE, false, "Frame All Nodes", {}, ImVec2(26.0f, 24.0f))) {
            m_PoseGraphCanvas.FrameAll(BuildPoseGraphCanvasModel(), 60.0f);
        }
        ImGui::SameLine(0.0f, 5.0f);
        if (EditorWidgets::SegmentedTextButton("##PoseAddNode", nullptr, "+ Node", false,
                                               "Open PoseVM Node Creation Menu", 58.0f, false, false)) {
            m_PoseGraphCanvas.OpenCreatePopupAtGraphPos(ImVec2(260.0f, 180.0f));
        }

        if (width >= 480.0f) {
            char countBuf[64];
            std::snprintf(countBuf, sizeof(countBuf), "%zu nodes · %zu links",
                          def.PoseGraphNodes.size(), def.PoseGraphLinks.size());
            const float countPillW = ImGui::CalcTextSize(countBuf).x + 18.0f;
            ImGui::SameLine(std::max(320.0f, width - countPillW - 10.0f));
            ImGui::SetCursorPosY(6.0f);
            DrawStudioMetricPill(nullptr, countBuf, &EditorTheme::TextSecondary);
        }

        ImGui::SetCursorPos(ImVec2(1.0f, kHeaderH));
        ImGui::BeginChild("##AnimPoseCanvasWrap", ImVec2(std::max(32.0f, width - 2.0f), std::max(32.0f, height - kHeaderH - 1.0f)), false);

        const NodeCanvasModel model = BuildPoseGraphCanvasModel();
        NodeCanvasCallbacks cb;
        cb.CanConnect = [&](uint64_t fromID, std::string_view, uint64_t toID, std::string_view, std::string* reason) -> bool {
            if (fromID == toID) {
                if (reason) *reason = "Cannot connect node to itself";
                return false;
            }
            if (fromID == kCanvasNodePoseOutput) {
                if (reason) *reason = "Output Pose cannot drive another node";
                return false;
            }
            if (toID == kCanvasNodePoseRootSM) {
                if (reason) *reason = "Cannot connect into Root StateMachine";
                return false;
            }
            const auto& curDef = m_ControllerDoc.GetDefinition();
            const AnimationId fromAnim = ResolveCanvasNodeAnimId(curDef, fromID);
            const AnimationId toAnim = ResolveCanvasNodeAnimId(curDef, toID);
            if (!fromAnim.empty() && !toAnim.empty() && WouldPoseGraphLinkCreateCycle(curDef, fromAnim, toAnim)) {
                if (reason) *reason = "Link would create a PoseGraph cycle";
                return false;
            }
            return true;
        };
        cb.OnConnect = [&](uint64_t fromID, std::string_view, uint64_t toID, std::string_view toPin, std::string* reason) -> bool {
            if (fromID == kCanvasNodePoseRootSM || toID == kCanvasNodePoseOutput) {
                InitializeDefaultPoseGraph();
            }
            const auto& curDef = m_ControllerDoc.GetDefinition();
            AnimationId fromAnim = ResolveCanvasNodeAnimId(curDef, fromID);
            AnimationId toAnim = ResolveCanvasNodeAnimId(curDef, toID);
            if (fromID == kCanvasNodePoseRootSM) {
                for (const auto& n : curDef.PoseGraphNodes) {
                    if (IsRootStateMachineNodeType(n.NodeType)) { fromAnim = n.Id; break; }
                }
            }
            if (toID == kCanvasNodePoseOutput) {
                for (const auto& n : curDef.PoseGraphNodes) {
                    if (IsOutputPoseNodeType(n.NodeType)) { toAnim = n.Id; break; }
                }
            }
            if (fromAnim.empty() || toAnim.empty()) return false;
            return AddControllerPoseGraphLink(fromAnim, toAnim, std::string(toPin), reason);
        };
        cb.OnSelectionChanged = [&](const std::vector<uint64_t>& selIds) {
            if (selIds.empty()) return;
            CanvasNodeKind k = CanvasNodeKind::Invalid;
            size_t idx = 0;
            if (DecodeCanvasNodeId(selIds.front(), k, idx) && k == CanvasNodeKind::PoseGraphNode) {
                const auto& curDef = m_ControllerDoc.GetDefinition();
                if (idx < curDef.PoseGraphNodes.size()) {
                    m_SelectedPoseNodeIdx = static_cast<int>(idx);
                    m_ControllerDoc.SelectPoseGraphNode(curDef.PoseGraphNodes[idx].Id);
                    m_ControllerTab = ControllerAuthoringTab::Inspector;
                }
            }
        };
        cb.OnDeleteSelected = [&](const std::vector<uint64_t>& selIds) {
            std::vector<size_t> idxs;
            for (uint64_t nid : selIds) {
                CanvasNodeKind k = CanvasNodeKind::Invalid;
                size_t idx = 0;
                if (DecodeCanvasNodeId(nid, k, idx) && k == CanvasNodeKind::PoseGraphNode) {
                    idxs.push_back(idx);
                }
            }
            std::sort(idxs.begin(), idxs.end(), std::greater<size_t>());
            idxs.erase(std::unique(idxs.begin(), idxs.end()), idxs.end());
            for (size_t idx : idxs) {
                RemoveControllerPoseGraphNode(idx);
            }
        };
        cb.OnDeleteWire = [&](size_t, const NodeCanvasWire& wire) {
            const auto& curDef = m_ControllerDoc.GetDefinition();
            if (wire.WireID > 0 && wire.WireID - 1 < curDef.PoseGraphLinks.size()) {
                RemoveControllerPoseGraphLink(curDef.PoseGraphLinks[wire.WireID - 1].Id);
            }
        };
        cb.OnDisconnectWire = [&](const NodeCanvasWire& wire) -> bool {
            const auto& curDef = m_ControllerDoc.GetDefinition();
            if (wire.WireID > 0 && wire.WireID - 1 < curDef.PoseGraphLinks.size()) {
                return RemoveControllerPoseGraphLink(curDef.PoseGraphLinks[wire.WireID - 1].Id);
            }
            return false;
        };
        cb.OnBeginMove = [&]() {
            if (!m_ControllerDoc.IsInTransaction()) {
                m_PoseGraphNodeDragActive = m_ControllerDoc.BeginTransaction();
            }
        };
        cb.OnMoveNodes = [&](const std::vector<std::pair<uint64_t, std::array<float, 2>>>& updates) {
            auto* cand = m_ControllerDoc.GetTransactionCandidate();
            if (!cand) return;
            for (const auto& [nid, pos] : updates) {
                CanvasNodeKind k = CanvasNodeKind::Invalid;
                size_t idx = 0;
                if (DecodeCanvasNodeId(nid, k, idx) && k == CanvasNodeKind::PoseGraphNode && idx < cand->PoseGraphNodes.size()) {
                    cand->PoseGraphNodes[idx].GraphPosition = { pos[0], pos[1] };
                }
            }
        };
        cb.OnEndMove = [&](bool cancelled) {
            if (!m_PoseGraphNodeDragActive) return;
            m_PoseGraphNodeDragActive = false;
            if (cancelled) {
                m_ControllerDoc.CancelTransaction();
            } else {
                if (auto* cand = m_ControllerDoc.GetTransactionCandidate()) ++cand->LayoutRevision;
                m_ControllerDoc.CommitTransaction("Move PoseGraph Nodes");
                m_ControllerCompiledRev = m_ControllerDoc.GetCurrentRevision();
            }
        };
        cb.OnCreateNode = [&](const NodeCanvasCreateEntry& entry,
                              std::array<float, 2> graphPos,
                              std::optional<NodeCanvasPendingLink> pendingLink) -> uint64_t {
            if (entry.TypeID.empty()) return 0;
            PoseGraphNodeDefinition pgNode;
            pgNode.Id = GenerateAnimationId();
            pgNode.Name = entry.TypeID;
            pgNode.NodeType = entry.TypeID;
            pgNode.GraphPosition = { graphPos[0], graphPos[1] };
            if (entry.TypeID == "EvaluateSlot") pgNode.TargetRef = "DefaultSlot";
            size_t newIdx = 0;
            const bool ok = m_ControllerDoc.Modify("Add PoseVM Node", [&](AnimatorControllerDefinition& d) {
                newIdx = d.PoseGraphNodes.size();
                d.PoseGraphNodes.push_back(pgNode);
                ++d.LayoutRevision;
                return true;
            });
            if (!ok) return 0;
            m_SelectedPoseNodeIdx = static_cast<int>(newIdx);
            m_ControllerDoc.SelectPoseGraphNode(pgNode.Id);
            RefreshControllerAfterUndoRedo();
            if (pendingLink.has_value()) {
                const auto& curDef = m_ControllerDoc.GetDefinition();
                const AnimationId peerId = ResolveCanvasNodeAnimId(curDef, pendingLink->SourceNodeID);
                if (!peerId.empty()) {
                    if (pendingLink->SourceIsOutput) AddControllerPoseGraphLink(peerId, pgNode.Id, "Input");
                    else AddControllerPoseGraphLink(pgNode.Id, peerId, std::string(pendingLink->SourcePin));
                }
            }
            m_ControllerTab = ControllerAuthoringTab::Inspector;
            return EncodeCanvasPoseNodeId(newIdx);
        };

        m_PoseGraphCanvas.Draw("##AnimPoseCanvas", model, cb);
        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    void AnimationStudioPanel::RenderPoseGraphNodeInspector() {
        const auto& def = m_ControllerDoc.GetDefinition();
        const auto& sel = m_ControllerDoc.GetSelection();
        size_t nodeIdx = def.PoseGraphNodes.size();
        for (size_t i = 0; i < def.PoseGraphNodes.size(); ++i) {
            if (def.PoseGraphNodes[i].Id == sel.SelectedId) {
                nodeIdx = i;
                break;
            }
        }
        if (nodeIdx >= def.PoseGraphNodes.size()) {
            EditorWidgets::DrawEmptyState(EditorIconId::Settings, "No Pose Node Selected",
                                          "Select a node in the Pose Graph canvas to inspect.");
            return;
        }
        PoseGraphNodeDefinition edit = def.PoseGraphNodes[nodeIdx];
        ImGui::TextColored(EditorTheme::CatAnimation, "PoseVM Node: %s", edit.NodeType.c_str());
        if (ImGui::SmallButton("Delete Pose Node")) {
            RemoveControllerPoseGraphNode(nodeIdx);
            return;
        }
        ImGui::Separator();

        bool mod = false;
        if (EditorWidgets::BeginPropertyGrid("##PoseNodeInspGrid", 0.40f)) {
            auto textRow = [&](const char* label, const char* id, const char* hint, std::string& field) {
                EditorWidgets::PropertyRow(label);
                char buf[256]{};
                std::snprintf(buf, sizeof(buf), "%s", field.c_str());
                const bool enter = ImGui::InputTextWithHint(id, hint, buf, sizeof(buf), ImGuiInputTextFlags_EnterReturnsTrue);
                if (enter || ImGui::IsItemDeactivatedAfterEdit()) {
                    if (field != buf) { field = buf; mod = true; }
                }
            };
            textRow("Name", "##PGInspName", "Node name...", edit.Name);
            textRow("TargetRef", "##PGInspTarget", "Slot / Mask / RigGraph...", edit.TargetRef);
            textRow("Param Name", "##PGInspParam", "Parameter name...", edit.ParameterName);
            textRow("Cache Name", "##PGInspCache", "Cache key...", edit.CacheName);
            EditorWidgets::PropertyRow("Blend / Weight");
            mod |= ImGui::DragFloat("##PGInspBlend", &edit.BlendTimeSeconds, 0.02f, 0.0f, 5.0f, "%.2f");
            EditorWidgets::PropertyRow("Max LOD");
            int maxLod = static_cast<int>(edit.MaxLOD);
            if (ImGui::SliderInt("##PGInspMaxLOD", &maxLod, 0, 255)) {
                edit.MaxLOD = static_cast<uint8_t>(std::clamp(maxLod, 0, 255));
                mod = true;
            }
            EditorWidgets::EndPropertyGrid();
        }
        if (mod) {
            UpdateControllerPoseGraphNode(nodeIdx, edit);
        }
    }

} // namespace Kite
