#include "AnimationStudioInternal.hpp"
#include <Kite/ControlRigStudioPanel.hpp>

#include <cctype>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    std::string ToLowerAsciiCR(std::string_view s) {
        std::string out(s);
        std::transform(out.begin(), out.end(), out.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    }

    bool PathsEqualCR(const std::filesystem::path& a, const std::filesystem::path& b) {
        if (a.empty() || b.empty()) return false;
        std::error_code ec;
        if (std::filesystem::equivalent(a, b, ec) && !ec) return true;
        ec.clear();
        const auto ca = std::filesystem::weakly_canonical(a, ec);
        std::error_code ec2;
        const auto cb = std::filesystem::weakly_canonical(b, ec2);
        return (!ec && !ec2 && ca == cb);
    }

    void ScanMatchingAssetsCR(const std::filesystem::path& skelPath,
                              const std::string& rigSig,
                              AssetKind targetKind,
                              std::vector<std::filesystem::path>& outPaths) {
        outPaths.clear();
        std::vector<std::filesystem::path> roots;
        if (!skelPath.empty() && skelPath.has_parent_path()) {
            roots.push_back(skelPath.parent_path());
        }
        const std::filesystem::path assetsRoot = FileSystem::GetAssetDirectory();
        if (!assetsRoot.empty() && std::filesystem::exists(assetsRoot)) {
            const bool dup = std::any_of(roots.begin(), roots.end(),
                                         [&](const auto& r) { return PathsEqualCR(r, assetsRoot); });
            if (!dup) roots.push_back(assetsRoot);
        }

        std::error_code ec;
        for (const auto& root : roots) {
            if (!std::filesystem::exists(root, ec)) continue;
            for (std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec), end;
                 it != end && !ec; it.increment(ec)) {
                if (!it->is_regular_file(ec)) continue;
                const auto& p = it->path();
                if (p.extension() != ".kiteasset") continue;
                const std::string pStr = PathToUtf8(p);
                if (AssetDSL::PeekAssetKindFromFile(pStr) != targetKind) continue;

                std::string skelRef;
                std::string sig;
                if (targetKind == AssetKind::SkeletalMesh) {
                    SkeletalMeshDefinition d;
                    if (!AnimationAssetCodec::LoadSkeletalMesh(pStr, d)) continue;
                    skelRef = d.SkeletonRef;
                } else if (targetKind == AssetKind::AnimationClip) {
                    AnimationClipDefinition d;
                    if (!AnimationAssetCodec::LoadAnimationClip(pStr, d)) continue;
                    skelRef = d.SkeletonRef;
                    sig = d.CompatibilitySignature;
                } else if (targetKind == AssetKind::AnimationRigGraph) {
                    RigGraphDefinition d;
                    if (!AnimationAssetCodec::LoadRigGraph(pStr, d)) continue;
                    skelRef = d.SkeletonRef;
                    sig = d.CompatibilitySignature;
                } else {
                    continue;
                }

                const std::filesystem::path refPath = skelRef.empty() ? std::filesystem::path{} : ResolveRefToAbsolute(skelRef, pStr);
                const bool sigMatch = (targetKind != AssetKind::SkeletalMesh && !rigSig.empty() && !sig.empty() && sig == rigSig);
                const bool pathMatch = (!skelPath.empty() && !refPath.empty() && PathsEqualCR(refPath, skelPath));
                if (skelPath.empty() || sigMatch || pathMatch) {
                    const bool dup = std::any_of(outPaths.begin(), outPaths.end(),
                                                 [&](const auto& ex) { return PathsEqualCR(ex, p); });
                    if (!dup) outPaths.push_back(p);
                }
            }
        }
        std::sort(outPaths.begin(), outPaths.end());
    }

    std::string FindFirstBoneMatching(const Skeleton& skel, const std::vector<std::string_view>& candidates) {
        for (std::string_view cand : candidates) {
            const std::string candLo = ToLowerAsciiCR(cand);
            for (const auto& b : skel.GetBones()) {
                if (ToLowerAsciiCR(b.Name) == candLo) return b.Name;
            }
        }
        for (std::string_view cand : candidates) {
            const std::string candLo = ToLowerAsciiCR(cand);
            for (const auto& b : skel.GetBones()) {
                if (ToLowerAsciiCR(b.Name).find(candLo) != std::string::npos) return b.Name;
            }
        }
        return {};
    }

} // namespace

    ControlRigStudioPanel::ControlRigStudioPanel() {
        m_Document.NewDocument("NewControlRig");
        m_PreviewViewport.SetDebugLineProvider([this](std::vector<RenderDebugLine>& outLines) {
            if (!m_ShowControlGizmos) return;
            AppendRigGraphConstraintGizmos(outLines);
            AppendRigControlShapeGizmos(outLines);
        });
    }

    ControlRigStudioPanel::~ControlRigStudioPanel() {
        Shutdown();
    }

    void ControlRigStudioPanel::InitRHI(ImGuiLayer* imguiLayer) {
        m_PreviewViewport.InitRHI(imguiLayer, "ControlRigStudioPreview");
    }

    void ControlRigStudioPanel::SetSceneContext(Scene* scene, const SceneSerializerContext* serializerContext) {
        m_HostScene = scene;
        m_SerializerContext = serializerContext;
    }

    void ControlRigStudioPanel::SetSceneRenderSettings(const SceneRenderSettings& settings) {
        m_PreviewViewport.SetSceneRenderSettings(settings);
    }

    void ControlRigStudioPanel::Shutdown() {
        m_PreviewViewport.Shutdown();
    }

    void ControlRigStudioPanel::TickBackground() {
        ++m_BackgroundTickCount;
        if (m_PreviewViewport.IsAllocated()) {
            m_PreviewViewport.ReleaseResources();
        }
    }

    void ControlRigStudioPanel::DiscoverAllSkeletonPaths() {
        m_AllSkeletonPaths.clear();
        const std::filesystem::path assetsRoot = FileSystem::GetAssetDirectory();
        if (assetsRoot.empty()) return;
        std::error_code ec;
        if (!std::filesystem::exists(assetsRoot, ec)) return;
        for (std::filesystem::recursive_directory_iterator it(assetsRoot, std::filesystem::directory_options::skip_permission_denied, ec), end;
             it != end && !ec; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            if (it->path().extension() != ".kiteasset") continue;
            if (AssetDSL::PeekAssetKindFromFile(PathToUtf8(it->path())) == AssetKind::Skeleton) {
                m_AllSkeletonPaths.push_back(it->path());
            }
        }
        std::sort(m_AllSkeletonPaths.begin(), m_AllSkeletonPaths.end());
    }

    void ControlRigStudioPanel::RefreshCompatibleAssets() {
        ScanMatchingAssetsCR(m_SkeletonPath, m_RigSignature, AssetKind::SkeletalMesh, m_CompatibleMeshPaths);
        ScanMatchingAssetsCR(m_SkeletonPath, m_RigSignature, AssetKind::AnimationClip, m_CompatibleClipPaths);
        ScanMatchingAssetsCR(m_SkeletonPath, m_RigSignature, AssetKind::AnimationRigGraph, m_DiscoveredRigGraphPaths);
        DiscoverAllSkeletonPaths();
    }

    bool ControlRigStudioPanel::SetTargetSkeletonPath(const std::filesystem::path& skelPath, std::string* outError) {
        if (outError) outError->clear();
        const std::filesystem::path resolved = skelPath.is_absolute() ? skelPath : FileSystem::ResolveAssetPath(skelPath);
        SkeletonDefinition def;
        std::string err;
        if (!AnimationAssetCodec::LoadSkeleton(PathToUtf8(resolved), def, &err)) {
            if (outError) *outError = err;
            m_StatusMessage = err.empty() ? "Failed loading skeleton" : err;
            m_StatusIsError = true;
            return false;
        }
        auto skel = BuildAnimationSkeleton(def, &err);
        if (!skel) {
            if (outError) *outError = err;
            m_StatusMessage = err.empty() ? "Invalid skeleton definition" : err;
            m_StatusIsError = true;
            return false;
        }

        const bool changed = !m_Skeleton || !PathsEqualCR(m_SkeletonPath, resolved);
        m_SkeletonPath = resolved;
        m_SkeletonDef = std::move(def);
        m_Skeleton = std::move(skel);
        m_RigSignature = m_SkeletonDef.CompatibilitySignature;
        m_PreviewViewport.SetSkeleton(m_Skeleton, m_SkeletonPath);

        RefreshCompatibleAssets();
        if (changed || m_PreviewMeshPath.empty()) {
            m_PreviewMeshPath = m_CompatibleMeshPaths.empty() ? std::filesystem::path{} : m_CompatibleMeshPaths.front();
            m_PreviewViewport.SetMeshPath(m_PreviewMeshPath);
        }
        if (m_HasExplicitDocument) {
            CompilePreviewRigGraph();
        }
        UpdatePreviewPose();
        m_StatusMessage = "Target Skeleton: " + m_SkeletonDef.Name;
        m_StatusIsError = false;
        return true;
    }

    void ControlRigStudioPanel::SetPreviewMeshPath(const std::filesystem::path& meshPath) {
        m_PreviewMeshPath = meshPath;
        m_PreviewViewport.SetMeshPath(meshPath);
    }

    void ControlRigStudioPanel::LoadSkeletonFromReference(const std::string& skeletonRef, const std::string& ownerPath) {
        if (skeletonRef.empty()) return;
        const std::filesystem::path resolved = ResolveRefToAbsolute(skeletonRef, ownerPath);
        if (resolved.empty()) return;
        std::string err;
        SetTargetSkeletonPath(resolved, &err);
    }

    void ControlRigStudioPanel::NewDocument(const std::string& name) {
        std::string skelRef;
        if (!m_SkeletonPath.empty()) {
            if (!FileSystem::MakeAssetReference(m_SkeletonPath, skelRef)) {
                skelRef = PathToUtf8(m_SkeletonPath);
            }
        }
        m_Document.NewDocument(name.empty() ? "NewControlRig" : name, skelRef, !m_SkeletonPath.empty() ? m_RigSignature : "");
        m_FilePath.clear();
        m_HasExplicitDocument = true;
        m_SelectedRigNodeIdx = -1;
        m_SelectedRigControlName.clear();
        m_SelectedRigNullName.clear();
        m_CompiledRigGraph.reset();
        m_CompileError.clear();
        m_ErrorNodeId.clear();
        m_HasEvaluatedPose = false;
        m_ControlPoseUndoStack.clear();
        m_ControlPoseRedoStack.clear();
        m_RigSequence = {};
        if (m_Skeleton) {
            CompilePreviewRigGraph();
            UpdatePreviewPose();
        }
        m_StatusMessage = "Created Control Rig: " + m_Document.GetDefinition().Name;
        m_StatusIsError = false;
    }

    bool ControlRigStudioPanel::NewStarterHumanoidIKRig(const std::string& name, std::string* outError) {
        if (!m_Skeleton || m_Skeleton->GetBoneCount() == 0) {
            const std::string err = "Select a Target Skeleton before creating a Starter Humanoid IK Rig.";
            if (outError) *outError = err;
            m_StatusMessage = err;
            m_StatusIsError = true;
            return false;
        }

        NewDocument(name.empty() ? "StarterHumanoidIKRig" : name);
        bool addedAnyChain = false;

        // Pelvis / Root base control
        const std::string pelvis = FindFirstBoneMatching(*m_Skeleton, { "pelvis", "hips", "root" });
        if (!pelvis.empty()) {
            CreateRigControlFromBone(pelvis);
        }

        auto tryLimb = [&](const char* label,
                           const std::vector<std::string_view>& rootCands,
                           const std::vector<std::string_view>& midCands,
                           const std::vector<std::string_view>& endCands) {
            const std::string r = FindFirstBoneMatching(*m_Skeleton, rootCands);
            const std::string m = FindFirstBoneMatching(*m_Skeleton, midCands);
            const std::string e = FindFirstBoneMatching(*m_Skeleton, endCands);
            if (!r.empty() && !m.empty() && !e.empty() && r != m && m != e && r != e) {
                std::string wErr;
                if (AddTwoBoneIKChainWizard(r, m, e, label, &wErr)) {
                    addedAnyChain = true;
                }
            }
        };

        tryLimb("Arm_L", { "upperarm_l", "arm_l", "shoulder_l" }, { "lowerarm_l", "forearm_l", "elbow_l" }, { "hand_l", "wrist_l" });
        tryLimb("Arm_R", { "upperarm_r", "arm_r", "shoulder_r" }, { "lowerarm_r", "forearm_r", "elbow_r" }, { "hand_r", "wrist_r" });
        tryLimb("Leg_L", { "thigh_l", "upleg_l" }, { "calf_l", "shin_l", "leg_l" }, { "foot_l", "ankle_l" });
        tryLimb("Leg_R", { "thigh_r", "upleg_r" }, { "calf_r", "shin_r", "leg_r" }, { "foot_r", "ankle_r" });

        const std::string head = FindFirstBoneMatching(*m_Skeleton, { "head" });
        if (!head.empty()) {
            std::string aimErr;
            if (AddAimConstraintWizard(head, "Head", &aimErr)) {
                addedAnyChain = true;
            }
        }

        // Synthetic fallback when skeleton has no standard humanoid limbs
        if (!addedAnyChain && m_Skeleton->GetBoneCount() > 1) {
            const std::string& leaf = m_Skeleton->GetBones().back().Name;
            CreateRigControlFromBone(leaf);
            const std::string ctrlName = m_SelectedRigControlName;
            RigGraphNodeDefinition getNode;
            getNode.Id = "get_starter_leaf";
            getNode.OpCode = RigGraphOpCode::GetControl;
            getNode.ControlName = ctrlName;
            AddRigGraphNode(getNode);
            RigGraphNodeDefinition setNode;
            setNode.Id = "set_starter_leaf";
            setNode.OpCode = RigGraphOpCode::SetBoneModel;
            setNode.PrimaryBone = leaf;
            setNode.InputNodeIds.push_back(getNode.Id);
            AddRigGraphNode(setNode);
        }

        CompilePreviewRigGraph(outError);
        UpdatePreviewPose();
        m_StatusMessage = "Created Starter Humanoid IK Rig (" +
                          std::to_string(m_Document.GetDefinition().Controls.size()) + " controls, " +
                          std::to_string(m_Document.GetDefinition().Nodes.size()) + " nodes)";
        m_StatusIsError = false;
        return true;
    }

    bool ControlRigStudioPanel::OpenAsset(const std::filesystem::path& path, std::string* outError) {
        if (outError) outError->clear();
        const std::filesystem::path resolved = path.is_absolute() ? path : FileSystem::ResolveAssetPath(path);
        const std::string resolvedStr = PathToUtf8(resolved);
        const AssetKind kind = AssetDSL::PeekAssetKindFromFile(resolvedStr);

        if (kind == AssetKind::Skeleton) {
            return SetTargetSkeletonPath(resolved, outError);
        }
        if (kind != AssetKind::AnimationRigGraph) {
            const std::string err = "Control Rig Studio expects an AnimationRigGraph or Skeleton asset: " + resolvedStr;
            if (outError) *outError = err;
            m_StatusMessage = err;
            m_StatusIsError = true;
            return false;
        }

        RigGraphDefinition def;
        std::string err;
        if (!AnimationAssetCodec::LoadRigGraph(resolvedStr, def, &err)) {
            if (outError) *outError = err;
            m_StatusMessage = err.empty() ? "Failed loading RigGraph" : err;
            m_StatusIsError = true;
            return false;
        }

        m_Document.LoadDefinition(std::move(def), resolvedStr);
        m_FilePath = resolved;
        m_HasExplicitDocument = true;
        m_SelectedRigNodeIdx = m_Document.GetDefinition().Nodes.empty() ? -1 : 0;
        m_SelectedRigControlName.clear();
        m_SelectedRigNullName.clear();
        m_ControlPoseUndoStack.clear();
        m_ControlPoseRedoStack.clear();
        LoadSkeletonFromReference(m_Document.GetDefinition().SkeletonRef, resolvedStr);
        CompilePreviewRigGraph();
        UpdatePreviewPose();
        m_StatusMessage = "Opened Control Rig: " + m_Document.GetDefinition().Name;
        m_StatusIsError = false;
        return true;
    }

    std::optional<std::filesystem::path> ControlRigStudioPanel::GetCurrentPath() const {
        if (m_FilePath.empty()) return std::nullopt;
        return m_FilePath;
    }

    std::string ControlRigStudioPanel::GetWorkspaceTitle() const {
        if (m_HasExplicitDocument && !m_Document.GetDefinition().Name.empty()) {
            return m_Document.GetDefinition().Name;
        }
        if (!m_FilePath.empty()) {
            return PathToUtf8(m_FilePath.stem());
        }
        return "Control Rig Studio";
    }

    bool ControlRigStudioPanel::SaveDocument(std::string* outError) {
        if (!m_HasExplicitDocument || m_FilePath.empty()) {
            const std::string msg = "No file path assigned to Control Rig document; use Save As.";
            if (outError) *outError = msg;
            m_StatusMessage = msg;
            m_StatusIsError = true;
            return false;
        }
        return SaveDocumentAs(m_FilePath, outError);
    }

    bool ControlRigStudioPanel::SaveDocumentAs(const std::filesystem::path& path, std::string* outError) {
        std::string err;
        if (!AnimationAssetCodec::SaveRigGraph(PathToUtf8(path), m_Document.GetDefinition(), &err)) {
            if (outError) *outError = err;
            m_StatusMessage = err.empty() ? "Failed saving Control Rig" : err;
            m_StatusIsError = true;
            return false;
        }
        m_FilePath = path;
        m_HasExplicitDocument = true;
        m_Document.MarkSaved(PathToUtf8(path));
        AssetManager::GetOrCreateMetadata(path);
        RefreshCompatibleAssets();
        if (m_OnPublished) m_OnPublished(path);
        m_StatusMessage = "Saved Control Rig: " + m_Document.GetDefinition().Name;
        m_StatusIsError = false;
        return true;
    }

    bool ControlRigStudioPanel::DiscardChanges(std::string* outError) {
        if (m_FilePath.empty()) {
            NewDocument("NewControlRig");
            return true;
        }
        return OpenAsset(m_FilePath, outError);
    }

    void ControlRigStudioPanel::RelocateCleanDocument(const std::filesystem::path& newPath) {
        if (IsDirty() || newPath.empty()) return;
        m_FilePath = newPath;
        m_Document.MarkSaved(PathToUtf8(newPath));
    }

    bool ControlRigStudioPanel::CompilePreviewRigGraph(std::string* outError) {
        if (outError) outError->clear();
        m_CompileError.clear();
        m_ErrorNodeId.clear();
        if (!m_Skeleton) {
            m_CompileError = "Skeleton rig is required to compile RigGraph.";
            if (outError) *outError = m_CompileError;
            m_CompiledRigGraph.reset();
            return false;
        }
        std::shared_ptr<RigGraphProgram> compiled;
        if (!RigGraphProgram::Compile(m_Document.GetDefinition(), *m_Skeleton, compiled, &m_CompileError)) {
            if (outError) *outError = m_CompileError;
            const size_t q1 = m_CompileError.find('\'');
            if (q1 != std::string::npos) {
                const size_t q2 = m_CompileError.find('\'', q1 + 1);
                if (q2 != std::string::npos) {
                    m_ErrorNodeId = m_CompileError.substr(q1 + 1, q2 - q1 - 1);
                }
            }
            m_CompiledRigGraph.reset();
            return false;
        }
        m_CompiledRigGraph = std::move(compiled);
        if (m_ControlState.Values.size() != m_CompiledRigGraph->Controls.size()) {
            m_ControlState.InitializeFromProgram(*m_CompiledRigGraph);
        }
        return true;
    }

    bool ControlRigStudioPanel::UpdatePreviewPose() {
        if (!m_Skeleton || m_Skeleton->GetBoneCount() == 0) {
            m_HasEvaluatedPose = false;
            return false;
        }
        m_EvaluatedPose.Transforms.resize(m_Skeleton->GetBoneCount());
        m_EvaluatedPose.InitFromSkeletonBindPose(*m_Skeleton);

        if (m_CompiledRigGraph) {
            if (m_ControlState.Values.size() != m_CompiledRigGraph->Controls.size()) {
                m_ControlState.InitializeFromProgram(*m_CompiledRigGraph);
            }
            RigGraphExecutionContext rgCtx;
            rgCtx.FixedDt = 1.0f / 60.0f;
            rgCtx.ControlState = &m_ControlState;
            rgCtx.ReadOnlyControlState = &m_ControlState;
            RigGraphVM::Execute(*m_CompiledRigGraph, *m_Skeleton, m_EvaluatedPose,
                                m_RigGraphScratch, rgCtx, &m_CompileError);
        }

        m_EvaluatedPose.ComputeGlobalMatrices(*m_Skeleton, m_EvaluatedGlobals);
        m_HasEvaluatedPose = true;

        Scene* scene = m_PreviewViewport.GetScene();
        Entity actor = m_PreviewViewport.GetActor();
        if (scene && actor && actor.HasComponent<AnimatorComponent>()) {
            auto& ac = actor.GetComponent<AnimatorComponent>();
            if (ac.AnimatorInstance) {
                const AnimationPose& evaluated = m_EvaluatedPose;
                ac.AnimatorInstance->ApplyPostEvaluationModifier(
                    [&](AnimationPose& pose, const Skeleton&, const std::vector<size_t>&) {
                        if (pose.Transforms.size() != evaluated.Transforms.size()) return false;
                        pose.Transforms = evaluated.Transforms;
                        return true;
                    });
                ac.HasPresentationHistory = false;
                ++ac.ExecutedPoseEvalCount;
            }
        }
        m_PreviewViewport.SyncSocketProp(m_EvaluatedGlobals);
        return true;
    }

    std::vector<glm::mat4> ControlRigStudioPanel::GetCurrentPreviewGlobalMatrices() const {
        if (m_HasEvaluatedPose && m_Skeleton && m_EvaluatedGlobals.size() == m_Skeleton->GetBoneCount()) {
            return m_EvaluatedGlobals;
        }
        std::vector<glm::mat4> globals;
        if (m_Skeleton) m_Skeleton->ComputeBindPoseGlobalTransforms(globals);
        return globals;
    }

    void ControlRigStudioPanel::SetPreviewTimeSeconds(float timeSeconds) {
        const float dur = std::max(0.05f, m_RigSequence.Duration);
        m_PreviewTimeSeconds = std::clamp(timeSeconds, 0.0f, dur);
        if (m_CompiledRigGraph && !m_RigSequence.Tracks.empty()) {
            m_RigSequence.SampleAtTime(m_PreviewTimeSeconds, *m_CompiledRigGraph, m_ControlState);
            UpdatePreviewPose();
        }
    }

    void ControlRigStudioPanel::AdvancePlayback(float dt) {
        if (!m_Playing) return;
        const float dur = std::max(0.05f, m_RigSequence.Duration);
        float next = m_PreviewTimeSeconds + dt;
        if (next > dur) {
            if (m_Looping) next = std::fmod(next, dur);
            else { next = dur; m_Playing = false; }
        }
        SetPreviewTimeSeconds(next);
    }

    std::filesystem::path ControlRigStudioPanel::ComputeDefaultBakePath() const {
        const std::string clipName = m_Document.GetDefinition().Name + "_Baked.kiteasset";
        if (!m_FilePath.empty()) return m_FilePath.parent_path() / clipName;
        if (!m_SkeletonPath.empty()) return m_SkeletonPath.parent_path() / clipName;
        return FileSystem::GetAssetDirectory() / clipName;
    }

    void ControlRigStudioPanel::RenderTopToolbar(float width) {
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        constexpr float kBarH = 38.0f;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(dl, pos, ImVec2(pos.x + width, pos.y + kBarH), 0.0f);

        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        const std::string skelLabel = m_Skeleton ? m_SkeletonDef.Name : "No Skeleton";
        const std::string rigLabel = m_HasExplicitDocument ? (GetWorkspaceTitle() + (IsDirty() ? "*" : "")) : "No Control Rig";
        const std::string crumb = skelLabel + "  /  " + rigLabel;
        dl->AddText(boldFont, ImGui::GetFontSize(), ImVec2(pos.x + 12.0f, pos.y + 10.0f),
                    EditorTheme::ToU32(EditorTheme::TextPrimary), crumb.c_str());

        const float pillX = pos.x + 12.0f + ImGui::CalcTextSize(crumb.c_str()).x + 22.0f;
        ImGui::SetCursorScreenPos(ImVec2(pillX, pos.y + 8.0f));
        if (!m_HasExplicitDocument) {
            DrawStudioMetricPill("State", "Empty");
        } else if (!m_CompileError.empty()) {
            DrawStudioMetricPill("Compile", "Error", &EditorTheme::ErrorRed);
        } else if (m_CompiledRigGraph) {
            char opBuf[32];
            std::snprintf(opBuf, sizeof(opBuf), "%zu ops", m_CompiledRigGraph->Ops.size());
            DrawStudioMetricPill("Compiled", opBuf, &EditorTheme::PlayGreen);
        } else {
            DrawStudioMetricPill("Compile", "Pending", &EditorTheme::WarningAmber);
        }

        // Right-aligned actions
        const float actionsW = 415.0f;
        ImGui::SetCursorScreenPos(ImVec2(std::max(pillX + 120.0f, pos.x + width - actionsW), pos.y + 7.0f));
        ImGui::BeginDisabled(!m_HasExplicitDocument || !m_Document.CanUndo());
        if (ImGui::SmallButton("Undo##CRTop")) {
            m_Document.Undo();
            CompilePreviewRigGraph();
            UpdatePreviewPose();
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::BeginDisabled(!m_HasExplicitDocument || !m_Document.CanRedo());
        if (ImGui::SmallButton("Redo##CRTop")) {
            m_Document.Redo();
            CompilePreviewRigGraph();
            UpdatePreviewPose();
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::BeginDisabled(!m_HasExplicitDocument);
        if (ImGui::SmallButton("Save##CRTop")) {
            std::string err;
            if (!SaveDocument(&err)) {
                m_StatusMessage = err;
                m_StatusIsError = true;
            }
        }
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::SmallButton("Compile##CRTop")) {
            std::string err;
            if (CompilePreviewRigGraph(&err)) {
                UpdatePreviewPose();
                m_StatusMessage = "Compiled Control Rig (" + std::to_string(m_CompiledRigGraph->Ops.size()) + " ops)";
                m_StatusIsError = false;
            } else {
                m_StatusMessage = err;
                m_StatusIsError = true;
            }
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (EditorWidgets::AccentButton("Bake & Open##CRTop", EditorTheme::AccentPrimary, ImVec2(110.0f, 24.0f))) {
            RigBakeOptions opts;
            opts.ClipName = m_Document.GetDefinition().Name + "_Baked";
            opts.SkeletonRef = m_Document.GetDefinition().SkeletonRef;
            std::string err;
            if (!BakeAndOpenInAnimationStudio(ComputeDefaultBakePath(), opts, &err)) {
                m_StatusMessage = err;
                m_StatusIsError = true;
            }
        }
        ImGui::EndDisabled();

        ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + kBarH + 6.0f));
    }

    void ControlRigStudioPanel::RenderGuidedEmptyState(float width, float height) {
        if (m_AllSkeletonPaths.empty()) DiscoverAllSkeletonPaths();
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##CREmptyState", ImVec2(width, height), false);
        DrawStudioPaneShell(ImGui::GetWindowDrawList(), pos, ImVec2(pos.x + width, pos.y + height), 0.0f);

        const float cardW = std::min(560.0f, width - 48.0f);
        ImGui::SetCursorPos(ImVec2((width - cardW) * 0.5f, std::max(36.0f, (height - 340.0f) * 0.35f)));
        ImGui::BeginGroup();
        ImGui::TextColored(EditorTheme::AccentPrimary, "Control Rig Studio");
        ImGui::TextDisabled("Create an interactive FK/IK/Aim rig or open an existing RigGraph asset.");
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        ImGui::TextUnformatted("Target Skeleton");
        const std::string curSkelLabel = m_Skeleton ? (m_SkeletonDef.Name + " (" + PathToUtf8(m_SkeletonPath.filename()) + ")")
                                                    : "<Select Skeleton>";
        ImGui::SetNextItemWidth(cardW);
        if (ImGui::BeginCombo("##CRTargetSkelCombo", curSkelLabel.c_str())) {
            for (const auto& sp : m_AllSkeletonPaths) {
                const bool sel = PathsEqualCR(sp, m_SkeletonPath);
                if (ImGui::Selectable(PathToUtf8(sp.filename()).c_str(), sel)) {
                    SetTargetSkeletonPath(sp);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::Spacing();

        ImGui::BeginDisabled(!m_Skeleton);
        if (EditorWidgets::AccentButton("+ Starter Humanoid IK Rig##CRStart", EditorTheme::AccentPrimary, ImVec2(230.0f, 30.0f))) {
            NewStarterHumanoidIKRig(m_Skeleton ? (m_SkeletonDef.Name + "_ControlRig") : "StarterHumanoidIKRig");
        }
        ImGui::SameLine(0.0f, 8.0f);
        if (ImGui::Button("+ Blank Control Rig##CRBlank", ImVec2(170.0f, 30.0f))) {
            NewDocument(m_Skeleton ? (m_SkeletonDef.Name + "_ControlRig") : "NewControlRig");
        }
        ImGui::EndDisabled();

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::TextUnformatted("Existing Control Rigs");
        if (m_DiscoveredRigGraphPaths.empty()) {
            ImGui::TextDisabled("No matching AnimationRigGraph assets found.");
        } else {
            for (const auto& p : m_DiscoveredRigGraphPaths) {
                if (ImGui::Selectable(PathToUtf8(p.filename()).c_str(), false, 0, ImVec2(cardW, 0.0f))) {
                    OpenAsset(p);
                    break;
                }
            }
        }
        ImGui::EndGroup();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    void ControlRigStudioPanel::RenderViewportPane(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kBarH = 30.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##CRViewportPane", ImVec2(width, height), false);
        DrawStudioPaneShell(ImGui::GetWindowDrawList(), panePos, ImVec2(panePos.x + width, panePos.y + height), kBarH);

        // Pose tools bar
        ImGui::SetCursorPos(ImVec2(8.0f, 4.0f));
        if (EditorWidgets::SegmentedTextButton("##CRGizT", nullptr, "W Move", m_RigGizmoOperation == 0, "Translate Control (W)", 58.0f)) m_RigGizmoOperation = 0;
        ImGui::SameLine(0.0f, 2.0f);
        if (EditorWidgets::SegmentedTextButton("##CRGizR", nullptr, "E Rot", m_RigGizmoOperation == 1, "Rotate Control (E)", 50.0f)) m_RigGizmoOperation = 1;
        ImGui::SameLine(0.0f, 2.0f);
        if (EditorWidgets::SegmentedTextButton("##CRGizS", nullptr, "R Scale", m_RigGizmoOperation == 2, "Scale Control (R)", 56.0f)) m_RigGizmoOperation = 2;
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::SmallButton(m_RigGizmoWorldSpace ? "World (X)" : "Local (X)")) m_RigGizmoWorldSpace = !m_RigGizmoWorldSpace;
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::SmallButton("Reset")) ResetSelectedRigControl();
        ImGui::SameLine(0.0f, 2.0f);
        if (ImGui::SmallButton("Reset All")) ResetAllRigControls();
        ImGui::SameLine(0.0f, 2.0f);
        if (ImGui::SmallButton("Mirror L/R")) MirrorRigControlPose();
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::Checkbox("Gizmos", &m_ShowControlGizmos);

        ImGui::SetCursorPos(ImVec2(2.0f, kBarH + 2.0f));
        const float vpW = std::max(64.0f, width - 4.0f);
        const float vpH = std::max(64.0f, height - kBarH - 4.0f);
        const std::vector<glm::mat4> globals = GetCurrentPreviewGlobalMatrices();
        std::vector<RenderDebugLine> extraLines;
        if (m_ShowControlGizmos) {
            AppendRigGraphConstraintGizmos(extraLines);
            AppendRigControlShapeGizmos(extraLines);
        }

        const ImVec2 imgMin = ImGui::GetCursorScreenPos();
        const ImVec2 imgMax(imgMin.x + vpW, imgMin.y + vpH);
        const float aspect = vpW / std::max(1.0f, vpH);
        const PerspectiveCamera cam = m_PreviewViewport.BuildCamera(aspect);

        bool gizmoHovered = false;
        DrawRigControlImGuizmo(ImGui::GetWindowDrawList(), imgMin, imgMax, cam, gizmoHovered);

        m_PreviewViewport.RenderViewportPane(
            "##CRPreviewImg", vpW, vpH, globals, extraLines,
            m_SelectedBoneName, m_HoveredBoneName, true, {}, gizmoHovered);

        // Click-to-pick control shapes in viewport
        if (!gizmoHovered && ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyAlt) {
            const ImVec2 mp = ImGui::GetMousePos();
            const float nx = (mp.x - imgMin.x) / std::max(1.0f, vpW);
            const float ny = (mp.y - imgMin.y) / std::max(1.0f, vpH);
            PickAndSelectPreviewControlAtNormalized(nx, ny, 20.0f);
        }

        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    void ControlRigStudioPanel::RenderWorkspaceContents() {
        AdvancePlayback(ImGui::GetIO().DeltaTime);
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float totalW = std::max(320.0f, avail.x);
        const float totalH = std::max(240.0f, avail.y);

        RenderTopToolbar(totalW);
        const float bodyH = std::max(160.0f, totalH - 44.0f);

        if (!m_HasExplicitDocument) {
            RenderGuidedEmptyState(totalW, bodyH);
            return;
        }

        constexpr float kGap = 6.0f;
        const float hierW = std::clamp(totalW * m_LeftPaneRatio, 180.0f, 280.0f);
        const float inspW = std::clamp(totalW * m_RightPaneRatio, 230.0f, 340.0f);
        const float centerW = std::max(220.0f, totalW - hierW - inspW - kGap * 2.0f);

        RenderHierarchyPane(hierW, bodyH);
        ImGui::SameLine(0.0f, kGap);

        ImGui::BeginGroup();
        const float vpH = std::max(120.0f, (bodyH - 8.0f) * m_ViewportSplitRatio);
        RenderViewportPane(centerW, vpH);
        DrawHorizontalSplitter("##CRCenterSplit", m_ViewportSplitRatio, bodyH, 120.0f, 120.0f, centerW);
        const float drawerH = std::max(120.0f, bodyH - vpH - 8.0f);
        RenderBottomDrawerPane(centerW, drawerH);
        ImGui::EndGroup();

        ImGui::SameLine(0.0f, kGap);
        RenderInspectorPane(inspW, bodyH);
    }

    void ControlRigStudioPanel::RenderWorkspaceView(const ImVec2& pos, const ImVec2& size, std::string_view windowID) {
        m_IsOpen = true;
        std::string title = "##ControlRigStudioWorkspace";
        if (!windowID.empty()) {
            title.push_back('_');
            title.append(windowID);
        }
        ImGui::SetNextWindowPos(pos);
        ImGui::SetNextWindowSize(ImVec2(std::max(1.0f, size.x), std::max(1.0f, size.y)));
        if (const ImGuiViewport* mainVp = ImGui::GetMainViewport()) {
            ImGui::SetNextWindowViewport(mainVp->ID);
        }
        const ImGuiWindowFlags flags =
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus |
            ImGuiWindowFlags_NoSavedSettings;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, EditorTheme::BgVoid);
        if (ImGui::Begin(title.c_str(), nullptr, flags)) {
            RenderWorkspaceContents();
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(3);
    }

    // ---- Temporary stubs replaced by ControlRigHierarchyView/Gizmos/GraphCanvas/Inspector/Timeline (C0.2 & C1.1) ----
    bool ControlRigStudioPanel::AddRigControl(const RigControlDefinition&, std::string*) { return false; }
    bool ControlRigStudioPanel::CreateRigControlFromBone(const std::string&, std::string*) { return false; }
    bool ControlRigStudioPanel::RemoveRigControl(const std::string&, std::string*) { return false; }
    bool ControlRigStudioPanel::AddRigNull(const RigNullDefinition&, std::string*) { return false; }
    bool ControlRigStudioPanel::RemoveRigNull(const std::string&, std::string*) { return false; }
    bool ControlRigStudioPanel::MirrorRigControlDefinition(const std::string&, std::string*) { return false; }
    bool ControlRigStudioPanel::AddTwoBoneIKChainWizard(const std::string&, const std::string&, const std::string&, const std::string&, std::string*) { return false; }
    bool ControlRigStudioPanel::AddAimConstraintWizard(const std::string&, const std::string&, std::string*) { return false; }
    bool ControlRigStudioPanel::AddRigGraphNode(const RigGraphNodeDefinition&, std::string*) { return false; }
    bool ControlRigStudioPanel::RemoveRigGraphNode(const std::string&, bool, std::string*) { return false; }
    bool ControlRigStudioPanel::ConnectRigGraphNodes(const std::string&, const std::string&, bool, std::string*) { return false; }
    bool ControlRigStudioPanel::DisconnectRigGraphInput(const std::string&, const std::string&, bool) { return false; }
    NodeCanvasModel ControlRigStudioPanel::BuildRigGraphCanvasModel() const { return {}; }
    void ControlRigStudioPanel::AppendRigGraphConstraintGizmos(std::vector<RenderDebugLine>&) const {}
    void ControlRigStudioPanel::AppendRigControlShapeGizmos(std::vector<RenderDebugLine>&) const {}
    bool ControlRigStudioPanel::ProjectControlToNormalized(const std::string&, glm::vec2&) const { return false; }
    ControlRigPickResult ControlRigStudioPanel::PickPreviewControlAtNormalized(float, float, float) const { return {}; }
    bool ControlRigStudioPanel::PickAndSelectPreviewControlAtNormalized(float, float, float) { return false; }
    bool ControlRigStudioPanel::ApplyControlWorldEdit(const std::string&, const glm::mat4&) { return false; }
    void ControlRigStudioPanel::DrawRigControlImGuizmo(ImDrawList*, const ImVec2&, const ImVec2&, const PerspectiveCamera&, bool&) {}
    bool ControlRigStudioPanel::UndoRigControlPose() { return false; }
    bool ControlRigStudioPanel::RedoRigControlPose() { return false; }
    void ControlRigStudioPanel::ResetSelectedRigControl() {}
    void ControlRigStudioPanel::ResetAllRigControls() {}
    void ControlRigStudioPanel::MirrorRigControlPose() {}
    void ControlRigStudioPanel::CopyRigControlPose() {}
    bool ControlRigStudioPanel::PasteRigControlPose() { return false; }
    bool ControlRigStudioPanel::SaveRigPosePreset(const std::string&, std::string*) { return false; }
    bool ControlRigStudioPanel::ApplyRigPosePreset(const std::string&, std::string*) { return false; }
    void ControlRigStudioPanel::KeySelectedRigControl(float) {}
    void ControlRigStudioPanel::KeyAllRigControls(float) {}
    bool ControlRigStudioPanel::ImportClipToControlRig(const std::filesystem::path&, std::string*) { return false; }
    bool ControlRigStudioPanel::BakeRigSequenceToClip(const std::filesystem::path&, const RigBakeOptions&, std::string*) { return false; }
    bool ControlRigStudioPanel::BakeAndOpenInAnimationStudio(const std::filesystem::path&, const RigBakeOptions&, std::string*) { return false; }
    void ControlRigStudioPanel::RenderHierarchyPane(float width, float height) { ImGui::Dummy(ImVec2(width, height)); }
    void ControlRigStudioPanel::RenderBottomDrawerPane(float width, float height) { ImGui::Dummy(ImVec2(width, height)); }
    void ControlRigStudioPanel::RenderGraphCanvasPane(float width, float height) { ImGui::Dummy(ImVec2(width, height)); }
    void ControlRigStudioPanel::RenderSequenceTimelinePane(float width, float height) { ImGui::Dummy(ImVec2(width, height)); }
    void ControlRigStudioPanel::RenderInspectorPane(float width, float height) { ImGui::Dummy(ImVec2(width, height)); }

} // namespace Kite
