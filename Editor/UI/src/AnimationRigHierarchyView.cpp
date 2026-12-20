#include "AnimationStudioInternal.hpp"

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    std::string ToLowerCopy(std::string_view s) {
        std::string out(s);
        std::transform(out.begin(), out.end(), out.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    }

    std::string ComputeMirroredName(const std::string& name) {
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
        if (name.ends_with("L")) {
            return name.substr(0, name.size() - 1) + "R";
        }
        if (name.ends_with("R")) {
            return name.substr(0, name.size() - 1) + "L";
        }
        return name + "_Mirror";
    }

    BoneTransform MirrorTransformX(const BoneTransform& xf) noexcept {
        BoneTransform out = xf;
        out.Translation.x = -out.Translation.x;
        out.Rotation = glm::normalize(glm::quat(xf.Rotation.w, xf.Rotation.x, -xf.Rotation.y, -xf.Rotation.z));
        return out;
    }

    BoneTransform DecomposeTRSLocally(const glm::mat4& m) noexcept {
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

    const char* ControlValueTypeBadge(RigControlValueType t) noexcept {
        switch (t) {
            case RigControlValueType::Transform: return "XF";
            case RigControlValueType::Position:  return "POS";
            case RigControlValueType::Rotation:  return "ROT";
            case RigControlValueType::Float:     return "F";
            case RigControlValueType::Bool:      return "B";
        }
        return "XF";
    }

} // namespace

    bool AnimationStudioPanel::AddRigControl(const RigControlDefinition& ctrl, std::string* outError) {
        RigControlDefinition copy = ctrl;
        if (copy.Name.empty()) {
            copy.Name = "ctrl_" + std::to_string(m_RigGraphDoc.GetDefinition().Controls.size() + 1);
        }
        const bool ok = m_RigGraphDoc.Modify("Add Rig Control", [&](RigGraphDefinition& def) {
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

    bool AnimationStudioPanel::CreateRigControlFromBone(const std::string& boneName, std::string* outError) {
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
        ctrl.Name = "ctrl_" + boneName;
        const auto& existing = m_RigGraphDoc.GetDefinition().Controls;
        int suffix = 1;
        while (std::any_of(existing.begin(), existing.end(),
                           [&](const RigControlDefinition& c) { return c.Name == ctrl.Name; })) {
            ctrl.Name = "ctrl_" + boneName + "_" + std::to_string(++suffix);
        }
        ctrl.ParentSpace = RigSpaceType::RigModel;
        ctrl.ValueType = RigControlValueType::Transform;
        if (static_cast<size_t>(bIdx) < bindGlobals.size()) {
            ctrl.OffsetTransform = DecomposeTRSLocally(bindGlobals[static_cast<size_t>(bIdx)]);
        }
        ctrl.Shape = RigControlShape::Circle;
        ctrl.ShapeScale = std::clamp(m_PreviewFocusRadius * 0.08f, 0.06f, 0.22f);
        ctrl.ShapeColor = glm::vec4(0.95f, 0.72f, 0.22f, 1.0f);
        return AddRigControl(ctrl, outError);
    }

    bool AnimationStudioPanel::RemoveRigControl(const std::string& name, std::string* outError) {
        const bool ok = m_RigGraphDoc.Modify("Remove Rig Control", [&](RigGraphDefinition& def) {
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

    bool AnimationStudioPanel::AddRigNull(const RigNullDefinition& nullDef, std::string* outError) {
        RigNullDefinition copy = nullDef;
        if (copy.Name.empty()) {
            copy.Name = "null_" + std::to_string(m_RigGraphDoc.GetDefinition().Nulls.size() + 1);
        }
        const bool ok = m_RigGraphDoc.Modify("Add Rig Null", [&](RigGraphDefinition& def) {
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

    bool AnimationStudioPanel::RemoveRigNull(const std::string& name, std::string* outError) {
        const bool ok = m_RigGraphDoc.Modify("Remove Rig Null", [&](RigGraphDefinition& def) {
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

    bool AnimationStudioPanel::MirrorRigControlDefinition(const std::string& name, std::string* outError) {
        const auto& def = m_RigGraphDoc.GetDefinition();
        auto it = std::find_if(def.Controls.begin(), def.Controls.end(),
                               [&](const RigControlDefinition& c) { return c.Name == name; });
        if (it == def.Controls.end()) {
            if (outError) *outError = "Control not found: " + name;
            return false;
        }
        RigControlDefinition mirrored = *it;
        mirrored.Name = ComputeMirroredName(it->Name);
        if (!mirrored.ParentName.empty() && mirrored.ParentSpace != RigSpaceType::RigModel) {
            mirrored.ParentName = ComputeMirroredName(mirrored.ParentName);
        }
        mirrored.OffsetTransform = MirrorTransformX(it->OffsetTransform);
        mirrored.DefaultTransform = MirrorTransformX(it->DefaultTransform);
        // Flip X-mirror color slightly toward cyan/amber pair for readability.
        mirrored.ShapeColor = glm::vec4(it->ShapeColor.z, it->ShapeColor.y, it->ShapeColor.x, it->ShapeColor.w);
        return AddRigControl(mirrored, outError);
    }

    void AnimationStudioPanel::RenderRigHierarchyPane(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 30.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##RigHierarchyPane", ImVec2(width, height), false);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(dl, panePos, ImVec2(panePos.x + width, panePos.y + height), kHeaderH);

        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();
        dl->AddText(boldFont, fontSize, ImVec2(panePos.x + 10.0f, panePos.y + (kHeaderH - fontSize) * 0.5f),
                    EditorTheme::ToU32(EditorTheme::TextPrimary), "Rig Hierarchy");

        ImGui::SetCursorPos(ImVec2(8.0f, kHeaderH + 6.0f));
        char filterBuf[128]{};
        std::snprintf(filterBuf, sizeof(filterBuf), "%s", m_RigHierarchyFilter.c_str());
        ImGui::SetNextItemWidth(std::max(40.0f, width - 16.0f));
        if (ImGui::InputTextWithHint("##RigHierFilter", "Filter bones / controls...", filterBuf, sizeof(filterBuf))) {
            m_RigHierarchyFilter = filterBuf;
        }
        const std::string needle = ToLowerCopy(m_RigHierarchyFilter);
        auto matches = [&](const std::string& label) {
            return needle.empty() || ToLowerCopy(label).find(needle) != std::string::npos;
        };

        ImGui::SetCursorPos(ImVec2(6.0f, kHeaderH + 34.0f));
        ImGui::BeginChild("##RigHierScroll", ImVec2(std::max(40.0f, width - 12.0f), std::max(40.0f, height - kHeaderH - 40.0f)), false);

        const auto& def = m_RigGraphDoc.GetDefinition();

        // Controls section
        if (ImGui::CollapsingHeader("Controls", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::SmallButton(KITE_ICON_PLUS " Add Control##RH")) {
                if (!m_SelectedBoneName.empty()) {
                    CreateRigControlFromBone(m_SelectedBoneName);
                } else {
                    RigControlDefinition c;
                    c.Name = "ctrl_" + std::to_string(def.Controls.size() + 1);
                    AddRigControl(c);
                }
            }
            for (const auto& c : def.Controls) {
                if (!matches(c.Name)) continue;
                ImGui::PushID(c.Name.c_str());
                const bool sel = (m_SelectedRigControlName == c.Name);
                const std::string lbl = std::string("[") + ControlValueTypeBadge(c.ValueType) + "] " + c.Name;
                if (ImGui::Selectable(lbl.c_str(), sel)) {
                    m_SelectedRigControlName = c.Name;
                    m_SelectedRigNullName.clear();
                    m_SelectedRigNodeIdx = -1;
                }
                if (ImGui::BeginPopupContextItem()) {
                    if (ImGui::MenuItem("Mirror L/R")) {
                        std::string err;
                        if (!MirrorRigControlDefinition(c.Name, &err)) {
                            m_StatusBanner = err;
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

        // Null Spaces section
        if (ImGui::CollapsingHeader("Null Spaces", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::SmallButton(KITE_ICON_PLUS " Add Null##RH")) {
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

        // Skeleton Bones section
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
                                m_StatusBanner = err;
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
