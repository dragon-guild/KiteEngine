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

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    const char* RigOpLabelCR(RigGraphOpCode op) noexcept {
        switch (op) {
            case RigGraphOpCode::GetBoneLocal: return "GetBoneLocal";
            case RigGraphOpCode::GetBoneModel: return "GetBoneModel";
            case RigGraphOpCode::SetBoneLocal: return "SetBoneLocal";
            case RigGraphOpCode::SetBoneModel: return "SetBoneModel";
            case RigGraphOpCode::PropagateChildrenFK: return "PropagateChildrenFK";
            case RigGraphOpCode::AimConstraint: return "AimConstraint";
            case RigGraphOpCode::ParentConstraint: return "ParentConstraint";
            case RigGraphOpCode::TwistDistribute: return "TwistDistribute";
            case RigGraphOpCode::CorrectivePoseDriver: return "CorrectivePoseDriver";
            case RigGraphOpCode::TwoBoneIK: return "TwoBoneIK";
            case RigGraphOpCode::FABRIK: return "FABRIK";
            case RigGraphOpCode::FBIKPelvisConstraint: return "FBIKPelvisConstraint";
            case RigGraphOpCode::SpringStep: return "SpringStep";
            case RigGraphOpCode::MathScalar: return "MathScalar";
            case RigGraphOpCode::MathVec3: return "MathVec3";
            case RigGraphOpCode::MathQuat: return "MathQuat";
            case RigGraphOpCode::Clamp: return "Clamp";
            case RigGraphOpCode::Remap: return "Remap";
            case RigGraphOpCode::CurveEval: return "CurveEval";
            case RigGraphOpCode::WriteCurve: return "WriteCurve";
            case RigGraphOpCode::GetControl: return "GetControl";
            case RigGraphOpCode::SetControl: return "SetControl";
            case RigGraphOpCode::SpaceSwitch: return "SpaceSwitch";
            case RigGraphOpCode::TransformMul: return "TransformMul";
            case RigGraphOpCode::TransformInverse: return "TransformInverse";
            case RigGraphOpCode::FullBodyIK: return "FullBodyIK";
            case RigGraphOpCode::ComposeTransform: return "ComposeTransform";
            case RigGraphOpCode::DecomposeTransform: return "DecomposeTransform";
            case RigGraphOpCode::MakeVec3: return "MakeVec3";
            case RigGraphOpCode::BreakVec3: return "BreakVec3";
            case RigGraphOpCode::HingeConstraint: return "HingeConstraint";
        }
        return "MathScalar";
    }

    const char* MathSubOpLabelCR(RigMathSubOp op) noexcept {
        switch (op) {
            case RigMathSubOp::Add: return "Add";
            case RigMathSubOp::Sub: return "Sub";
            case RigMathSubOp::Mul: return "Mul";
            case RigMathSubOp::Div: return "Div";
            case RigMathSubOp::Min: return "Min";
            case RigMathSubOp::Max: return "Max";
            case RigMathSubOp::Abs: return "Abs";
            case RigMathSubOp::Sin: return "Sin";
            case RigMathSubOp::Cos: return "Cos";
            case RigMathSubOp::Sqrt: return "Sqrt";
            case RigMathSubOp::Lerp: return "Lerp";
            case RigMathSubOp::Normalize: return "Normalize";
            case RigMathSubOp::Dot: return "Dot";
            case RigMathSubOp::Cross: return "Cross";
            case RigMathSubOp::Slerp: return "Slerp";
            case RigMathSubOp::Inverse: return "Inverse";
            case RigMathSubOp::FromAxisAngle: return "FromAxisAngle";
            case RigMathSubOp::Atan2: return "Atan2";
            case RigMathSubOp::Length: return "Length";
            case RigMathSubOp::ProjectOnPlane: return "ProjectOnPlane";
            case RigMathSubOp::ToEulerDeg: return "ToEulerDeg";
            case RigMathSubOp::FromEulerDeg: return "FromEulerDeg";
            case RigMathSubOp::ExtractAxisAngle: return "ExtractAxisAngle";
        }
        return "Add";
    }

    bool DrawBoneComboCR(const char* id, std::string& ioName, const Skeleton* skel) {
        bool changed = false;
        const char* preview = ioName.empty() ? "<none>" : ioName.c_str();
        if (ImGui::BeginCombo(id, preview)) {
            if (ImGui::Selectable("<none>", ioName.empty())) {
                ioName.clear();
                changed = true;
            }
            if (skel) {
                for (const auto& b : skel->GetBones()) {
                    if (ImGui::Selectable(b.Name.c_str(), ioName == b.Name)) {
                        ioName = b.Name;
                        changed = true;
                    }
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    bool DrawControlComboCR(const char* id, std::string& ioName, const RigGraphDefinition& def) {
        bool changed = false;
        const char* preview = ioName.empty() ? "<none>" : ioName.c_str();
        if (ImGui::BeginCombo(id, preview)) {
            if (ImGui::Selectable("<none>", ioName.empty())) {
                ioName.clear();
                changed = true;
            }
            for (const auto& c : def.Controls) {
                if (ImGui::Selectable(c.Name.c_str(), ioName == c.Name)) {
                    ioName = c.Name;
                    changed = true;
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    bool DrawSpaceComboCR(const char* id, std::string& ioName, const RigGraphDefinition& def, const Skeleton* skel) {
        bool changed = false;
        const char* preview = ioName.empty() ? "<RigModel>" : ioName.c_str();
        if (ImGui::BeginCombo(id, preview)) {
            if (ImGui::Selectable("<RigModel>", ioName.empty())) {
                ioName.clear();
                changed = true;
            }
            for (const auto& n : def.Nulls) {
                if (ImGui::Selectable((n.Name + " (Null)").c_str(), ioName == n.Name)) {
                    ioName = n.Name;
                    changed = true;
                }
            }
            if (skel) {
                for (const auto& b : skel->GetBones()) {
                    if (ImGui::Selectable((b.Name + " (Bone)").c_str(), ioName == b.Name)) {
                        ioName = b.Name;
                        changed = true;
                    }
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    bool DrawEulerQuatRowCR(const char* label, const char* id, glm::quat& ioQuat) {
        glm::vec3 euler = glm::degrees(glm::eulerAngles(glm::normalize(ioQuat)));
        EditorWidgets::PropertyRow(label);
        if (ImGui::DragFloat3(id, &euler.x, 0.5f, -180.0f, 180.0f, "%.1f")) {
            ioQuat = glm::normalize(glm::quat(glm::radians(euler)));
            return true;
        }
        return false;
    }

} // namespace

    void ControlRigStudioPanel::RenderInspectorPane(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 30.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##CRInspectorPane", ImVec2(width, height), false);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(dl, panePos, ImVec2(panePos.x + width, panePos.y + height), kHeaderH);

        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();
        dl->AddText(boldFont, fontSize, ImVec2(panePos.x + 10.0f, panePos.y + (kHeaderH - fontSize) * 0.5f),
                    EditorTheme::ToU32(EditorTheme::TextPrimary), "Rig Inspector");

        ImGui::SetCursorPos(ImVec2(8.0f, kHeaderH + 6.0f));
        ImGui::BeginChild("##CRInspScroll", ImVec2(std::max(40.0f, width - 16.0f), std::max(40.0f, height - kHeaderH - 12.0f)), false);

        if (EditorWidgets::BeginComponentCardSvg("CRPoseToolsCard", "Pose Tools & Presets", EditorIconId::Settings, true)) {
            if (ImGui::SmallButton("Copy")) CopyRigControlPose();
            ImGui::SameLine(0.0f, 3.0f);
            if (ImGui::SmallButton("Paste")) PasteRigControlPose();
            ImGui::SameLine(0.0f, 3.0f);
            ImGui::BeginDisabled(!CanUndoRigControlPose());
            if (ImGui::SmallButton("Undo")) UndoRigControlPose();
            ImGui::EndDisabled();
            ImGui::SameLine(0.0f, 3.0f);
            ImGui::BeginDisabled(!CanRedoRigControlPose());
            if (ImGui::SmallButton("Redo")) RedoRigControlPose();
            ImGui::EndDisabled();

            char pBuf[64]{};
            std::snprintf(pBuf, sizeof(pBuf), "%s", m_PosePresetNameBuf.c_str());
            ImGui::SetNextItemWidth(std::max(60.0f, width - 105.0f));
            if (ImGui::InputText("##CRPresetName", pBuf, sizeof(pBuf))) m_PosePresetNameBuf = pBuf;
            ImGui::SameLine(0.0f, 3.0f);
            if (ImGui::SmallButton("Save##CRP")) SaveRigPosePreset(m_PosePresetNameBuf);
            for (const auto& pr : m_Document.GetDefinition().PosePresets) {
                ImGui::PushID(pr.Name.c_str());
                if (ImGui::SmallButton(pr.Name.c_str())) ApplyRigPosePreset(pr.Name);
                ImGui::SameLine(0.0f, 3.0f);
                ImGui::PopID();
            }
            ImGui::NewLine();
            EditorWidgets::EndComponentCard();
        }

        if (!m_CompileError.empty()) {
            EditorWidgets::DrawValidationBadge("##CRGraphErr", EditorWidgets::ValidationSeverity::Error, m_CompileError.c_str());
            ImGui::Spacing();
        }

        auto& def = m_Document.GetMutableDefinition();
        const bool isBw = (m_ActiveRigSolveTab == 1);
        auto& nodeList = isBw ? def.BackwardNodes : def.Nodes;

        if (!m_SelectedRigControlName.empty()) {
            auto it = std::find_if(def.Controls.begin(), def.Controls.end(),
                                   [&](const RigControlDefinition& c) { return c.Name == m_SelectedRigControlName; });
            if (it != def.Controls.end() &&
                EditorWidgets::BeginComponentCardSvg("CRCtrlInspCard", it->Name.c_str(), EditorIconId::Joint, true)) {
                bool dirty = false;
                if (EditorWidgets::BeginPropertyGrid("##CRCtrlGrid", 0.40f)) {
                    static const char* kValTypes[] = { "Transform", "Position", "Rotation", "Float", "Bool" };
                    int vt = static_cast<int>(it->ValueType);
                    EditorWidgets::PropertyRow("Value Type");
                    if (ImGui::Combo("##CRCtrlVT", &vt, kValTypes, 5)) { it->ValueType = static_cast<RigControlValueType>(vt); dirty = true; }

                    static const char* kSpaces[] = { "RigModel", "ParentBone", "ParentControl", "NullAnchor" };
                    int sp = static_cast<int>(it->ParentSpace);
                    EditorWidgets::PropertyRow("Parent Space");
                    if (ImGui::Combo("##CRCtrlSP", &sp, kSpaces, 4)) { it->ParentSpace = static_cast<RigSpaceType>(sp); dirty = true; }

                    if (it->ParentSpace == RigSpaceType::ParentBone) {
                        EditorWidgets::PropertyRow("Parent Bone");
                        dirty |= DrawBoneComboCR("##CRCtrlPB", it->ParentName, m_Skeleton.get());
                    } else if (it->ParentSpace == RigSpaceType::ParentControl) {
                        EditorWidgets::PropertyRow("Parent Ctrl");
                        dirty |= DrawControlComboCR("##CRCtrlPC", it->ParentName, def);
                    } else if (it->ParentSpace == RigSpaceType::NullAnchor) {
                        EditorWidgets::PropertyRow("Null Anchor");
                        dirty |= DrawSpaceComboCR("##CRCtrlPN", it->ParentName, def, m_Skeleton.get());
                    }

                    static const char* kShapes[] = { "Circle", "Box", "Sphere", "Diamond", "Arrow" };
                    int sh = static_cast<int>(it->Shape);
                    EditorWidgets::PropertyRow("Shape");
                    if (ImGui::Combo("##CRCtrlSh", &sh, kShapes, 5)) { it->Shape = static_cast<RigControlShape>(sh); dirty = true; }
                    EditorWidgets::PropertyRow("Shape Scale");
                    dirty |= ImGui::DragFloat("##CRCtrlScale", &it->ShapeScale, 0.01f, 0.01f, 5.0f, "%.2f");
                    EditorWidgets::PropertyRow("Shape Color");
                    dirty |= ImGui::ColorEdit4("##CRCtrlCol", &it->ShapeColor.x, ImGuiColorEditFlags_NoInputs);
                    EditorWidgets::PropertyRow("Visible");
                    dirty |= ImGui::Checkbox("##CRCtrlVis", &it->Visible);

                    EditorWidgets::PropertyRow("Offset Pos");
                    dirty |= ImGui::DragFloat3("##CRCtrlOffP", &it->OffsetTransform.Translation.x, 0.01f);
                    dirty |= DrawEulerQuatRowCR("Offset Rot", "##CRCtrlOffR", it->OffsetTransform.Rotation);

                    EditorWidgets::PropertyRow("Clamp Pos");
                    dirty |= ImGui::Checkbox("##CRCtrlLimT", &it->Limits.ClampTranslation);
                    if (it->Limits.ClampTranslation) {
                        EditorWidgets::PropertyRow("Min Pos");
                        dirty |= ImGui::DragFloat3("##CRCtrlMinT", &it->Limits.MinTranslation.x, 0.02f);
                        EditorWidgets::PropertyRow("Max Pos");
                        dirty |= ImGui::DragFloat3("##CRCtrlMaxT", &it->Limits.MaxTranslation.x, 0.02f);
                    }
                    EditorWidgets::PropertyRow("Clamp Rot");
                    dirty |= ImGui::Checkbox("##CRCtrlLimR", &it->Limits.ClampRotationEulerDeg);
                    if (it->Limits.ClampRotationEulerDeg) {
                        EditorWidgets::PropertyRow("Min Deg");
                        dirty |= ImGui::DragFloat3("##CRCtrlMinR", &it->Limits.MinRotationDeg.x, 1.0f, -180.0f, 180.0f);
                        EditorWidgets::PropertyRow("Max Deg");
                        dirty |= ImGui::DragFloat3("##CRCtrlMaxR", &it->Limits.MaxRotationDeg.x, 1.0f, -180.0f, 180.0f);
                    }
                    EditorWidgets::PropertyRow("Clamp Scalar");
                    dirty |= ImGui::Checkbox("##CRCtrlLimF", &it->Limits.ClampScalar);
                    if (it->Limits.ClampScalar) {
                        EditorWidgets::PropertyRow("Min / Max");
                        dirty |= ImGui::DragFloat2("##CRCtrlMinMaxF", &it->Limits.MinScalar, 0.02f);
                    }
                    EditorWidgets::EndPropertyGrid();
                }
                if (dirty) {
                    m_Document.MarkDirty();
                    CompilePreviewRigGraph();
                    UpdatePreviewPose();
                }

                if (m_CompiledRigGraph && ImGui::CollapsingHeader("Live Test Value", ImGuiTreeNodeFlags_DefaultOpen)) {
                    const auto* cur = m_ControlState.GetValue(*m_CompiledRigGraph, it->Name);
                    BoneTransform liveXf = cur ? cur->Transform : it->DefaultTransform;
                    float liveF = cur ? cur->Scalar : it->DefaultScalar;
                    bool liveB = cur ? cur->BoolValue : it->DefaultBool;
                    bool changed = false;
                    if (it->ValueType == RigControlValueType::Float) {
                        changed |= ImGui::DragFloat("Scalar##CRLiveF", &liveF, 0.01f);
                        if (changed) m_ControlState.SetScalar(*m_CompiledRigGraph, it->Name, liveF, true);
                    } else if (it->ValueType == RigControlValueType::Bool) {
                        changed |= ImGui::Checkbox("Bool##CRLiveB", &liveB);
                        if (changed) m_ControlState.SetBool(*m_CompiledRigGraph, it->Name, liveB);
                    } else {
                        changed |= ImGui::DragFloat3("Pos##CRLiveP", &liveXf.Translation.x, 0.01f);
                        glm::vec3 euler = glm::degrees(glm::eulerAngles(glm::normalize(liveXf.Rotation)));
                        if (ImGui::DragFloat3("Rot##CRLiveR", &euler.x, 0.5f)) {
                            liveXf.Rotation = glm::normalize(glm::quat(glm::radians(euler)));
                            changed = true;
                        }
                        if (changed) m_ControlState.SetTransform(*m_CompiledRigGraph, it->Name, liveXf, true);
                    }
                    if (changed) UpdatePreviewPose();
                }
                EditorWidgets::EndComponentCard();
            }
        } else if (!m_SelectedRigNullName.empty()) {
            auto it = std::find_if(def.Nulls.begin(), def.Nulls.end(),
                                   [&](const RigNullDefinition& n) { return n.Name == m_SelectedRigNullName; });
            if (it != def.Nulls.end() &&
                EditorWidgets::BeginComponentCardSvg("CRNullInspCard", it->Name.c_str(), EditorIconId::Settings, true)) {
                bool dirty = false;
                if (EditorWidgets::BeginPropertyGrid("##CRNullGrid", 0.38f)) {
                    EditorWidgets::PropertyRow("Parent Bone");
                    dirty |= DrawBoneComboCR("##CRNullPB", it->ParentBone, m_Skeleton.get());
                    EditorWidgets::PropertyRow("Offset Pos");
                    dirty |= ImGui::DragFloat3("##CRNullOffP", &it->OffsetTransform.Translation.x, 0.01f);
                    dirty |= DrawEulerQuatRowCR("Offset Rot", "##CRNullOffR", it->OffsetTransform.Rotation);
                    EditorWidgets::EndPropertyGrid();
                }
                if (dirty) {
                    m_Document.MarkDirty();
                    CompilePreviewRigGraph();
                    UpdatePreviewPose();
                }
                EditorWidgets::EndComponentCard();
            }
        } else if (m_SelectedRigNodeIdx >= 0 && static_cast<size_t>(m_SelectedRigNodeIdx) < nodeList.size() &&
                   EditorWidgets::BeginComponentCardSvg("CRNodePropsCard", RigOpLabelCR(nodeList[static_cast<size_t>(m_SelectedRigNodeIdx)].OpCode), EditorIconId::Settings, true)) {
            auto& sel = nodeList[static_cast<size_t>(m_SelectedRigNodeIdx)];
            bool dirty = false;
            if (EditorWidgets::BeginPropertyGrid("##CRNodePropsGrid", 0.40f)) {
                EditorWidgets::PropertyRow("Node Id");
                ImGui::TextDisabled("%s", sel.Id.c_str());

                EditorWidgets::PropertyRow("Primary Bone");
                dirty |= DrawBoneComboCR("##CRBoneA", sel.PrimaryBone, m_Skeleton.get());
                EditorWidgets::PropertyRow("Secondary Bone");
                dirty |= DrawBoneComboCR("##CRBoneB", sel.SecondaryBone, m_Skeleton.get());
                EditorWidgets::PropertyRow("End Bone");
                dirty |= DrawBoneComboCR("##CRBoneEnd", sel.EndBone, m_Skeleton.get());
                EditorWidgets::PropertyRow("Control");
                dirty |= DrawControlComboCR("##CRCtrlRef", sel.ControlName, def);
                EditorWidgets::PropertyRow("Space");
                dirty |= DrawSpaceComboCR("##CRSpaceRef", sel.SpaceName, def, m_Skeleton.get());

                if (sel.OpCode == RigGraphOpCode::MathScalar || sel.OpCode == RigGraphOpCode::MathVec3 || sel.OpCode == RigGraphOpCode::MathQuat) {
                    int mOp = static_cast<int>(sel.MathOp);
                    EditorWidgets::PropertyRow("Math Op");
                    if (ImGui::BeginCombo("##CRMathOp", MathSubOpLabelCR(sel.MathOp))) {
                        for (int i = 0; i <= static_cast<int>(RigMathSubOp::ExtractAxisAngle); ++i) {
                            if (ImGui::Selectable(MathSubOpLabelCR(static_cast<RigMathSubOp>(i)), mOp == i)) {
                                sel.MathOp = static_cast<RigMathSubOp>(i);
                                dirty = true;
                            }
                        }
                        ImGui::EndCombo();
                    }
                }

                EditorWidgets::PropertyRow("Weight");
                dirty |= EditorWidgets::CleanSliderFloat("##CRWeight", &sel.Weight, 0.0f, 1.0f, "%.2f");
                EditorWidgets::PropertyRow("Scalar A/B");
                float ab[2] = { sel.ScalarA, sel.ScalarB };
                if (ImGui::DragFloat2("##CRScAB", ab, 0.02f)) { sel.ScalarA = ab[0]; sel.ScalarB = ab[1]; dirty = true; }
                EditorWidgets::PropertyRow("Scalar C/D");
                float cd[2] = { sel.ScalarC, sel.ScalarD };
                if (ImGui::DragFloat2("##CRScCD", cd, 0.02f)) { sel.ScalarC = cd[0]; sel.ScalarD = cd[1]; dirty = true; }
                EditorWidgets::PropertyRow("Clamp Min/Max");
                float cl[2] = { sel.ClampMin, sel.ClampMax };
                if (ImGui::DragFloat2("##CRClamp", cl, 0.02f)) { sel.ClampMin = cl[0]; sel.ClampMax = cl[1]; dirty = true; }
                EditorWidgets::PropertyRow("Cone Deg");
                dirty |= ImGui::DragFloat("##CRCone", &sel.ConeAngleDegrees, 0.5f, 1.0f, 180.0f);
                EditorWidgets::PropertyRow("Stiff / Damp");
                float sd[2] = { sel.SpringStiffness, sel.SpringDamping };
                if (ImGui::DragFloat2("##CRSpring", sd, 1.0f, 0.0f, 2000.0f)) { sel.SpringStiffness = sd[0]; sel.SpringDamping = sd[1]; dirty = true; }
                EditorWidgets::PropertyRow("Iterations");
                int iters = static_cast<int>(sel.Iterations);
                if (ImGui::DragInt("##CRIters", &iters, 1, 1, 64)) { sel.Iterations = static_cast<uint32_t>(std::max(1, iters)); dirty = true; }
                EditorWidgets::PropertyRow("Vec A");
                dirty |= ImGui::DragFloat3("##CRVecA", &sel.VecA.x, 0.01f);
                EditorWidgets::PropertyRow("Vec B");
                dirty |= ImGui::DragFloat3("##CRVecB", &sel.VecB.x, 0.01f);
                EditorWidgets::PropertyRow("Vec C");
                dirty |= ImGui::DragFloat3("##CRVecC", &sel.VecC.x, 0.01f);
                dirty |= DrawEulerQuatRowCR("Quat A", "##CRQuatA", sel.QuatA);
                dirty |= DrawEulerQuatRowCR("Quat B", "##CRQuatB", sel.QuatB);

                char tgtBuf[128]{};
                std::snprintf(tgtBuf, sizeof(tgtBuf), "%s", sel.TargetName.c_str());
                EditorWidgets::PropertyRow("Target / Curve");
                if (ImGui::InputText("##CRTarget", tgtBuf, sizeof(tgtBuf))) { sel.TargetName = tgtBuf; dirty = true; }
                EditorWidgets::PropertyRow("Allow Missing");
                dirty |= ImGui::Checkbox("##CRAllowMiss", &sel.AllowMissingOptional);
                EditorWidgets::EndPropertyGrid();
            }

            if (ImGui::CollapsingHeader("Chain Bones")) {
                if (ImGui::SmallButton(KITE_ICON_PLUS " Add Chain Bone##CR") && m_Skeleton && m_Skeleton->GetBoneCount() > 0) {
                    sel.ChainBones.push_back(m_SelectedBoneName.empty() ? m_Skeleton->GetBones().front().Name : m_SelectedBoneName);
                    dirty = true;
                }
                for (size_t i = 0; i < sel.ChainBones.size(); ++i) {
                    ImGui::PushID(static_cast<int>(i));
                    dirty |= DrawBoneComboCR("##CRCB", sel.ChainBones[i], m_Skeleton.get());
                    ImGui::SameLine();
                    if (ImGui::SmallButton("X")) {
                        sel.ChainBones.erase(sel.ChainBones.begin() + static_cast<ptrdiff_t>(i));
                        dirty = true;
                        ImGui::PopID();
                        break;
                    }
                    ImGui::PopID();
                }
            }
            if (dirty) m_Document.MarkDirty();
            EditorWidgets::EndComponentCard();
        } else {
            EditorWidgets::DrawEmptyState(EditorIconId::Joint, "Nothing Selected",
                "Select a Control, Null Space, or RigGraph node to inspect and edit its properties.");
        }

        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

} // namespace Kite
