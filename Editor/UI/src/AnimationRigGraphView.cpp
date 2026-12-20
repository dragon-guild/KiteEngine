#include "AnimationStudioInternal.hpp"

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    const char* RigOpLabel(RigGraphOpCode op) noexcept {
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
        }
        return "MathScalar";
    }

    const char* MathSubOpLabel(RigMathSubOp op) noexcept {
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
        }
        return "Add";
    }

    bool DrawBoneCombo(const char* id, std::string& ioName, const Skeleton* skel) {
        bool changed = false;
        const char* preview = ioName.empty() ? "<none>" : ioName.c_str();
        if (ImGui::BeginCombo(id, preview)) {
            if (ImGui::Selectable("<none>", ioName.empty())) {
                ioName.clear();
                changed = true;
            }
            if (skel) {
                for (const auto& b : skel->GetBones()) {
                    const bool sel = (ioName == b.Name);
                    if (ImGui::Selectable(b.Name.c_str(), sel)) {
                        ioName = b.Name;
                        changed = true;
                    }
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    bool DrawControlCombo(const char* id, std::string& ioName, const RigGraphDefinition& def) {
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

    bool DrawSpaceCombo(const char* id, std::string& ioName, const RigGraphDefinition& def, const Skeleton* skel) {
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

    bool DrawEulerQuatRow(const char* label, const char* id, glm::quat& ioQuat) {
        glm::vec3 euler = glm::degrees(glm::eulerAngles(glm::normalize(ioQuat)));
        EditorWidgets::PropertyRow(label);
        if (ImGui::DragFloat3(id, &euler.x, 0.5f, -180.0f, 180.0f, "%.1f")) {
            ioQuat = glm::normalize(glm::quat(glm::radians(euler)));
            return true;
        }
        return false;
    }

} // namespace

    void AnimationStudioPanel::NewRigGraphDocument(const std::string& name) {
        std::string skelRef;
        if (!m_SkeletonPath.empty()) {
            if (!FileSystem::MakeAssetReference(m_SkeletonPath, skelRef)) {
                skelRef = PathToUtf8(m_SkeletonPath);
            }
        }
        m_RigGraphDoc.NewDocument(name.empty() ? "NewRigGraph" : name, skelRef, !m_SkeletonPath.empty() ? m_RigSignature : "");
        m_RigGraphPath.clear();
        m_SelectedRigNodeIdx = -1;
        m_SelectedRigControlName.clear();
        m_SelectedRigNullName.clear();
        m_CompiledPreviewRigGraph.reset();
        m_RigGraphCompileError.clear();
        m_RigGraphErrorNodeId.clear();
        m_HasRigGraphEvaluatedPose = false;
    }

    bool AnimationStudioPanel::SaveRigGraphDocument(std::string* outError) {
        if (m_RigGraphPath.empty()) {
            const std::string msg = "No file path assigned to RigGraph document; use Save As.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        return SaveRigGraphDocumentAs(m_RigGraphPath, outError);
    }

    bool AnimationStudioPanel::SaveRigGraphDocumentAs(const std::filesystem::path& path, std::string* outError) {
        std::string err;
        const auto& def = m_RigGraphDoc.GetDefinition();
        if (!AnimationAssetCodec::SaveRigGraph(PathToUtf8(path), def, &err)) {
            if (outError) *outError = err;
            m_StatusBanner = err.empty() ? "Failed saving AnimationRigGraph" : err;
            m_StatusIsError = true;
            return false;
        }
        m_RigGraphPath = path;
        m_RigGraphDoc.MarkSaved(PathToUtf8(path));
        AssetManager::GetOrCreateMetadata(path);
        NotifyPublished(path);
        m_StatusBanner = "Saved RigGraph: " + def.Name;
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::AddRigGraphNode(const RigGraphNodeDefinition& node, std::string* outError) {
        RigGraphNodeDefinition item = node;
        const bool isBw = (m_ActiveRigSolveTab == 1);
        bool ok = m_RigGraphDoc.Modify("Add RigGraph Node", [&](RigGraphDefinition& def) {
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
            const auto& list = isBw ? m_RigGraphDoc.GetDefinition().BackwardNodes
                                    : m_RigGraphDoc.GetDefinition().Nodes;
            m_SelectedRigNodeIdx = static_cast<int>(list.size()) - 1;
            m_SelectedRigControlName.clear();
            m_SelectedRigNullName.clear();
        }
        return ok;
    }

    bool AnimationStudioPanel::CompilePreviewRigGraph(std::string* outError) {
        if (outError) outError->clear();
        m_RigGraphCompileError.clear();
        m_RigGraphErrorNodeId.clear();
        if (!m_Skeleton) {
            m_RigGraphCompileError = "Skeleton rig is required to compile RigGraph.";
            if (outError) *outError = m_RigGraphCompileError;
            m_CompiledPreviewRigGraph.reset();
            return false;
        }
        std::shared_ptr<RigGraphProgram> compiled;
        if (!RigGraphProgram::Compile(m_RigGraphDoc.GetDefinition(), *m_Skeleton, compiled, &m_RigGraphCompileError)) {
            if (outError) *outError = m_RigGraphCompileError;
            const size_t q1 = m_RigGraphCompileError.find('\'');
            if (q1 != std::string::npos) {
                const size_t q2 = m_RigGraphCompileError.find('\'', q1 + 1);
                if (q2 != std::string::npos) {
                    m_RigGraphErrorNodeId = m_RigGraphCompileError.substr(q1 + 1, q2 - q1 - 1);
                }
            }
            m_CompiledPreviewRigGraph.reset();
            return false;
        }
        m_CompiledPreviewRigGraph = std::move(compiled);
        if (m_PreviewRigControlState.Values.size() != m_CompiledPreviewRigGraph->Controls.size()) {
            m_PreviewRigControlState.InitializeFromProgram(*m_CompiledPreviewRigGraph);
        }
        return true;
    }

    void AnimationStudioPanel::AppendRigGraphConstraintGizmos(std::vector<RenderDebugLine>& outLines) const {
        if (!m_ShowIKAndSpringGizmos || !m_PreviewScene || !m_PreviewActor || !m_Skeleton) return;
        const auto& def = m_RigGraphDoc.GetDefinition();
        if (def.Nodes.empty()) return;

        const std::vector<glm::mat4> globals = GetCurrentPreviewGlobalMatrices();
        const glm::mat4 worldMat = m_PreviewScene->GetWorldTransform(m_PreviewActor);
        const float r = std::clamp(m_PreviewFocusRadius * 0.045f, 0.025f, 0.09f);

        auto jointWorldPos = [&](const std::string& boneName, glm::vec3& outPos) -> bool {
            const int idx = m_Skeleton->FindBoneIndex(boneName);
            if (idx < 0 || static_cast<size_t>(idx) >= globals.size()) return false;
            outPos = glm::vec3(worldMat * globals[static_cast<size_t>(idx)][3]);
            return true;
        };

        for (const auto& node : def.Nodes) {
            if (node.OpCode == RigGraphOpCode::AimConstraint) {
                glm::vec3 originPos(0.0f);
                if (jointWorldPos(node.PrimaryBone, originPos)) {
                    const glm::vec4 cyan(0.25f, 0.90f, 1.0f, 1.0f);
                    glm::vec3 tgt = node.VecA;
                    if (!node.SecondaryBone.empty()) jointWorldPos(node.SecondaryBone, tgt);
                    AppendWireCross(outLines, tgt, r, cyan);
                    outLines.push_back({ nullptr, originPos, tgt, cyan });
                }
            } else if (node.OpCode == RigGraphOpCode::TwoBoneIK) {
                glm::vec3 aPos(0.0f), bPos(0.0f), cPos(0.0f);
                const glm::vec4 gold(1.0f, 0.82f, 0.22f, 1.0f);
                if (jointWorldPos(node.PrimaryBone, aPos) &&
                    jointWorldPos(node.SecondaryBone, bPos) &&
                    jointWorldPos(node.EndBone, cPos)) {
                    outLines.push_back({ nullptr, aPos, bPos, gold });
                    outLines.push_back({ nullptr, bPos, cPos, gold });
                    AppendWireCross(outLines, node.VecA, r * 1.2f, gold);
                }
            } else if (node.OpCode == RigGraphOpCode::TwistDistribute || node.OpCode == RigGraphOpCode::CorrectivePoseDriver) {
                glm::vec3 pA(0.0f), pB(0.0f);
                const glm::vec4 violet(0.75f, 0.45f, 1.0f, 1.0f);
                if (jointWorldPos(node.PrimaryBone, pA)) {
                    AppendWireCross(outLines, pA, r * 0.8f, violet);
                    if (jointWorldPos(node.SecondaryBone, pB)) {
                        outLines.push_back({ nullptr, pA, pB, violet });
                    }
                }
            }
        }
    }

    void AnimationStudioPanel::RenderRigGraphInspectorPane(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 30.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##RigGraphInspectorPane", ImVec2(width, height), false);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(dl, panePos, ImVec2(panePos.x + width, panePos.y + height), kHeaderH);

        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();
        dl->AddText(boldFont, fontSize, ImVec2(panePos.x + 10.0f, panePos.y + (kHeaderH - fontSize) * 0.5f),
                    EditorTheme::ToU32(EditorTheme::TextPrimary), "Rig Inspector");

        ImGui::SetCursorPos(ImVec2(8.0f, kHeaderH + 6.0f));
        ImGui::BeginChild("##RigInspScroll", ImVec2(std::max(40.0f, width - 16.0f), std::max(40.0f, height - kHeaderH - 12.0f)), false);

        if (EditorWidgets::BeginComponentCardSvg("RigSequenceCard", "Control Timeline", EditorIconId::Play, true)) {
            ImGui::Checkbox("Auto-Key", &m_RigAutoKey);
            ImGui::SameLine(0.0f, 6.0f);
            if (ImGui::SmallButton("Key Sel")) KeySelectedRigControl(m_PreviewTimeSeconds);
            ImGui::SameLine(0.0f, 3.0f);
            if (ImGui::SmallButton("Key All")) KeyAllRigControls(m_PreviewTimeSeconds);
            float t = m_PreviewTimeSeconds;
            if (ImGui::SliderFloat("Time##RGSeq", &t, 0.0f, std::max(0.1f, m_RigSequence.Duration), "%.2fs")) {
                SetPreviewTimeSeconds(t);
            }
            ImGui::TextDisabled("Tracks: %zu  |  Duration: %.2fs", m_RigSequence.Tracks.size(), m_RigSequence.Duration);
            if (!m_CompatibleClipPaths.empty()) {
                if (ImGui::SmallButton("Import Clip (Bwd)##RGSeq")) {
                    std::string err;
                    if (!ImportClipToControlRig(m_CompatibleClipPaths.front(), &err)) {
                        m_StatusBanner = err;
                        m_StatusIsError = true;
                    }
                }
                ImGui::SameLine(0.0f, 3.0f);
            }
            if (ImGui::SmallButton("Bake to Clip##RGSeq") && !m_RigGraphPath.empty()) {
                RigBakeOptions opts;
                opts.ClipName = m_RigGraphDoc.GetDefinition().Name + "_Baked";
                opts.SkeletonRef = m_RigGraphDoc.GetDefinition().SkeletonRef;
                const auto outPath = m_RigGraphPath.parent_path() / (opts.ClipName + ".kiteasset");
                std::string err;
                if (!BakeRigSequenceToClip(outPath, opts, &err)) {
                    m_StatusBanner = err;
                    m_StatusIsError = true;
                }
            }
            EditorWidgets::EndComponentCard();
        }

        if (EditorWidgets::BeginComponentCardSvg("RigPoseToolsCard", "Pose Tools", EditorIconId::Settings, true)) {
            if (ImGui::SmallButton("Reset")) ResetSelectedRigControl();
            ImGui::SameLine(0.0f, 3.0f);
            if (ImGui::SmallButton("Reset All")) ResetAllRigControls();
            ImGui::SameLine(0.0f, 3.0f);
            if (ImGui::SmallButton("Mirror L/R")) MirrorRigControlPose();
            if (ImGui::SmallButton("Copy Pose")) CopyRigControlPose();
            ImGui::SameLine(0.0f, 3.0f);
            if (ImGui::SmallButton("Paste Pose")) PasteRigControlPose();
            ImGui::SameLine(0.0f, 3.0f);
            ImGui::BeginDisabled(!CanUndoRigControlPose());
            if (ImGui::SmallButton("Undo Pose")) UndoRigControlPose();
            ImGui::EndDisabled();

            char pBuf[64]{};
            std::snprintf(pBuf, sizeof(pBuf), "%s", m_RigPosePresetNameBuf.c_str());
            ImGui::SetNextItemWidth(std::max(60.0f, width - 110.0f));
            if (ImGui::InputText("##RGPresetName", pBuf, sizeof(pBuf))) m_RigPosePresetNameBuf = pBuf;
            ImGui::SameLine(0.0f, 3.0f);
            if (ImGui::SmallButton("Save##RGP")) SaveRigPosePreset(m_RigPosePresetNameBuf);
            for (const auto& pr : m_RigGraphDoc.GetDefinition().PosePresets) {
                ImGui::PushID(pr.Name.c_str());
                if (ImGui::SmallButton(pr.Name.c_str())) ApplyRigPosePreset(pr.Name);
                ImGui::SameLine(0.0f, 3.0f);
                ImGui::PopID();
            }
            ImGui::NewLine();
            EditorWidgets::EndComponentCard();
        }

        if (!m_RigGraphCompileError.empty()) {
            EditorWidgets::DrawValidationBadge("##RigGraphErr", EditorWidgets::ValidationSeverity::Error, m_RigGraphCompileError.c_str());
            ImGui::Spacing();
        }

        auto& def = m_RigGraphDoc.GetMutableDefinition();
        const bool isBw = (m_ActiveRigSolveTab == 1);
        auto& nodeList = isBw ? def.BackwardNodes : def.Nodes;

        // 1. Selected Control Inspector (+ Live Test Value driving preview pose!)
        if (!m_SelectedRigControlName.empty()) {
            auto it = std::find_if(def.Controls.begin(), def.Controls.end(),
                                   [&](const RigControlDefinition& c) { return c.Name == m_SelectedRigControlName; });
            if (it != def.Controls.end() &&
                EditorWidgets::BeginComponentCardSvg("RigCtrlInspCard", it->Name.c_str(), EditorIconId::Joint, true)) {
                bool dirty = false;
                if (EditorWidgets::BeginPropertyGrid("##RGCtrlGrid", 0.40f)) {
                    static const char* kValTypes[] = { "Transform", "Position", "Rotation", "Float", "Bool" };
                    int vt = static_cast<int>(it->ValueType);
                    EditorWidgets::PropertyRow("Value Type");
                    if (ImGui::Combo("##RGCtrlVT", &vt, kValTypes, 5)) { it->ValueType = static_cast<RigControlValueType>(vt); dirty = true; }

                    static const char* kSpaces[] = { "RigModel", "ParentBone", "ParentControl", "NullAnchor" };
                    int sp = static_cast<int>(it->ParentSpace);
                    EditorWidgets::PropertyRow("Parent Space");
                    if (ImGui::Combo("##RGCtrlSP", &sp, kSpaces, 4)) { it->ParentSpace = static_cast<RigSpaceType>(sp); dirty = true; }

                    if (it->ParentSpace == RigSpaceType::ParentBone) {
                        EditorWidgets::PropertyRow("Parent Bone");
                        dirty |= DrawBoneCombo("##RGCtrlPB", it->ParentName, m_Skeleton.get());
                    } else if (it->ParentSpace == RigSpaceType::ParentControl) {
                        EditorWidgets::PropertyRow("Parent Ctrl");
                        dirty |= DrawControlCombo("##RGCtrlPC", it->ParentName, def);
                    } else if (it->ParentSpace == RigSpaceType::NullAnchor) {
                        EditorWidgets::PropertyRow("Null Anchor");
                        dirty |= DrawSpaceCombo("##RGCtrlPN", it->ParentName, def, m_Skeleton.get());
                    }

                    static const char* kShapes[] = { "Circle", "Box", "Sphere", "Diamond", "Arrow" };
                    int sh = static_cast<int>(it->Shape);
                    EditorWidgets::PropertyRow("Shape");
                    if (ImGui::Combo("##RGCtrlSh", &sh, kShapes, 5)) { it->Shape = static_cast<RigControlShape>(sh); dirty = true; }
                    EditorWidgets::PropertyRow("Shape Scale");
                    dirty |= ImGui::DragFloat("##RGCtrlScale", &it->ShapeScale, 0.01f, 0.01f, 5.0f, "%.2f");
                    EditorWidgets::PropertyRow("Shape Color");
                    dirty |= ImGui::ColorEdit4("##RGCtrlCol", &it->ShapeColor.x, ImGuiColorEditFlags_NoInputs);
                    EditorWidgets::PropertyRow("Visible");
                    dirty |= ImGui::Checkbox("##RGCtrlVis", &it->Visible);

                    EditorWidgets::PropertyRow("Offset Pos");
                    dirty |= ImGui::DragFloat3("##RGCtrlOffP", &it->OffsetTransform.Translation.x, 0.01f);
                    dirty |= DrawEulerQuatRow("Offset Rot", "##RGCtrlOffR", it->OffsetTransform.Rotation);

                    EditorWidgets::PropertyRow("Clamp Pos");
                    dirty |= ImGui::Checkbox("##RGCtrlLimT", &it->Limits.ClampTranslation);
                    if (it->Limits.ClampTranslation) {
                        EditorWidgets::PropertyRow("Min Pos");
                        dirty |= ImGui::DragFloat3("##RGCtrlMinT", &it->Limits.MinTranslation.x, 0.02f);
                        EditorWidgets::PropertyRow("Max Pos");
                        dirty |= ImGui::DragFloat3("##RGCtrlMaxT", &it->Limits.MaxTranslation.x, 0.02f);
                    }
                    EditorWidgets::PropertyRow("Clamp Rot");
                    dirty |= ImGui::Checkbox("##RGCtrlLimR", &it->Limits.ClampRotationEulerDeg);
                    if (it->Limits.ClampRotationEulerDeg) {
                        EditorWidgets::PropertyRow("Min Deg");
                        dirty |= ImGui::DragFloat3("##RGCtrlMinR", &it->Limits.MinRotationDeg.x, 1.0f, -180.0f, 180.0f);
                        EditorWidgets::PropertyRow("Max Deg");
                        dirty |= ImGui::DragFloat3("##RGCtrlMaxR", &it->Limits.MaxRotationDeg.x, 1.0f, -180.0f, 180.0f);
                    }
                    EditorWidgets::PropertyRow("Clamp Scalar");
                    dirty |= ImGui::Checkbox("##RGCtrlLimF", &it->Limits.ClampScalar);
                    if (it->Limits.ClampScalar) {
                        EditorWidgets::PropertyRow("Min / Max");
                        dirty |= ImGui::DragFloat2("##RGCtrlMinMaxF", &it->Limits.MinScalar, 0.02f);
                    }
                    EditorWidgets::EndPropertyGrid();
                }
                if (dirty) {
                    m_RigGraphDoc.MarkDirty();
                    CompilePreviewRigGraph();
                    UpdateRigGraphPreviewPose();
                }

                // Live test value controls driving preview runtime state directly.
                if (m_CompiledPreviewRigGraph && ImGui::CollapsingHeader("Live Test Value", ImGuiTreeNodeFlags_DefaultOpen)) {
                    const auto* cur = m_PreviewRigControlState.GetValue(*m_CompiledPreviewRigGraph, it->Name);
                    BoneTransform liveXf = cur ? cur->Transform : it->DefaultTransform;
                    float liveF = cur ? cur->Scalar : it->DefaultScalar;
                    bool liveB = cur ? cur->BoolValue : it->DefaultBool;
                    bool changed = false;
                    if (it->ValueType == RigControlValueType::Float) {
                        changed |= ImGui::DragFloat("Scalar##LiveF", &liveF, 0.01f);
                        if (changed) m_PreviewRigControlState.SetScalar(*m_CompiledPreviewRigGraph, it->Name, liveF, true);
                    } else if (it->ValueType == RigControlValueType::Bool) {
                        changed |= ImGui::Checkbox("Bool##LiveB", &liveB);
                        if (changed) m_PreviewRigControlState.SetBool(*m_CompiledPreviewRigGraph, it->Name, liveB);
                    } else {
                        changed |= ImGui::DragFloat3("Pos##LiveP", &liveXf.Translation.x, 0.01f);
                        glm::vec3 euler = glm::degrees(glm::eulerAngles(glm::normalize(liveXf.Rotation)));
                        if (ImGui::DragFloat3("Rot##LiveR", &euler.x, 0.5f)) {
                            liveXf.Rotation = glm::normalize(glm::quat(glm::radians(euler)));
                            changed = true;
                        }
                        if (changed) m_PreviewRigControlState.SetTransform(*m_CompiledPreviewRigGraph, it->Name, liveXf, true);
                    }
                    if (changed) UpdateRigGraphPreviewPose();
                }
                EditorWidgets::EndComponentCard();
            }
        }
        // 2. Selected Null Inspector
        else if (!m_SelectedRigNullName.empty()) {
            auto it = std::find_if(def.Nulls.begin(), def.Nulls.end(),
                                   [&](const RigNullDefinition& n) { return n.Name == m_SelectedRigNullName; });
            if (it != def.Nulls.end() &&
                EditorWidgets::BeginComponentCardSvg("RigNullInspCard", it->Name.c_str(), EditorIconId::Settings, true)) {
                bool dirty = false;
                if (EditorWidgets::BeginPropertyGrid("##RGNullGrid", 0.38f)) {
                    EditorWidgets::PropertyRow("Parent Bone");
                    dirty |= DrawBoneCombo("##RGNullPB", it->ParentBone, m_Skeleton.get());
                    EditorWidgets::PropertyRow("Offset Pos");
                    dirty |= ImGui::DragFloat3("##RGNullOffP", &it->OffsetTransform.Translation.x, 0.01f);
                    dirty |= DrawEulerQuatRow("Offset Rot", "##RGNullOffR", it->OffsetTransform.Rotation);
                    EditorWidgets::EndPropertyGrid();
                }
                if (dirty) { m_RigGraphDoc.MarkDirty(); CompilePreviewRigGraph(); UpdateRigGraphPreviewPose(); }
                EditorWidgets::EndComponentCard();
            }
        }
        // 3. Selected Node Inspector (exposes full opcode fields!)
        else if (m_SelectedRigNodeIdx >= 0 && static_cast<size_t>(m_SelectedRigNodeIdx) < nodeList.size() &&
                 EditorWidgets::BeginComponentCardSvg("RigGraphNodePropsCard", RigOpLabel(nodeList[static_cast<size_t>(m_SelectedRigNodeIdx)].OpCode), EditorIconId::Settings, true)) {
            auto& sel = nodeList[static_cast<size_t>(m_SelectedRigNodeIdx)];
            bool dirty = false;
            if (EditorWidgets::BeginPropertyGrid("##RGNodePropsGrid", 0.40f)) {
                EditorWidgets::PropertyRow("Node Id");
                ImGui::TextDisabled("%s", sel.Id.c_str());

                EditorWidgets::PropertyRow("Primary Bone");
                dirty |= DrawBoneCombo("##RGBoneA", sel.PrimaryBone, m_Skeleton.get());
                EditorWidgets::PropertyRow("Secondary Bone");
                dirty |= DrawBoneCombo("##RGBoneB", sel.SecondaryBone, m_Skeleton.get());
                EditorWidgets::PropertyRow("End Bone");
                dirty |= DrawBoneCombo("##RGBoneEnd", sel.EndBone, m_Skeleton.get());
                EditorWidgets::PropertyRow("Control");
                dirty |= DrawControlCombo("##RGCtrlRef", sel.ControlName, def);
                EditorWidgets::PropertyRow("Space");
                dirty |= DrawSpaceCombo("##RGSpaceRef", sel.SpaceName, def, m_Skeleton.get());

                if (sel.OpCode == RigGraphOpCode::MathScalar || sel.OpCode == RigGraphOpCode::MathVec3 || sel.OpCode == RigGraphOpCode::MathQuat) {
                    int mOp = static_cast<int>(sel.MathOp);
                    EditorWidgets::PropertyRow("Math Op");
                    if (ImGui::BeginCombo("##RGMathOp", MathSubOpLabel(sel.MathOp))) {
                        for (int i = 0; i <= static_cast<int>(RigMathSubOp::FromAxisAngle); ++i) {
                            if (ImGui::Selectable(MathSubOpLabel(static_cast<RigMathSubOp>(i)), mOp == i)) {
                                sel.MathOp = static_cast<RigMathSubOp>(i);
                                dirty = true;
                            }
                        }
                        ImGui::EndCombo();
                    }
                }

                EditorWidgets::PropertyRow("Weight");
                dirty |= EditorWidgets::CleanSliderFloat("##RGWeight", &sel.Weight, 0.0f, 1.0f, "%.2f");
                EditorWidgets::PropertyRow("Scalar A/B");
                float ab[2] = { sel.ScalarA, sel.ScalarB };
                if (ImGui::DragFloat2("##RGScAB", ab, 0.02f)) { sel.ScalarA = ab[0]; sel.ScalarB = ab[1]; dirty = true; }
                EditorWidgets::PropertyRow("Scalar C/D");
                float cd[2] = { sel.ScalarC, sel.ScalarD };
                if (ImGui::DragFloat2("##RGScCD", cd, 0.02f)) { sel.ScalarC = cd[0]; sel.ScalarD = cd[1]; dirty = true; }
                EditorWidgets::PropertyRow("Clamp Min/Max");
                float cl[2] = { sel.ClampMin, sel.ClampMax };
                if (ImGui::DragFloat2("##RGClamp", cl, 0.02f)) { sel.ClampMin = cl[0]; sel.ClampMax = cl[1]; dirty = true; }
                EditorWidgets::PropertyRow("Cone Deg");
                dirty |= ImGui::DragFloat("##RGCone", &sel.ConeAngleDegrees, 0.5f, 1.0f, 180.0f);
                EditorWidgets::PropertyRow("Stiff / Damp");
                float sd[2] = { sel.SpringStiffness, sel.SpringDamping };
                if (ImGui::DragFloat2("##RGSpring", sd, 1.0f, 0.0f, 2000.0f)) { sel.SpringStiffness = sd[0]; sel.SpringDamping = sd[1]; dirty = true; }
                EditorWidgets::PropertyRow("Iterations");
                int iters = static_cast<int>(sel.Iterations);
                if (ImGui::DragInt("##RGIters", &iters, 1, 1, 64)) { sel.Iterations = static_cast<uint32_t>(std::max(1, iters)); dirty = true; }
                EditorWidgets::PropertyRow("Vec A");
                dirty |= ImGui::DragFloat3("##RGVecA", &sel.VecA.x, 0.01f);
                EditorWidgets::PropertyRow("Vec B");
                dirty |= ImGui::DragFloat3("##RGVecB", &sel.VecB.x, 0.01f);
                EditorWidgets::PropertyRow("Vec C");
                dirty |= ImGui::DragFloat3("##RGVecC", &sel.VecC.x, 0.01f);
                dirty |= DrawEulerQuatRow("Quat A", "##RGQuatA", sel.QuatA);
                dirty |= DrawEulerQuatRow("Quat B", "##RGQuatB", sel.QuatB);

                char tgtBuf[128]{};
                std::snprintf(tgtBuf, sizeof(tgtBuf), "%s", sel.TargetName.c_str());
                EditorWidgets::PropertyRow("Target / Curve");
                if (ImGui::InputText("##RGTarget", tgtBuf, sizeof(tgtBuf))) { sel.TargetName = tgtBuf; dirty = true; }
                EditorWidgets::PropertyRow("Allow Missing");
                dirty |= ImGui::Checkbox("##RGAllowMiss", &sel.AllowMissingOptional);
                EditorWidgets::EndPropertyGrid();
            }

            if (ImGui::CollapsingHeader("Chain Bones")) {
                if (ImGui::SmallButton(KITE_ICON_PLUS " Add Chain Bone##RG") && m_Skeleton && m_Skeleton->GetBoneCount() > 0) {
                    sel.ChainBones.push_back(m_SelectedBoneName.empty() ? m_Skeleton->GetBones().front().Name : m_SelectedBoneName);
                    dirty = true;
                }
                for (size_t i = 0; i < sel.ChainBones.size(); ++i) {
                    ImGui::PushID(static_cast<int>(i));
                    dirty |= DrawBoneCombo("##CB", sel.ChainBones[i], m_Skeleton.get());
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
            if (dirty) m_RigGraphDoc.MarkDirty();
            EditorWidgets::EndComponentCard();
        } else {
            EditorWidgets::DrawEmptyState(EditorIconId::Joint, "Nothing Selected",
                "Select a Control, Null Space, or RigGraph node to inspect and edit its properties.");
        }

        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    void AnimationStudioPanel::RenderRigGraphMode(float height) {
        const float totalW = std::max(320.0f, ImGui::GetContentRegionAvail().x);
        const float hierW = std::clamp(totalW * 0.20f, 170.0f, 240.0f);
        const float inspW = std::clamp(totalW * 0.26f, 220.0f, 320.0f);
        const float gap = 6.0f;
        const float canvasW = std::max(160.0f, totalW - hierW - inspW - gap * 2.0f);

        RenderRigHierarchyPane(hierW, height);
        ImGui::SameLine(0.0f, gap);
        RenderRigGraphCanvasPane(canvasW, height);
        ImGui::SameLine(0.0f, gap);
        RenderRigGraphInspectorPane(inspW, height);
    }

} // namespace Kite
