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
        m_RigGraphDef = RigGraphDefinition{};
        m_RigGraphDef.Id = GenerateAnimationId();
        m_RigGraphDef.Name = name.empty() ? "NewRigGraph" : name;
        if (!m_SkeletonPath.empty()) {
            std::string skelRef;
            if (!FileSystem::MakeAssetReference(m_SkeletonPath, skelRef)) {
                skelRef = PathToUtf8(m_SkeletonPath);
            }
            m_RigGraphDef.SkeletonRef = skelRef;
            m_RigGraphDef.CompatibilitySignature = m_RigSignature;
        }
        m_RigGraphPath.clear();
        m_RigGraphDirty = false;
        m_SelectedRigNodeIdx = -1;
        m_CompiledPreviewRigGraph.reset();
        m_RigGraphCompileError.clear();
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
        if (!AnimationAssetCodec::SaveRigGraph(PathToUtf8(path), m_RigGraphDef, &err)) {
            if (outError) *outError = err;
            m_StatusBanner = err.empty() ? "Failed saving AnimationRigGraph" : err;
            m_StatusIsError = true;
            return false;
        }
        m_RigGraphPath = path;
        m_RigGraphDirty = false;
        AssetManager::GetOrCreateMetadata(path);
        NotifyPublished(path);
        m_StatusBanner = "Saved RigGraph: " + m_RigGraphDef.Name;
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::AddRigGraphNode(const RigGraphNodeDefinition& node, std::string* outError) {
        RigGraphNodeDefinition item = node;
        if (item.Id.empty()) item.Id = "rig_node_" + std::to_string(m_RigGraphDef.Nodes.size() + 1);
        for (const auto& ex : m_RigGraphDef.Nodes) {
            if (ex.Id == item.Id) {
                if (outError) *outError = "Duplicate RigGraph node Id: " + item.Id;
                return false;
            }
        }
        m_RigGraphDef.Nodes.push_back(std::move(item));
        m_SelectedRigNodeIdx = static_cast<int>(m_RigGraphDef.Nodes.size()) - 1;
        m_RigGraphDirty = true;
        return true;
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
        if (!RigGraphProgram::Compile(m_RigGraphDef, *m_Skeleton, compiled, &m_RigGraphCompileError)) {
            if (outError) *outError = m_RigGraphCompileError;
            m_CompiledPreviewRigGraph.reset();
            return false;
        }
        m_CompiledPreviewRigGraph = std::move(compiled);
        return true;
    }

    void AnimationStudioPanel::AppendRigGraphConstraintGizmos(std::vector<RenderDebugLine>& outLines) const {
        if (!m_ShowIKAndSpringGizmos || !m_PreviewScene || !m_PreviewActor || !m_Skeleton) return;
        if (m_RigGraphDef.Nodes.empty()) return;

        const std::vector<glm::mat4> globals = GetCurrentPreviewGlobalMatrices();
        const glm::mat4 worldMat = m_PreviewScene->GetWorldTransform(m_PreviewActor);
        const float r = std::clamp(m_PreviewFocusRadius * 0.045f, 0.025f, 0.09f);

        auto jointWorldPos = [&](const std::string& boneName, glm::vec3& outPos) -> bool {
            const int idx = m_Skeleton->FindBoneIndex(boneName);
            if (idx < 0 || static_cast<size_t>(idx) >= globals.size()) return false;
            outPos = glm::vec3(worldMat * globals[static_cast<size_t>(idx)][3]);
            return true;
        };

        for (const auto& node : m_RigGraphDef.Nodes) {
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
        ImGui::BeginChild("##AnimRigGraphAuthoring", ImVec2(0.0f, height), true);
        ImGui::TextColored(EditorTheme::CatAnimation, "Control Rig Graph VM (M55)");
        ImGui::SameLine();
        if (ImGui::SmallButton("New##RG")) NewRigGraphDocument("NewRigGraph");
        ImGui::SameLine();
        if (ImGui::SmallButton("Compile##RG")) {
            std::string err;
            if (!CompilePreviewRigGraph(&err)) {
                m_StatusBanner = err;
                m_StatusIsError = true;
            } else {
                m_StatusBanner = "RigGraph compiled (" + std::to_string(m_CompiledPreviewRigGraph->Ops.size()) + " ops)";
                m_StatusIsError = false;
            }
        }

        const size_t opCount = m_RigGraphDef.Nodes.size();
        const ImVec4 budgetCol = (opCount > 512) ? EditorTheme::WarningAmber : EditorTheme::PlayGreen;
        ImGui::TextColored(budgetCol, "Ops: %zu / %u", opCount, kRigGraphHardOpLimit);
        if (!m_RigGraphCompileError.empty()) {
            ImGui::TextColored(EditorTheme::StopRed, "%s", m_RigGraphCompileError.c_str());
        }
        ImGui::Separator();

        if (ImGui::CollapsingHeader("RigGraph Node Palette", ImGuiTreeNodeFlags_DefaultOpen)) {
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
                RigGraphOpCode::CurveEval, RigGraphOpCode::WriteCurve
            };
            for (size_t i = 0; i < std::size(kOps); ++i) {
                if ((i % 3) != 0) ImGui::SameLine();
                const std::string lbl = std::string("+ ") + RigOpLabel(kOps[i]) + "##RGP";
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
        }

        ImGui::Separator();
        for (size_t i = 0; i < m_RigGraphDef.Nodes.size(); ++i) {
            const auto& n = m_RigGraphDef.Nodes[i];
            ImGui::PushID(static_cast<int>(i));
            const std::string itemLbl = "[" + std::to_string(i) + "] " + n.Id + " (" + RigOpLabel(n.OpCode) + ")";
            if (ImGui::Selectable(itemLbl.c_str(), static_cast<int>(i) == m_SelectedRigNodeIdx)) {
                m_SelectedRigNodeIdx = static_cast<int>(i);
            }
            ImGui::PopID();
        }

        if (m_SelectedRigNodeIdx >= 0 && static_cast<size_t>(m_SelectedRigNodeIdx) < m_RigGraphDef.Nodes.size()) {
            auto& sel = m_RigGraphDef.Nodes[static_cast<size_t>(m_SelectedRigNodeIdx)];
            ImGui::Separator();
            char boneA[128]{};
            std::snprintf(boneA, sizeof(boneA), "%s", sel.PrimaryBone.c_str());
            if (ImGui::InputText("Primary Bone##RG", boneA, sizeof(boneA), ImGuiInputTextFlags_EnterReturnsTrue)) {
                sel.PrimaryBone = boneA;
                m_RigGraphDirty = true;
            }
            char boneB[128]{};
            std::snprintf(boneB, sizeof(boneB), "%s", sel.SecondaryBone.c_str());
            if (ImGui::InputText("Secondary Bone##RG", boneB, sizeof(boneB), ImGuiInputTextFlags_EnterReturnsTrue)) {
                sel.SecondaryBone = boneB;
                m_RigGraphDirty = true;
            }
            m_RigGraphDirty |= ImGui::DragFloat("Weight##RG", &sel.Weight, 0.02f, 0.0f, 1.0f);
            m_RigGraphDirty |= ImGui::Checkbox("Allow Missing Optional##RG", &sel.AllowMissingOptional);
        }

        ImGui::EndChild();
    }

} // namespace Kite
