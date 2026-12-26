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
#include <Kite/ControlRigStudioPanel.hpp>

#include <queue>
#include <unordered_map>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    struct RigOpMetaCR {
        const char* Name;
        const char* Category;
        ImU32 HeaderColor;
        const char* OutPin;
        const char* OutType;
        std::vector<std::pair<const char*, const char*>> InPins;
    };

    RigOpMetaCR GetRigOpMetaCR(RigGraphOpCode op) {
        const ImU32 kColSkel   = EditorTheme::ToU32(EditorTheme::InfoBlue);
        const ImU32 kColCtrl   = EditorTheme::ToU32(EditorTheme::AccentPrimary);
        const ImU32 kColIK     = EditorTheme::ToU32(EditorTheme::PlayGreen);
        const ImU32 kColMath   = EditorTheme::ToU32(EditorTheme::AxisW);
        const ImU32 kColCurve  = EditorTheme::ToU32(EditorTheme::CatUI);
        switch (op) {
            case RigGraphOpCode::GetBoneLocal:         return { "GetBoneLocal", "Skeleton", kColSkel, "Transform", "Transform", {} };
            case RigGraphOpCode::GetBoneModel:         return { "GetBoneModel", "Skeleton", kColSkel, "Transform", "Transform", {} };
            case RigGraphOpCode::SetBoneLocal:         return { "SetBoneLocal", "Skeleton", kColSkel, "Out", "Transform", { { "In", "Transform" } } };
            case RigGraphOpCode::SetBoneModel:         return { "SetBoneModel", "Skeleton", kColSkel, "Out", "Transform", { { "In", "Transform" } } };
            case RigGraphOpCode::PropagateChildrenFK:  return { "PropagateChildrenFK", "Skeleton", kColSkel, "Transform", "Transform", {} };
            case RigGraphOpCode::AimConstraint:        return { "AimConstraint", "Constraints & IK", kColIK, "Out", "Quat", { { "Target", "Vec3" }, { "Up", "Vec3" } } };
            case RigGraphOpCode::ParentConstraint:     return { "ParentConstraint", "Constraints & IK", kColIK, "Out", "Transform", { { "Parent", "Transform" } } };
            case RigGraphOpCode::TwistDistribute:      return { "TwistDistribute", "Constraints & IK", kColIK, "Twist", "Float", {} };
            case RigGraphOpCode::CorrectivePoseDriver: return { "CorrectivePoseDriver", "Constraints & IK", kColIK, "Weight", "Float", {} };
            case RigGraphOpCode::TwoBoneIK:            return { "TwoBoneIK", "Constraints & IK", kColIK, "Effector", "Vec3", { { "Target", "Vec3" }, { "Pole", "Vec3" }, { "EndRot", "Quat" } } };
            case RigGraphOpCode::FABRIK:               return { "FABRIK", "Constraints & IK", kColIK, "Effector", "Vec3", { { "Target", "Vec3" } } };
            case RigGraphOpCode::FBIKPelvisConstraint: return { "FBIKPelvisConstraint", "Constraints & IK", kColIK, "Offset", "Float", {} };
            case RigGraphOpCode::SpringStep:           return { "SpringStep", "Constraints & IK", kColIK, "Pos", "Vec3", {} };
            case RigGraphOpCode::MathScalar:           return { "MathScalar", "Math", kColMath, "Result", "Float", { { "A", "Float" }, { "B", "Float" }, { "C", "Float" } } };
            case RigGraphOpCode::MathVec3:             return { "MathVec3", "Math", kColMath, "Result", "Vec3", { { "A", "Vec3" }, { "B", "Vec3" }, { "T", "Float" } } };
            case RigGraphOpCode::MathQuat:             return { "MathQuat", "Math", kColMath, "Result", "Quat", { { "A", "Quat" }, { "B", "Quat" }, { "T", "Float" } } };
            case RigGraphOpCode::Clamp:                return { "Clamp", "Math", kColMath, "Out", "Float", { { "In", "Float" } } };
            case RigGraphOpCode::Remap:                return { "Remap", "Math", kColMath, "Out", "Float", { { "In", "Float" } } };
            case RigGraphOpCode::CurveEval:            return { "CurveEval", "Curves", kColCurve, "Value", "Float", {} };
            case RigGraphOpCode::WriteCurve:           return { "WriteCurve", "Curves", kColCurve, "Out", "Float", { { "Value", "Float" } } };
            case RigGraphOpCode::GetControl:           return { "GetControl", "Controls", kColCtrl, "Transform", "Transform", {} };
            case RigGraphOpCode::SetControl:           return { "SetControl", "Controls", kColCtrl, "Out", "Transform", { { "In", "Transform" } } };
            case RigGraphOpCode::SpaceSwitch:          return { "SpaceSwitch", "Controls", kColCtrl, "Transform", "Transform", { { "In", "Transform" } } };
            case RigGraphOpCode::TransformMul:         return { "TransformMul", "Math", kColMath, "Out", "Transform", { { "A", "Transform" }, { "B", "Transform" } } };
            case RigGraphOpCode::TransformInverse:     return { "TransformInverse", "Math", kColMath, "Out", "Transform", { { "In", "Transform" } } };
            case RigGraphOpCode::FullBodyIK:           return { "FullBodyIK", "Constraints & IK", kColIK, "Effector", "Vec3", { { "Target", "Vec3" } } };
            case RigGraphOpCode::ComposeTransform:     return { "ComposeTransform", "Math", kColMath, "Transform", "Transform", { { "Pos", "Vec3" }, { "Rot", "Quat" }, { "Scale", "Vec3" } } };
            case RigGraphOpCode::DecomposeTransform:   return { "DecomposeTransform", "Math", kColMath, "Vec3", "Vec3", { { "In", "Transform" } } };
            case RigGraphOpCode::MakeVec3:             return { "MakeVec3", "Math", kColMath, "Vec3", "Vec3", { { "X", "Float" }, { "Y", "Float" }, { "Z", "Float" } } };
            case RigGraphOpCode::BreakVec3:            return { "BreakVec3", "Math", kColMath, "Float", "Float", { { "In", "Vec3" } } };
            case RigGraphOpCode::HingeConstraint:      return { "HingeConstraint", "Constraints & IK", kColIK, "Angle", "Float", {} };
            case RigGraphOpCode::CCDIK:                return { "CCDIK", "Constraints & IK", kColIK, "Effector", "Vec3", { { "Target", "Vec3" } } };
            case RigGraphOpCode::WorldTrace:           return { "WorldTrace", "World / Scene", EditorTheme::ToU32(EditorTheme::WarningAmber), "Hit", "Transform", { { "Start", "Vec3" }, { "Dir", "Vec3" } } };
            case RigGraphOpCode::ReadSceneEntity:      return { "ReadSceneEntity", "World / Scene", EditorTheme::ToU32(EditorTheme::WarningAmber), "Transform", "Transform", {} };
        }
        return { "MathScalar", "Math", kColMath, "Out", "Float", {} };
    }

    ImU32 RigPinColorCR(std::string_view typeTag) noexcept {
        if (typeTag == "Transform") return EditorTheme::ToU32(EditorTheme::AccentPrimary);
        if (typeTag == "Vec3")      return EditorTheme::ToU32(EditorTheme::WarningAmber);
        if (typeTag == "Quat")      return EditorTheme::ToU32(EditorTheme::InfoBlue);
        if (typeTag == "Float")     return EditorTheme::ToU32(EditorTheme::PlayGreen);
        return EditorTheme::ToU32(EditorTheme::TextPrimary);
    }

    bool WouldCreateCycleCR(const std::vector<RigGraphNodeDefinition>& nodes,
                            const std::string& fromId,
                            const std::string& toId) {
        if (fromId == toId) return true;
        std::unordered_map<std::string, const RigGraphNodeDefinition*> byId;
        byId.reserve(nodes.size());
        for (const auto& n : nodes) byId.emplace(n.Id, &n);

        std::queue<std::string> q;
        q.push(fromId);
        std::unordered_map<std::string, bool> visited;
        visited[fromId] = true;
        while (!q.empty()) {
            const std::string cur = q.front();
            q.pop();
            auto it = byId.find(cur);
            if (it == byId.end()) continue;
            for (const std::string& dep : it->second->InputNodeIds) {
                if (dep == toId) return true;
                if (!visited[dep]) {
                    visited[dep] = true;
                    q.push(dep);
                }
            }
        }
        return false;
    }

    std::string RigOpNameFromTypeIdCR(std::string_view typeId, RigGraphOpCode& outOp) {
        for (uint8_t i = 0; i <= static_cast<uint8_t>(RigGraphOpCode::ReadSceneEntity); ++i) {
            const RigGraphOpCode op = static_cast<RigGraphOpCode>(i);
            const RigOpMetaCR meta = GetRigOpMetaCR(op);
            if (typeId == meta.Name) {
                outOp = op;
                return meta.Name;
            }
        }
        outOp = RigGraphOpCode::MathScalar;
        return "MathScalar";
    }

    bool NodeMatchesModuleFilterCR(const RigGraphNodeDefinition& n, int filterIdx) {
        switch (filterIdx) {
            case 1: return n.Id.starts_with("fwd_root_");
            case 2: return n.Id.starts_with("tur_") || n.Id.starts_with("gun_") || n.Id.starts_with("tgt_");
            case 3: return n.Id.starts_with("leg_");
            case 4: return n.Id.starts_with("fk_");
            case 5: return n.Id.starts_with("pis_");
            case 6: return n.Id.starts_with("jig_");
            case 7: return n.OpCode == RigGraphOpCode::WorldTrace || n.OpCode == RigGraphOpCode::ReadSceneEntity;
            default: return true;
        }
    }

} // namespace

    bool ControlRigStudioPanel::AddRigGraphNode(const RigGraphNodeDefinition& node, std::string* outError) {
        RigGraphNodeDefinition item = node;
        const bool isBw = (m_ActiveRigSolveTab == 1);
        const bool ok = m_Document.Modify("Add RigGraph Node", [&](RigGraphDefinition& def) {
            auto& list = isBw ? def.BackwardNodes : def.Nodes;
            if (item.Id.empty()) item.Id = (isBw ? "bw_node_" : "rig_node_") + std::to_string(list.size() + 1);
            for (const auto& ex : list) {
                if (ex.Id == item.Id) {
                    if (outError) *outError = "Duplicate RigGraph node Id: " + item.Id;
                    return false;
                }
            }
            list.push_back(item);
            return true;
        }, outError);
        if (ok) {
            const auto& list = isBw ? m_Document.GetDefinition().BackwardNodes
                                    : m_Document.GetDefinition().Nodes;
            m_SelectedRigNodeIdx = static_cast<int>(list.size()) - 1;
            m_SelectedRigControlName.clear();
            m_SelectedRigNullName.clear();
        }
        return ok;
    }

    bool ControlRigStudioPanel::RemoveRigGraphNode(const std::string& nodeId, bool backward, std::string* outError) {
        const bool ok = m_Document.Modify("Remove RigGraph Node", [&](RigGraphDefinition& def) {
            auto& list = backward ? def.BackwardNodes : def.Nodes;
            auto it = std::find_if(list.begin(), list.end(),
                                   [&](const RigGraphNodeDefinition& n) { return n.Id == nodeId; });
            if (it == list.end()) {
                if (outError) *outError = "Node not found: " + nodeId;
                return false;
            }
            list.erase(it);
            for (auto& n : list) {
                n.InputNodeIds.erase(std::remove(n.InputNodeIds.begin(), n.InputNodeIds.end(), nodeId),
                                     n.InputNodeIds.end());
            }
            return true;
        }, outError);
        if (ok) {
            m_SelectedRigNodeIdx = -1;
            CompilePreviewRigGraph();
        }
        return ok;
    }

    bool ControlRigStudioPanel::ConnectRigGraphNodes(const std::string& fromNodeId,
                                                     const std::string& toNodeId,
                                                     bool backward,
                                                     std::string* outError) {
        return m_Document.Modify("Connect RigGraph Nodes", [&](RigGraphDefinition& def) {
            auto& list = backward ? def.BackwardNodes : def.Nodes;
            auto fromIt = std::find_if(list.begin(), list.end(),
                                       [&](const RigGraphNodeDefinition& n) { return n.Id == fromNodeId; });
            auto toIt = std::find_if(list.begin(), list.end(),
                                     [&](const RigGraphNodeDefinition& n) { return n.Id == toNodeId; });
            if (fromIt == list.end() || toIt == list.end()) {
                if (outError) *outError = "Missing source or target node.";
                return false;
            }
            if (WouldCreateCycleCR(list, fromNodeId, toNodeId)) {
                if (outError) *outError = "Connection rejected: would create a cycle in RigGraph.";
                return false;
            }
            if (std::find(toIt->InputNodeIds.begin(), toIt->InputNodeIds.end(), fromNodeId) == toIt->InputNodeIds.end()) {
                toIt->InputNodeIds.push_back(fromNodeId);
            }
            return true;
        }, outError);
    }

    bool ControlRigStudioPanel::DisconnectRigGraphInput(const std::string& toNodeId,
                                                        const std::string& fromNodeId,
                                                        bool backward) {
        return m_Document.Modify("Disconnect RigGraph Wire", [&](RigGraphDefinition& def) {
            auto& list = backward ? def.BackwardNodes : def.Nodes;
            auto toIt = std::find_if(list.begin(), list.end(),
                                     [&](const RigGraphNodeDefinition& n) { return n.Id == toNodeId; });
            if (toIt == list.end()) return false;
            const size_t before = toIt->InputNodeIds.size();
            toIt->InputNodeIds.erase(std::remove(toIt->InputNodeIds.begin(), toIt->InputNodeIds.end(), fromNodeId),
                                     toIt->InputNodeIds.end());
            return toIt->InputNodeIds.size() != before;
        });
    }

    NodeCanvasModel ControlRigStudioPanel::BuildRigGraphCanvasModel() const {
        NodeCanvasModel model;
        model.OpenCreateMenuOnWireDrop = true;
        const auto& def = m_Document.GetDefinition();
        const bool isBw = (m_ActiveRigSolveTab == 1);
        const auto& list = isBw ? def.BackwardNodes : def.Nodes;

        for (uint8_t i = 0; i <= static_cast<uint8_t>(RigGraphOpCode::ReadSceneEntity); ++i) {
            const RigOpMetaCR meta = GetRigOpMetaCR(static_cast<RigGraphOpCode>(i));
            model.Catalog.push_back({ meta.Name, meta.Name, meta.Category, meta.Name, std::nullopt });
        }

        std::unordered_map<std::string, uint64_t> idToCanvasId;
        idToCanvasId.reserve(list.size());
        size_t visibleOrd = 0u;
        for (size_t i = 0; i < list.size(); ++i) {
            const auto& n = list[i];
            if (!isBw && !NodeMatchesModuleFilterCR(n, m_ActiveGraphModuleFilter)) continue;
            const uint64_t cid = static_cast<uint64_t>(i + 1u);
            idToCanvasId.emplace(n.Id, cid);
            const RigOpMetaCR meta = GetRigOpMetaCR(n.OpCode);

            NodeCanvasNode cn;
            cn.ID = cid;
            cn.Title = meta.Name;
            cn.Subtitle = !n.ControlName.empty() ? n.ControlName
                        : (!n.TargetName.empty() ? n.TargetName
                        : (!n.PrimaryBone.empty() ? n.PrimaryBone : n.Id));
            if (m_ActiveGraphModuleFilter != 0 || (n.EditorPos.x == 0.0f && n.EditorPos.y == 0.0f && list.size() > 1u)) {
                cn.Position = { 40.0f + static_cast<float>(visibleOrd % 5u) * 230.0f,
                                40.0f + static_cast<float>(visibleOrd / 5u) * 140.0f };
            } else {
                cn.Position = { n.EditorPos.x, n.EditorPos.y };
            }
            ++visibleOrd;
            cn.HeaderColor = meta.HeaderColor;
            cn.Selected = (static_cast<int>(i) == m_SelectedRigNodeIdx);
            if (!m_CompileError.empty() &&
                (m_CompileError.find("'" + n.Id + "'") != std::string::npos || n.Id == m_ErrorNodeId)) {
                cn.HasError = true;
                cn.DiagnosticText = m_CompileError;
            }

            for (size_t p = 0; p < meta.InPins.size(); ++p) {
                NodeCanvasPin pin;
                pin.Name = meta.InPins[p].first;
                pin.TypeTag = meta.InPins[p].second;
                pin.Color = RigPinColorCR(pin.TypeTag);
                pin.Connected = (p < n.InputNodeIds.size());
                cn.Inputs.push_back(std::move(pin));
            }
            NodeCanvasPin outPin;
            outPin.Name = meta.OutPin;
            outPin.TypeTag = meta.OutType;
            outPin.Color = RigPinColorCR(outPin.TypeTag);
            cn.Outputs.push_back(std::move(outPin));
            model.Nodes.push_back(std::move(cn));
        }

        uint64_t nextWireId = 1u;
        for (size_t i = 0; i < list.size(); ++i) {
            const auto& n = list[i];
            const uint64_t toCid = static_cast<uint64_t>(i + 1u);
            if (!idToCanvasId.count(n.Id)) continue;
            const RigOpMetaCR dstMeta = GetRigOpMetaCR(n.OpCode);
            for (size_t p = 0; p < n.InputNodeIds.size(); ++p) {
                auto srcIt = idToCanvasId.find(n.InputNodeIds[p]);
                if (srcIt == idToCanvasId.end()) continue;
                const size_t srcIdx = static_cast<size_t>(srcIt->second - 1u);
                const RigOpMetaCR srcMeta = GetRigOpMetaCR(list[srcIdx].OpCode);

                NodeCanvasWire w;
                w.WireID = nextWireId++;
                w.FromNodeID = srcIt->second;
                w.FromPin = srcMeta.OutPin;
                w.ToNodeID = toCid;
                w.ToPin = (p < dstMeta.InPins.size()) ? dstMeta.InPins[p].first
                        : (dstMeta.InPins.empty() ? "In" : dstMeta.InPins.back().first);
                w.Color = RigPinColorCR(srcMeta.OutType);
                model.Wires.push_back(std::move(w));
            }
        }
        return model;
    }

    void ControlRigStudioPanel::RenderGraphCanvasPane(float width, float height) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##CRGraphCanvasPane", ImVec2(width, height), false);

        ImGui::SetCursorPos(ImVec2(8.0f, 4.0f));
        if (EditorWidgets::SegmentedTextButton("##CRSolveFwd", nullptr, "Forward", m_ActiveRigSolveTab == 0,
                                               "Edit ForwardSolve graph (Control -> Bone)", 74.0f)) {
            m_ActiveRigSolveTab = 0;
            m_SelectedRigNodeIdx = -1;
        }
        ImGui::SameLine(0.0f, 3.0f);
        if (EditorWidgets::SegmentedTextButton("##CRSolveBwd", nullptr, "Backward", m_ActiveRigSolveTab == 1,
                                               "Edit BackwardSolve graph (Bone -> Control)", 78.0f)) {
            m_ActiveRigSolveTab = 1;
            m_SelectedRigNodeIdx = -1;
        }

        const bool isBw = (m_ActiveRigSolveTab == 1);
        const auto& activeList = isBw ? m_Document.GetDefinition().BackwardNodes
                                      : m_Document.GetDefinition().Nodes;
        const size_t opCount = activeList.size();
        const ImVec4 budgetCol = (opCount > 512) ? EditorTheme::WarningAmber : EditorTheme::PlayGreen;
        char opBuf[40];
        std::snprintf(opBuf, sizeof(opBuf), "%zu/%u", opCount, kRigGraphHardOpLimit);
        ImGui::SameLine(0.0f, 8.0f);
        DrawStudioMetricPill("Ops", opBuf, &budgetCol);

        if (!isBw) {
            static const char* kModLabels[] = { "All", "Root", "Turret", "Legs", "FK", "Pistons", "Jiggle", "World" };
            ImGui::SameLine(0.0f, 10.0f);
            for (int mi = 0; mi < 8; ++mi) {
                if (mi > 0) ImGui::SameLine(0.0f, 2.0f);
                char btnId[24];
                std::snprintf(btnId, sizeof(btnId), "%s##CRMod%d", kModLabels[mi], mi);
                if (EditorWidgets::SegmentedTextButton(btnId, nullptr, kModLabels[mi],
                        m_ActiveGraphModuleFilter == mi, "Filter RigGraph Execution Stack module", 50.0f)) {
                    m_ActiveGraphModuleFilter = mi;
                    m_RigGraphCanvas.FrameAll(BuildRigGraphCanvasModel());
                }
            }
        }

        ImGui::SameLine(0.0f, 10.0f);
        if (ImGui::SmallButton("Frame##CRG")) {
            m_RigGraphCanvas.FrameAll(BuildRigGraphCanvasModel());
        }
        ImGui::SameLine(0.0f, 4.0f);
        if (EditorWidgets::AccentButton("Compile##CRG", EditorTheme::AccentPrimary, ImVec2(74.0f, 22.0f))) {
            std::string err;
            if (!CompilePreviewRigGraph(&err)) {
                m_StatusMessage = err;
                m_StatusIsError = true;
            } else {
                UpdatePreviewPose();
                m_StatusMessage = "RigGraph compiled (" + std::to_string(m_CompiledRigGraph->Ops.size()) +
                                  " fwd / " + std::to_string(m_CompiledRigGraph->BackwardOps.size()) + " bwd ops)";
                m_StatusIsError = false;
            }
        }

        const NodeCanvasModel model = BuildRigGraphCanvasModel();
        NodeCanvasCallbacks cb;
        cb.OnBeginMove = [this]() { m_Document.BeginTransaction(); };
        cb.OnMoveNodes = [this, isBw](const std::vector<std::pair<uint64_t, std::array<float, 2>>>& moves) {
            auto* cand = m_Document.GetTransactionCandidate();
            if (!cand) return;
            auto& list = isBw ? cand->BackwardNodes : cand->Nodes;
            for (const auto& [cid, pos] : moves) {
                if (cid >= 1u && static_cast<size_t>(cid - 1u) < list.size()) {
                    list[static_cast<size_t>(cid - 1u)].EditorPos = glm::vec2(pos[0], pos[1]);
                }
            }
        };
        cb.OnEndMove = [this](bool cancelled) {
            if (cancelled) m_Document.CancelTransaction();
            else m_Document.CommitTransaction("Move RigGraph Nodes");
        };
        cb.OnSelectionChanged = [this](const std::vector<uint64_t>& ids) {
            if (!ids.empty() && ids.front() >= 1u) {
                m_SelectedRigNodeIdx = static_cast<int>(ids.front() - 1u);
                m_SelectedRigControlName.clear();
                m_SelectedRigNullName.clear();
            }
        };
        cb.OnDeleteSelected = [this, isBw](const std::vector<uint64_t>& ids) {
            std::vector<std::string> removeIds;
            const auto& list = isBw ? m_Document.GetDefinition().BackwardNodes
                                    : m_Document.GetDefinition().Nodes;
            for (uint64_t cid : ids) {
                if (cid >= 1u && static_cast<size_t>(cid - 1u) < list.size()) {
                    removeIds.push_back(list[static_cast<size_t>(cid - 1u)].Id);
                }
            }
            for (const auto& rid : removeIds) RemoveRigGraphNode(rid, isBw);
        };
        cb.CanConnect = [this, isBw](uint64_t fromCid, std::string_view, uint64_t toCid, std::string_view, std::string* reason) {
            const auto& list = isBw ? m_Document.GetDefinition().BackwardNodes
                                    : m_Document.GetDefinition().Nodes;
            if (fromCid < 1u || toCid < 1u || fromCid > list.size() || toCid > list.size()) return false;
            if (WouldCreateCycleCR(list, list[static_cast<size_t>(fromCid - 1u)].Id, list[static_cast<size_t>(toCid - 1u)].Id)) {
                if (reason) *reason = "Would create a cycle";
                return false;
            }
            return true;
        };
        cb.OnConnect = [this, isBw](uint64_t fromCid, std::string_view, uint64_t toCid, std::string_view, std::string* reason) {
            const auto& list = isBw ? m_Document.GetDefinition().BackwardNodes
                                    : m_Document.GetDefinition().Nodes;
            if (fromCid < 1u || toCid < 1u || fromCid > list.size() || toCid > list.size()) return false;
            return ConnectRigGraphNodes(list[static_cast<size_t>(fromCid - 1u)].Id,
                                        list[static_cast<size_t>(toCid - 1u)].Id, isBw, reason);
        };
        cb.OnDisconnectWire = [this, isBw](const NodeCanvasWire& wire) {
            const auto& list = isBw ? m_Document.GetDefinition().BackwardNodes
                                    : m_Document.GetDefinition().Nodes;
            if (wire.FromNodeID < 1u || wire.ToNodeID < 1u ||
                wire.FromNodeID > list.size() || wire.ToNodeID > list.size()) return false;
            return DisconnectRigGraphInput(list[static_cast<size_t>(wire.ToNodeID - 1u)].Id,
                                           list[static_cast<size_t>(wire.FromNodeID - 1u)].Id, isBw);
        };
        cb.OnCreateNode = [this, isBw](const NodeCanvasCreateEntry& entry,
                                       std::array<float, 2> graphPos,
                                       std::optional<NodeCanvasPendingLink> pending) -> uint64_t {
            RigGraphOpCode op = RigGraphOpCode::MathScalar;
            RigOpNameFromTypeIdCR(entry.TypeID, op);
            RigGraphNodeDefinition n;
            n.OpCode = op;
            n.EditorPos = glm::vec2(graphPos[0], graphPos[1]);
            if (m_Skeleton && m_Skeleton->GetBoneCount() > 0) {
                n.PrimaryBone = m_SelectedBoneName.empty() ? m_Skeleton->GetBones().front().Name : m_SelectedBoneName;
            }
            if (!m_SelectedRigControlName.empty() &&
                (op == RigGraphOpCode::GetControl || op == RigGraphOpCode::SetControl)) {
                n.ControlName = m_SelectedRigControlName;
            }
            uint64_t createdCid = 0u;
            const bool ok = m_Document.Modify("Create RigGraph Node", [&](RigGraphDefinition& def) {
                auto& list = isBw ? def.BackwardNodes : def.Nodes;
                n.Id = (isBw ? "bw_node_" : "rig_node_") + std::to_string(list.size() + 1u);
                int suffix = 1;
                while (std::any_of(list.begin(), list.end(), [&](const RigGraphNodeDefinition& ex) { return ex.Id == n.Id; })) {
                    n.Id = (isBw ? "bw_node_" : "rig_node_") + std::to_string(list.size() + 1u + (++suffix));
                }
                if (pending && pending->SourceIsOutput && pending->SourceNodeID >= 1u &&
                    static_cast<size_t>(pending->SourceNodeID - 1u) < list.size()) {
                    n.InputNodeIds.push_back(list[static_cast<size_t>(pending->SourceNodeID - 1u)].Id);
                }
                list.push_back(n);
                createdCid = static_cast<uint64_t>(list.size());
                return true;
            });
            if (ok && createdCid >= 1u) {
                m_SelectedRigNodeIdx = static_cast<int>(createdCid - 1u);
            }
            return createdCid;
        };

        ImGui::SetCursorPos(ImVec2(4.0f, 30.0f));
        ImGui::BeginChild("##CRGraphCanvasHost", ImVec2(std::max(40.0f, width - 8.0f), std::max(40.0f, height - 34.0f)), false);
        m_RigGraphCanvas.Draw("##CRGraphNodeCanvas", model, cb);
        ImGui::EndChild();

        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

} // namespace Kite
