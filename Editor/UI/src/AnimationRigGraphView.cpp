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
        }
        return "MathScalar";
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
        m_CompiledPreviewRigGraph.reset();
        m_RigGraphCompileError.clear();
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
        bool ok = m_RigGraphDoc.Modify("Add RigGraph Node", [&](RigGraphDefinition& def) {
            if (item.Id.empty()) item.Id = "rig_node_" + std::to_string(def.Nodes.size() + 1);
            for (const auto& ex : def.Nodes) {
                if (ex.Id == item.Id) {
                    if (outError) *outError = "Duplicate RigGraph node Id: " + item.Id;
                    return false;
                }
            }
            def.Nodes.push_back(item);
            return true;
        }, outError);
        if (ok) {
            m_SelectedRigNodeIdx = static_cast<int>(m_RigGraphDoc.GetDefinition().Nodes.size()) - 1;
        }
        return ok;
    }

    bool AnimationStudioPanel::CompilePreviewRigGraph(std::string* outError) {
        if (outError) outError->clear();
        m_RigGraphCompileError.clear();
        if (!m_Skeleton) {
            m_RigGraphCompileError = "Skeleton rig is required to compile RigGraph.";
            if (outError) *outError = m_RigGraphCompileError;
            m_CompiledPreviewRigGraph.reset();
            return false;
        }
        std::shared_ptr<RigGraphProgram> compiled;
        if (!RigGraphProgram::Compile(m_RigGraphDoc.GetDefinition(), *m_Skeleton, compiled, &m_RigGraphCompileError)) {
            if (outError) *outError = m_RigGraphCompileError;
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

    void AnimationStudioPanel::RenderRigGraphMode(float height) {
        const float paneW = ImGui::GetContentRegionAvail().x;
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 34.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimRigGraphAuthoring", ImVec2(paneW, height), false);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(dl, panePos, ImVec2(panePos.x + paneW, panePos.y + height), kHeaderH);

        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();
        const char* hdr = "Control Rig Graph";
        const ImVec2 hSz = boldFont->CalcTextSizeA(fontSize, FLT_MAX, -1.0f, hdr);
        dl->AddText(boldFont, fontSize, ImVec2(panePos.x + 12.0f, panePos.y + (kHeaderH - hSz.y) * 0.5f),
                    EditorTheme::ToU32(EditorTheme::TextPrimary), hdr);

        ImGui::SetCursorPos(ImVec2(paneW - 140.0f, 5.0f));
        if (ImGui::SmallButton("New##RG")) NewRigGraphDocument("NewRigGraph");
        ImGui::SameLine(0.0f, 4.0f);
        if (EditorWidgets::AccentButton("Compile##RG", EditorTheme::AccentPrimary, ImVec2(72.0f, 24.0f))) {
            std::string err;
            if (!CompilePreviewRigGraph(&err)) {
                m_StatusBanner = err;
                m_StatusIsError = true;
            } else {
                m_StatusBanner = "RigGraph compiled (" + std::to_string(m_CompiledPreviewRigGraph->Ops.size()) + " ops)";
                m_StatusIsError = false;
            }
        }

        ImGui::SetCursorPos(ImVec2(10.0f, kHeaderH + 8.0f));
        ImGui::BeginChild("##AnimRigGraphBody", ImVec2(std::max(40.0f, paneW - 20.0f), std::max(40.0f, height - kHeaderH - 12.0f)), false);

        auto& rigDef = m_RigGraphDoc.GetMutableDefinition();
        const size_t opCount = rigDef.Nodes.size();
        const ImVec4 budgetCol = (opCount > 512) ? EditorTheme::WarningAmber : EditorTheme::PlayGreen;
        char opBuf[48];
        std::snprintf(opBuf, sizeof(opBuf), "%zu / %u ops", opCount, kRigGraphHardOpLimit);
        DrawStudioMetricPill("Budget", opBuf, &budgetCol);
        ImGui::Spacing();
        DrawMiniProgressBar(static_cast<float>(opCount) / static_cast<float>(std::max<uint32_t>(1u, kRigGraphHardOpLimit)), 4.0f, budgetCol);
        ImGui::Spacing();

        if (!m_RigGraphCompileError.empty()) {
            EditorWidgets::DrawValidationBadge("##RigGraphErr", EditorWidgets::ValidationSeverity::Error, m_RigGraphCompileError.c_str());
            ImGui::Spacing();
        }

        if (EditorWidgets::BeginComponentCardSvg("RigGraphPaletteCard", "Node Palette", EditorIconId::Plus, true)) {
            static const RigGraphOpCode kOps[] = {
                RigGraphOpCode::GetBoneLocal, RigGraphOpCode::GetBoneModel,
                RigGraphOpCode::SetBoneLocal, RigGraphOpCode::SetBoneModel,
                RigGraphOpCode::PropagateChildrenFK, RigGraphOpCode::AimConstraint,
                RigGraphOpCode::ParentConstraint, RigGraphOpCode::TwistDistribute,
                RigGraphOpCode::CorrectivePoseDriver, RigGraphOpCode::TwoBoneIK,
                RigGraphOpCode::FABRIK, RigGraphOpCode::FBIKPelvisConstraint,
                RigGraphOpCode::SpringStep, RigGraphOpCode::MathScalar,
                RigGraphOpCode::MathVec3, RigGraphOpCode::MathQuat,
                RigGraphOpCode::Clamp, RigGraphOpCode::Remap,
                RigGraphOpCode::CurveEval, RigGraphOpCode::WriteCurve,
                RigGraphOpCode::GetControl, RigGraphOpCode::SetControl,
                RigGraphOpCode::SpaceSwitch, RigGraphOpCode::TransformMul,
                RigGraphOpCode::TransformInverse, RigGraphOpCode::FullBodyIK
            };
            for (size_t i = 0; i < std::size(kOps); ++i) {
                if ((i % 2) != 0) ImGui::SameLine(0.0f, 4.0f);
                const std::string lbl = std::string(KITE_ICON_PLUS " ") + RigOpLabel(kOps[i]) + "##RGP";
                if (ImGui::SmallButton(lbl.c_str())) {
                    RigGraphNodeDefinition n;
                    n.OpCode = kOps[i];
                    if (m_Skeleton && m_Skeleton->GetBoneCount() > 0) {
                        n.PrimaryBone = m_SelectedBoneName.empty()
                            ? m_Skeleton->GetBones().front().Name
                            : m_SelectedBoneName;
                    }
                    AddRigGraphNode(n);
                }
            }
            EditorWidgets::EndComponentCard();
        }

        if (EditorWidgets::BeginComponentCardSvg("RigGraphNodesCard", "Graph Nodes", EditorIconId::Joint, true)) {
            if (rigDef.Nodes.empty()) {
                EditorWidgets::DrawEmptyState(EditorIconId::Joint, "No Rig Nodes", "Add a node from the palette above to build a procedural rig.");
            } else {
                for (size_t i = 0; i < rigDef.Nodes.size(); ++i) {
                    const auto& n = rigDef.Nodes[i];
                    ImGui::PushID(static_cast<int>(i));
                    const std::string itemLbl = n.Id + "  ·  " + RigOpLabel(n.OpCode);
                    if (ImGui::Selectable(itemLbl.c_str(), static_cast<int>(i) == m_SelectedRigNodeIdx)) {
                        m_SelectedRigNodeIdx = static_cast<int>(i);
                    }
                    ImGui::PopID();
                }
            }
            EditorWidgets::EndComponentCard();
        }

        if (m_SelectedRigNodeIdx >= 0 && static_cast<size_t>(m_SelectedRigNodeIdx) < rigDef.Nodes.size() &&
            EditorWidgets::BeginComponentCardSvg("RigGraphNodePropsCard", "Selected Node", EditorIconId::Settings, true)) {
            auto& sel = rigDef.Nodes[static_cast<size_t>(m_SelectedRigNodeIdx)];
            if (EditorWidgets::BeginPropertyGrid("##RGNodePropsGrid", 0.38f)) {
                char boneA[128]{}; std::snprintf(boneA, sizeof(boneA), "%s", sel.PrimaryBone.c_str());
                EditorWidgets::PropertyRow("Primary Bone");
                if (ImGui::InputText("##RGBoneA", boneA, sizeof(boneA), ImGuiInputTextFlags_EnterReturnsTrue)) {
                    sel.PrimaryBone = boneA; m_RigGraphDoc.MarkDirty();
                }
                char boneB[128]{}; std::snprintf(boneB, sizeof(boneB), "%s", sel.SecondaryBone.c_str());
                EditorWidgets::PropertyRow("Secondary Bone");
                if (ImGui::InputText("##RGBoneB", boneB, sizeof(boneB), ImGuiInputTextFlags_EnterReturnsTrue)) {
                    sel.SecondaryBone = boneB; m_RigGraphDoc.MarkDirty();
                }
                EditorWidgets::PropertyRow("Weight");
                if (EditorWidgets::CleanSliderFloat("##RGWeight", &sel.Weight, 0.0f, 1.0f, "%.2f")) m_RigGraphDoc.MarkDirty();
                EditorWidgets::PropertyRow("Allow Missing");
                if (ImGui::Checkbox("##RGAllowMiss", &sel.AllowMissingOptional)) m_RigGraphDoc.MarkDirty();
                EditorWidgets::EndPropertyGrid();
            }
            EditorWidgets::EndComponentCard();
        }

        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

} // namespace Kite
