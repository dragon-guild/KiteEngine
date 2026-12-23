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

#include <cctype>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    std::string ToLowerCopyCR(std::string_view s) {
        std::string out(s);
        std::transform(out.begin(), out.end(), out.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    }

    std::string ComputeMirroredNameCR(const std::string& name) {
        static const std::pair<std::string_view, std::string_view> kPairs[] = {
            { "_L", "_R" }, { "_R", "_L" },
            { "_l", "_r" }, { "_r", "_l" },
            { ".L", ".R" }, { ".R", ".L" },
            { "Left", "Right" }, { "Right", "Left" },
            { "left", "right" }, { "right", "left" }
        };
        for (const auto& [from, to] : kPairs) {
            const size_t pos = name.rfind(from);
            if (pos != std::string::npos) {
                std::string out = name;
                out.replace(pos, from.size(), to);
                return out;
            }
        }
        if (name.ends_with("L")) return name.substr(0, name.size() - 1) + "R";
        if (name.ends_with("R")) return name.substr(0, name.size() - 1) + "L";
        return name + "_Mirror";
    }

    BoneTransform MirrorTransformXCR(const BoneTransform& xf) noexcept {
        BoneTransform out = xf;
        out.Translation.x = -out.Translation.x;
        out.Rotation = glm::normalize(glm::quat(xf.Rotation.w, xf.Rotation.x, -xf.Rotation.y, -xf.Rotation.z));
        return out;
    }

    BoneTransform DecomposeTRSLocallyCR(const glm::mat4& m) noexcept {
        BoneTransform out;
        out.Translation = glm::vec3(m[3]);
        const glm::vec3 sx = glm::vec3(m[0]);
        const glm::vec3 sy = glm::vec3(m[1]);
        const glm::vec3 sz = glm::vec3(m[2]);
        out.Scale = glm::vec3(glm::length(sx), glm::length(sy), glm::length(sz));
        glm::mat3 rot(1.0f);
        if (out.Scale.x > 1e-6f) rot[0] = sx / out.Scale.x;
        if (out.Scale.y > 1e-6f) rot[1] = sy / out.Scale.y;
        if (out.Scale.z > 1e-6f) rot[2] = sz / out.Scale.z;
        out.Rotation = glm::normalize(glm::quat_cast(rot));
        return out;
    }

    const char* ControlValueTypeBadgeCR(RigControlValueType t) noexcept {
        switch (t) {
            case RigControlValueType::Transform: return "XF";
            case RigControlValueType::Position:  return "POS";
            case RigControlValueType::Rotation:  return "ROT";
            case RigControlValueType::Float:     return "F";
            case RigControlValueType::Bool:      return "B";
        }
        return "XF";
    }

    std::string MakeUniqueControlName(const RigGraphDefinition& def, const std::string& base) {
        std::string name = base;
        int suffix = 1;
        while (std::any_of(def.Controls.begin(), def.Controls.end(),
                           [&](const RigControlDefinition& c) { return c.Name == name; })) {
            name = base + "_" + std::to_string(++suffix);
        }
        return name;
    }

    std::string MakeUniqueNodeId(const std::vector<RigGraphNodeDefinition>& nodes, const std::string& base) {
        std::string id = base;
        int suffix = 1;
        while (std::any_of(nodes.begin(), nodes.end(),
                           [&](const RigGraphNodeDefinition& n) { return n.Id == id; })) {
            id = base + "_" + std::to_string(++suffix);
        }
        return id;
    }

    bool DrawWizardBoneCombo(const char* id, std::string& ioName, const Skeleton* skel) {
        bool changed = false;
        const char* preview = ioName.empty() ? "<select bone>" : ioName.c_str();
        if (ImGui::BeginCombo(id, preview)) {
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

} // namespace

    bool ControlRigStudioPanel::AddRigControl(const RigControlDefinition& ctrl, std::string* outError) {
        RigControlDefinition copy = ctrl;
        if (copy.Name.empty()) {
            copy.Name = "ctrl_" + std::to_string(m_Document.GetDefinition().Controls.size() + 1);
        }
        const bool ok = m_Document.Modify("Add Rig Control", [&](RigGraphDefinition& def) {
            for (const auto& ex : def.Controls) {
                if (ex.Name == copy.Name) {
                    if (outError) *outError = "Duplicate control name: " + copy.Name;
                    return false;
                }
            }
            def.Controls.push_back(copy);
            def.SchemaVersion = kRigGraphSchemaVersion;
            return true;
        }, outError);
        if (ok) {
            m_SelectedRigControlName = copy.Name;
            m_SelectedRigNullName.clear();
            m_SelectedRigNodeIdx = -1;
            CompilePreviewRigGraph();
        }
        return ok;
    }

    bool ControlRigStudioPanel::CreateRigControlFromBone(const std::string& boneName, std::string* outError) {
        if (!m_Skeleton) {
            if (outError) *outError = "No active skeleton loaded.";
            return false;
        }
        const int bIdx = m_Skeleton->FindBoneIndex(boneName);
        if (bIdx < 0) {
            if (outError) *outError = "Unknown bone: " + boneName;
            return false;
        }
        std::vector<glm::mat4> bindGlobals;
        m_Skeleton->ComputeBindPoseGlobalTransforms(bindGlobals);

        RigControlDefinition ctrl;
        ctrl.Name = MakeUniqueControlName(m_Document.GetDefinition(), "ctrl_" + boneName);
        ctrl.ParentSpace = RigSpaceType::RigModel;
        ctrl.ValueType = RigControlValueType::Transform;
        if (static_cast<size_t>(bIdx) < bindGlobals.size()) {
            ctrl.OffsetTransform = DecomposeTRSLocallyCR(bindGlobals[static_cast<size_t>(bIdx)]);
        }
        ctrl.Shape = RigControlShape::Circle;
        ctrl.ShapeScale = std::clamp(m_PreviewViewport.GetFocusRadius() * 0.08f, 0.06f, 0.22f);
        ctrl.ShapeColor = glm::vec4(0.95f, 0.72f, 0.22f, 1.0f);
        return AddRigControl(ctrl, outError);
    }

    bool ControlRigStudioPanel::RemoveRigControl(const std::string& name, std::string* outError) {
        const bool ok = m_Document.Modify("Remove Rig Control", [&](RigGraphDefinition& def) {
            auto it = std::find_if(def.Controls.begin(), def.Controls.end(),
                                   [&](const RigControlDefinition& c) { return c.Name == name; });
            if (it == def.Controls.end()) {
                if (outError) *outError = "Control not found: " + name;
                return false;
            }
            def.Controls.erase(it);
            for (auto& c : def.Controls) {
                if (c.ParentSpace == RigSpaceType::ParentControl && c.ParentName == name) {
                    c.ParentSpace = RigSpaceType::RigModel;
                    c.ParentName.clear();
                }
            }
            return true;
        }, outError);
        if (ok) {
            if (m_SelectedRigControlName == name) m_SelectedRigControlName.clear();
            CompilePreviewRigGraph();
        }
        return ok;
    }

    bool ControlRigStudioPanel::AddRigNull(const RigNullDefinition& nullDef, std::string* outError) {
        RigNullDefinition copy = nullDef;
        if (copy.Name.empty()) {
            copy.Name = "null_" + std::to_string(m_Document.GetDefinition().Nulls.size() + 1);
        }
        const bool ok = m_Document.Modify("Add Rig Null", [&](RigGraphDefinition& def) {
            for (const auto& ex : def.Nulls) {
                if (ex.Name == copy.Name) {
                    if (outError) *outError = "Duplicate null name: " + copy.Name;
                    return false;
                }
            }
            def.Nulls.push_back(copy);
            def.SchemaVersion = kRigGraphSchemaVersion;
            return true;
        }, outError);
        if (ok) {
            m_SelectedRigNullName = copy.Name;
            m_SelectedRigControlName.clear();
            m_SelectedRigNodeIdx = -1;
            CompilePreviewRigGraph();
        }
        return ok;
    }

    bool ControlRigStudioPanel::RemoveRigNull(const std::string& name, std::string* outError) {
        const bool ok = m_Document.Modify("Remove Rig Null", [&](RigGraphDefinition& def) {
            auto it = std::find_if(def.Nulls.begin(), def.Nulls.end(),
                                   [&](const RigNullDefinition& n) { return n.Name == name; });
            if (it == def.Nulls.end()) {
                if (outError) *outError = "Null not found: " + name;
                return false;
            }
            def.Nulls.erase(it);
            for (auto& c : def.Controls) {
                if (c.ParentSpace == RigSpaceType::NullAnchor && c.ParentName == name) {
                    c.ParentSpace = RigSpaceType::RigModel;
                    c.ParentName.clear();
                }
            }
            return true;
        }, outError);
        if (ok) {
            if (m_SelectedRigNullName == name) m_SelectedRigNullName.clear();
            CompilePreviewRigGraph();
        }
        return ok;
    }

    bool ControlRigStudioPanel::MirrorRigControlDefinition(const std::string& name, std::string* outError) {
        const auto& def = m_Document.GetDefinition();
        auto it = std::find_if(def.Controls.begin(), def.Controls.end(),
                               [&](const RigControlDefinition& c) { return c.Name == name; });
        if (it == def.Controls.end()) {
            if (outError) *outError = "Control not found: " + name;
            return false;
        }
        RigControlDefinition mirrored = *it;
        mirrored.Name = ComputeMirroredNameCR(it->Name);
        if (!mirrored.ParentName.empty() && mirrored.ParentSpace != RigSpaceType::RigModel) {
            mirrored.ParentName = ComputeMirroredNameCR(mirrored.ParentName);
        }
        mirrored.OffsetTransform = MirrorTransformXCR(it->OffsetTransform);
        mirrored.DefaultTransform = MirrorTransformXCR(it->DefaultTransform);
        mirrored.ShapeColor = glm::vec4(it->ShapeColor.z, it->ShapeColor.y, it->ShapeColor.x, it->ShapeColor.w);
        return AddRigControl(mirrored, outError);
    }

    bool ControlRigStudioPanel::AddTwoBoneIKChainWizard(const std::string& rootBone,
                                                        const std::string& midBone,
                                                        const std::string& endBone,
                                                        const std::string& chainLabel,
                                                        std::string* outError) {
        if (!m_Skeleton) {
            if (outError) *outError = "No active skeleton loaded.";
            return false;
        }
        const int rIdx = m_Skeleton->FindBoneIndex(rootBone);
        const int mIdx = m_Skeleton->FindBoneIndex(midBone);
        const int eIdx = m_Skeleton->FindBoneIndex(endBone);
        if (rIdx < 0 || mIdx < 0 || eIdx < 0) {
            if (outError) *outError = "Two-Bone IK wizard requires valid root, mid, and end bones.";
            return false;
        }

        std::vector<glm::mat4> bindGlobals;
        m_Skeleton->ComputeBindPoseGlobalTransforms(bindGlobals);
        const glm::mat4 endMat = (static_cast<size_t>(eIdx) < bindGlobals.size()) ? bindGlobals[static_cast<size_t>(eIdx)] : glm::mat4(1.0f);
        const glm::vec3 endPos(endMat[3]);

        const std::string label = chainLabel.empty() ? endBone : chainLabel;
        const std::string labelLo = ToLowerCopyCR(label);
        const bool isRight = (labelLo.find("_r") != std::string::npos || labelLo.find("right") != std::string::npos);

        const auto& def = m_Document.GetDefinition();
        const std::string ctrlName = MakeUniqueControlName(def, "ctrl_" + label + "_IK");
        const float colY = static_cast<float>(def.Nodes.size()) * 110.0f;

        RigControlDefinition ctrl;
        ctrl.Name = ctrlName;
        ctrl.ParentSpace = RigSpaceType::RigModel;
        ctrl.ValueType = RigControlValueType::Transform;
        ctrl.OffsetTransform = DecomposeTRSLocallyCR(endMat);
        ctrl.Shape = RigControlShape::Diamond;
        ctrl.ShapeScale = std::clamp(m_PreviewViewport.GetFocusRadius() * 0.085f, 0.07f, 0.22f);
        ctrl.ShapeColor = isRight ? glm::vec4(0.32f, 0.85f, 0.95f, 1.0f) : glm::vec4(0.95f, 0.72f, 0.22f, 1.0f);

        const bool ok = m_Document.Modify("Add Two-Bone IK Chain", [&](RigGraphDefinition& d) {
            d.SchemaVersion = kRigGraphSchemaVersion;
            d.Controls.push_back(ctrl);

            RigGraphNodeDefinition getNode;
            getNode.Id = MakeUniqueNodeId(d.Nodes, "get_ik_" + label);
            getNode.OpCode = RigGraphOpCode::GetControl;
            getNode.ControlName = ctrlName;
            getNode.EditorPos = glm::vec2(40.0f, 40.0f + colY);
            d.Nodes.push_back(getNode);

            RigGraphNodeDefinition ikNode;
            ikNode.Id = MakeUniqueNodeId(d.Nodes, "ik_" + label);
            ikNode.OpCode = RigGraphOpCode::TwoBoneIK;
            ikNode.PrimaryBone = rootBone;
            ikNode.SecondaryBone = midBone;
            ikNode.EndBone = endBone;
            ikNode.ControlName = ctrlName;
            ikNode.VecA = endPos;
            ikNode.Weight = 1.0f;
            ikNode.InputNodeIds.push_back(getNode.Id);
            ikNode.EditorPos = glm::vec2(290.0f, 40.0f + colY);
            d.Nodes.push_back(ikNode);
            return true;
        }, outError);

        if (ok) {
            m_SelectedRigControlName = ctrlName;
            m_SelectedRigNullName.clear();
            m_SelectedRigNodeIdx = -1;
            CompilePreviewRigGraph(outError);
            UpdatePreviewPose();
            m_StatusMessage = "Added Two-Bone IK chain: " + label;
            m_StatusIsError = false;
        }
        return ok;
    }

    bool ControlRigStudioPanel::AddAimConstraintWizard(const std::string& primaryBone,
                                                       const std::string& chainLabel,
                                                       std::string* outError) {
        if (!m_Skeleton) {
            if (outError) *outError = "No active skeleton loaded.";
            return false;
        }
        const int bIdx = m_Skeleton->FindBoneIndex(primaryBone);
        if (bIdx < 0) {
            if (outError) *outError = "Aim/Look-At wizard requires a valid primary bone.";
            return false;
        }

        std::vector<glm::mat4> bindGlobals;
        m_Skeleton->ComputeBindPoseGlobalTransforms(bindGlobals);
        const glm::vec3 bonePos = (static_cast<size_t>(bIdx) < bindGlobals.size())
            ? glm::vec3(bindGlobals[static_cast<size_t>(bIdx)][3])
            : glm::vec3(0.0f);
        const glm::vec3 aimPos = bonePos + glm::vec3(0.0f, 0.0f, 0.6f);

        const std::string label = chainLabel.empty() ? primaryBone : chainLabel;
        const auto& def = m_Document.GetDefinition();
        const std::string ctrlName = MakeUniqueControlName(def, "ctrl_" + label + "_Aim");
        const float colY = static_cast<float>(def.Nodes.size()) * 110.0f;

        RigControlDefinition ctrl;
        ctrl.Name = ctrlName;
        ctrl.ParentSpace = RigSpaceType::RigModel;
        ctrl.ValueType = RigControlValueType::Transform;
        ctrl.OffsetTransform.Translation = aimPos;
        ctrl.Shape = RigControlShape::Sphere;
        ctrl.ShapeScale = std::clamp(m_PreviewViewport.GetFocusRadius() * 0.075f, 0.06f, 0.18f);
        ctrl.ShapeColor = glm::vec4(0.32f, 0.90f, 1.0f, 1.0f);

        const bool ok = m_Document.Modify("Add Aim Constraint", [&](RigGraphDefinition& d) {
            d.SchemaVersion = kRigGraphSchemaVersion;
            d.Controls.push_back(ctrl);

            RigGraphNodeDefinition getNode;
            getNode.Id = MakeUniqueNodeId(d.Nodes, "get_aim_" + label);
            getNode.OpCode = RigGraphOpCode::GetControl;
            getNode.ControlName = ctrlName;
            getNode.EditorPos = glm::vec2(40.0f, 40.0f + colY);
            d.Nodes.push_back(getNode);

            RigGraphNodeDefinition aimNode;
            aimNode.Id = MakeUniqueNodeId(d.Nodes, "aim_" + label);
            aimNode.OpCode = RigGraphOpCode::AimConstraint;
            aimNode.PrimaryBone = primaryBone;
            aimNode.ControlName = ctrlName;
            aimNode.VecA = aimPos;
            aimNode.VecB = glm::vec3(0.0f, 0.0f, 1.0f);
            aimNode.Weight = 1.0f;
            aimNode.InputNodeIds.push_back(getNode.Id);
            aimNode.EditorPos = glm::vec2(290.0f, 40.0f + colY);
            d.Nodes.push_back(aimNode);
            return true;
        }, outError);

        if (ok) {
            m_SelectedRigControlName = ctrlName;
            m_SelectedRigNullName.clear();
            m_SelectedRigNodeIdx = -1;
            CompilePreviewRigGraph(outError);
            UpdatePreviewPose();
            m_StatusMessage = "Added Aim/Look-At constraint: " + label;
            m_StatusIsError = false;
        }
        return ok;
    }

    void ControlRigStudioPanel::RenderHierarchyPane(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 30.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##CRHierarchyPane", ImVec2(width, height), false);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(dl, panePos, ImVec2(panePos.x + width, panePos.y + height), kHeaderH);

        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();
        dl->AddText(boldFont, fontSize, ImVec2(panePos.x + 10.0f, panePos.y + (kHeaderH - fontSize) * 0.5f),
                    EditorTheme::ToU32(EditorTheme::TextPrimary), "Rig Hierarchy");

        ImGui::SetCursorPos(ImVec2(8.0f, kHeaderH + 6.0f));
        char filterBuf[128]{};
        std::snprintf(filterBuf, sizeof(filterBuf), "%s", m_HierarchyFilter.c_str());
        ImGui::SetNextItemWidth(std::max(40.0f, width - 16.0f));
        if (ImGui::InputTextWithHint("##CRHierFilter", "Filter bones / controls...", filterBuf, sizeof(filterBuf))) {
            m_HierarchyFilter = filterBuf;
        }
        const std::string needle = ToLowerCopyCR(m_HierarchyFilter);
        auto matches = [&](const std::string& label) {
            return needle.empty() || ToLowerCopyCR(label).find(needle) != std::string::npos;
        };

        ImGui::SetCursorPos(ImVec2(6.0f, kHeaderH + 34.0f));
        ImGui::BeginChild("##CRHierScroll", ImVec2(std::max(40.0f, width - 12.0f), std::max(40.0f, height - kHeaderH - 40.0f)), false);

        const auto& def = m_Document.GetDefinition();

        // Quick Authoring Wizards
        if (ImGui::SmallButton(KITE_ICON_PLUS " Control##CRH")) {
            if (!m_SelectedBoneName.empty()) {
                CreateRigControlFromBone(m_SelectedBoneName);
            } else {
                RigControlDefinition c;
                c.Name = "ctrl_" + std::to_string(def.Controls.size() + 1);
                AddRigControl(c);
            }
        }
        ImGui::SameLine(0.0f, 3.0f);
        if (ImGui::SmallButton(KITE_ICON_PLUS " 2-Bone IK##CRH")) {
            ImGui::OpenPopup("##CRTwoBoneIKWizard");
        }
        ImGui::SameLine(0.0f, 3.0f);
        if (ImGui::SmallButton(KITE_ICON_PLUS " Aim##CRH")) {
            if (m_WizardAimBone.empty() && !m_SelectedBoneName.empty()) m_WizardAimBone = m_SelectedBoneName;
            ImGui::OpenPopup("##CRAimWizard");
        }

        if (ImGui::BeginPopup("##CRTwoBoneIKWizard")) {
            ImGui::TextColored(EditorTheme::AccentPrimary, "Two-Bone IK Chain Wizard");
            ImGui::Separator();
            ImGui::SetNextItemWidth(180.0f);
            ImGui::InputText("Label##IKW", m_WizardLabelBuf, sizeof(m_WizardLabelBuf));
            ImGui::SetNextItemWidth(180.0f);
            DrawWizardBoneCombo("Root Bone##IKW", m_WizardRootBone, m_Skeleton.get());
            ImGui::SetNextItemWidth(180.0f);
            DrawWizardBoneCombo("Mid Bone##IKW", m_WizardMidBone, m_Skeleton.get());
            ImGui::SetNextItemWidth(180.0f);
            DrawWizardBoneCombo("End Bone##IKW", m_WizardEndBone, m_Skeleton.get());
            if (EditorWidgets::AccentButton("Create IK Chain##IKW", EditorTheme::AccentPrimary, ImVec2(140.0f, 24.0f))) {
                std::string err;
                if (AddTwoBoneIKChainWizard(m_WizardRootBone, m_WizardMidBone, m_WizardEndBone, m_WizardLabelBuf, &err)) {
                    ImGui::CloseCurrentPopup();
                } else {
                    m_StatusMessage = err;
                    m_StatusIsError = true;
                }
            }
            ImGui::EndPopup();
        }

        if (ImGui::BeginPopup("##CRAimWizard")) {
            ImGui::TextColored(EditorTheme::AccentPrimary, "Aim / Look-At Wizard");
            ImGui::Separator();
            ImGui::SetNextItemWidth(180.0f);
            ImGui::InputText("Label##AimW", m_WizardLabelBuf, sizeof(m_WizardLabelBuf));
            ImGui::SetNextItemWidth(180.0f);
            DrawWizardBoneCombo("Bone##AimW", m_WizardAimBone, m_Skeleton.get());
            if (EditorWidgets::AccentButton("Create Aim##AimW", EditorTheme::AccentPrimary, ImVec2(120.0f, 24.0f))) {
                std::string err;
                if (AddAimConstraintWizard(m_WizardAimBone, m_WizardLabelBuf, &err)) {
                    ImGui::CloseCurrentPopup();
                } else {
                    m_StatusMessage = err;
                    m_StatusIsError = true;
                }
            }
            ImGui::EndPopup();
        }

        ImGui::Spacing();

        if (ImGui::CollapsingHeader("Controls", ImGuiTreeNodeFlags_DefaultOpen)) {
            for (const auto& c : def.Controls) {
                if (!matches(c.Name)) continue;
                ImGui::PushID(c.Name.c_str());
                const bool sel = (m_SelectedRigControlName == c.Name);
                const std::string lbl = std::string("[") + ControlValueTypeBadgeCR(c.ValueType) + "] " + c.Name;
                if (ImGui::Selectable(lbl.c_str(), sel)) {
                    m_SelectedRigControlName = c.Name;
                    m_SelectedRigNullName.clear();
                    m_SelectedRigNodeIdx = -1;
                }
                if (ImGui::BeginPopupContextItem()) {
                    if (ImGui::MenuItem("Mirror L/R")) {
                        std::string err;
                        if (!MirrorRigControlDefinition(c.Name, &err)) {
                            m_StatusMessage = err;
                            m_StatusIsError = true;
                        }
                    }
                    if (ImGui::MenuItem("Delete")) {
                        RemoveRigControl(c.Name);
                        ImGui::EndPopup();
                        ImGui::PopID();
                        break;
                    }
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
        }

        if (ImGui::CollapsingHeader("Null Spaces", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::SmallButton(KITE_ICON_PLUS " Add Null##CRH")) {
                RigNullDefinition n;
                n.Name = "null_" + std::to_string(def.Nulls.size() + 1);
                n.ParentBone = m_SelectedBoneName;
                AddRigNull(n);
            }
            for (const auto& n : def.Nulls) {
                if (!matches(n.Name)) continue;
                ImGui::PushID(n.Name.c_str());
                if (ImGui::Selectable(n.Name.c_str(), m_SelectedRigNullName == n.Name)) {
                    m_SelectedRigNullName = n.Name;
                    m_SelectedRigControlName.clear();
                    m_SelectedRigNodeIdx = -1;
                }
                if (ImGui::BeginPopupContextItem()) {
                    if (ImGui::MenuItem("Delete")) {
                        RemoveRigNull(n.Name);
                        ImGui::EndPopup();
                        ImGui::PopID();
                        break;
                    }
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
        }

        if (ImGui::CollapsingHeader("Skeleton Bones", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (m_Skeleton) {
                for (const auto& b : m_Skeleton->GetBones()) {
                    if (!matches(b.Name)) continue;
                    ImGui::PushID(b.Name.c_str());
                    if (ImGui::Selectable(b.Name.c_str(), m_SelectedBoneName == b.Name)) {
                        m_SelectedBoneName = b.Name;
                    }
                    if (ImGui::BeginPopupContextItem()) {
                        if (ImGui::MenuItem("Create Control from Bone")) {
                            std::string err;
                            if (!CreateRigControlFromBone(b.Name, &err)) {
                                m_StatusMessage = err;
                                m_StatusIsError = true;
                            }
                        }
                        if (ImGui::MenuItem("Add Aim / Look-At")) {
                            std::string err;
                            if (!AddAimConstraintWizard(b.Name, b.Name, &err)) {
                                m_StatusMessage = err;
                                m_StatusIsError = true;
                            }
                        }
                        if (ImGui::MenuItem("Add Null at Bone")) {
                            RigNullDefinition n;
                            n.Name = "null_" + b.Name;
                            n.ParentBone = b.Name;
                            AddRigNull(n);
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::PopID();
                }
            } else {
                ImGui::TextDisabled("No skeleton loaded.");
            }
        }

        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

} // namespace Kite
