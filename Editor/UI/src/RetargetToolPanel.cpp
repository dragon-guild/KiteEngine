#include "AnimationStudioInternal.hpp"
#include <Kite/RetargetToolPanel.hpp>

#include <cmath>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    bool PathsEqualRT(const std::filesystem::path& a, const std::filesystem::path& b) {
        if (a.empty() || b.empty()) return false;
        std::error_code ec;
        if (std::filesystem::equivalent(a, b, ec) && !ec) return true;
        ec.clear();
        const auto ca = std::filesystem::weakly_canonical(a, ec);
        std::error_code ec2;
        const auto cb = std::filesystem::weakly_canonical(b, ec2);
        return (!ec && !ec2 && ca == cb);
    }

    void ScanMatchingAssetsRT(const std::filesystem::path& skelPath,
                              const std::string& rigSig,
                              AssetKind targetKind,
                              std::vector<std::filesystem::path>& outPaths) {
        outPaths.clear();
        std::vector<std::filesystem::path> roots;
        if (!skelPath.empty() && skelPath.has_parent_path()) roots.push_back(skelPath.parent_path());
        const std::filesystem::path assetsRoot = FileSystem::GetAssetDirectory();
        if (!assetsRoot.empty() && std::filesystem::exists(assetsRoot)) {
            const bool dup = std::any_of(roots.begin(), roots.end(), [&](const auto& r) { return PathsEqualRT(r, assetsRoot); });
            if (!dup) roots.push_back(assetsRoot);
        }

        std::error_code ec;
        for (const auto& root : roots) {
            if (!std::filesystem::exists(root, ec)) continue;
            for (std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec), end;
                 it != end && !ec; it.increment(ec)) {
                if (!it->is_regular_file(ec) || it->path().extension() != ".kiteasset") continue;
                const std::string pStr = PathToUtf8(it->path());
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
                } else {
                    continue;
                }

                const std::filesystem::path refPath = skelRef.empty() ? std::filesystem::path{} : ResolveRefToAbsolute(skelRef, pStr);
                const bool sigMatch = (targetKind != AssetKind::SkeletalMesh && !rigSig.empty() && !sig.empty() && sig == rigSig);
                const bool pathMatch = (!skelPath.empty() && !refPath.empty() && PathsEqualRT(refPath, skelPath));
                if (sigMatch || pathMatch) {
                    const bool dup = std::any_of(outPaths.begin(), outPaths.end(), [&](const auto& ex) { return PathsEqualRT(ex, it->path()); });
                    if (!dup) outPaths.push_back(it->path());
                }
            }
        }
        std::sort(outPaths.begin(), outPaths.end());
    }

} // namespace

    RetargetToolPanel::RetargetToolPanel() {
        m_Document.NewProfile("NewRetargetProfile");
        m_SourceViewport.SetSourceTint(true);
        m_SourceViewport.SetCameraSyncCallback([this](const SkeletalPreviewCameraState& state) {
            if (!m_SyncCamera || m_SyncingCamera) return;
            m_SyncingCamera = true;
            m_TargetViewport.SetCameraState(state);
            m_SyncingCamera = false;
        });
        m_TargetViewport.SetCameraSyncCallback([this](const SkeletalPreviewCameraState& state) {
            if (!m_SyncCamera || m_SyncingCamera) return;
            m_SyncingCamera = true;
            m_SourceViewport.SetCameraState(state);
            m_SyncingCamera = false;
        });
        SyncReferencePoseGizmoCallbacks();
    }

    RetargetToolPanel::~RetargetToolPanel() {
        Shutdown();
    }

    void RetargetToolPanel::SyncReferencePoseGizmoCallbacks() {
        m_SourceViewport.SetOnFKPoseCommittedCallback([this](const std::string& boneName, const BoneTransform& xf) {
            SetReferencePoseOverride(true, boneName, xf);
        });
        m_TargetViewport.SetOnFKPoseCommittedCallback([this](const std::string& boneName, const BoneTransform& xf) {
            SetReferencePoseOverride(false, boneName, xf);
        });
    }

    void RetargetToolPanel::InitRHI(ImGuiLayer* imguiLayer) {
        m_SourceViewport.InitRHI(imguiLayer, "RetargetSourcePreview");
        m_TargetViewport.InitRHI(imguiLayer, "RetargetTargetPreview");
    }

    void RetargetToolPanel::SetSceneContext(Scene* scene, const SceneSerializerContext* serializerContext) {
        m_HostScene = scene;
        m_SerializerContext = serializerContext;
    }

    void RetargetToolPanel::SetSceneRenderSettings(const SceneRenderSettings& settings) {
        m_SourceViewport.SetSceneRenderSettings(settings);
        m_TargetViewport.SetSceneRenderSettings(settings);
    }

    void RetargetToolPanel::Shutdown() {
        m_SourceViewport.Shutdown();
        m_TargetViewport.Shutdown();
    }

    void RetargetToolPanel::TickBackground() {
        ++m_BackgroundTickCount;
        if (m_SourceViewport.IsAllocated()) m_SourceViewport.ReleaseResources();
        if (m_TargetViewport.IsAllocated()) m_TargetViewport.ReleaseResources();
    }

    void RetargetToolPanel::DiscoverAllSkeletonPaths() {
        m_AllSkeletonPaths.clear();
        const std::filesystem::path assetsRoot = FileSystem::GetAssetDirectory();
        if (assetsRoot.empty()) return;
        std::error_code ec;
        if (!std::filesystem::exists(assetsRoot, ec)) return;
        for (std::filesystem::recursive_directory_iterator it(assetsRoot, std::filesystem::directory_options::skip_permission_denied, ec), end;
             it != end && !ec; it.increment(ec)) {
            if (!it->is_regular_file(ec) || it->path().extension() != ".kiteasset") continue;
            if (AssetDSL::PeekAssetKindFromFile(PathToUtf8(it->path())) == AssetKind::Skeleton) {
                m_AllSkeletonPaths.push_back(it->path());
            }
        }
        std::sort(m_AllSkeletonPaths.begin(), m_AllSkeletonPaths.end());
    }

    void RetargetToolPanel::RefreshCompatibleAssets() {
        ScanMatchingAssetsRT(m_SourceSkeletonPath, m_SourceSkeletonDef.CompatibilitySignature,
                             AssetKind::SkeletalMesh, m_CompatibleSourceMeshPaths);
        ScanMatchingAssetsRT(m_SourceSkeletonPath, m_SourceSkeletonDef.CompatibilitySignature,
                             AssetKind::AnimationClip, m_CompatibleSourceClipPaths);
        ScanMatchingAssetsRT(m_TargetSkeletonPath, m_TargetSkeletonDef.CompatibilitySignature,
                             AssetKind::SkeletalMesh, m_CompatibleTargetMeshPaths);
        DiscoverAllSkeletonPaths();
    }

    void RetargetToolPanel::NewProfile(const std::string& name) {
        m_Document.NewProfile(name.empty() ? "NewRetargetProfile" : name);
        m_Step = RetargetWizardStep::SourceAndTarget;
        m_BakedPreviewClip.reset();
        m_TargetPreviewProgram.reset();
        m_TargetPreviewAnimator.reset();
        m_RuntimeRetargetTable.reset();
        m_LastBatchResults.clear();
        m_EvaluatedRev = 0;
        m_StatusMessage.clear();
        m_StatusIsError = false;
    }

    void RetargetToolPanel::LoadRigFromReference(bool isSource, const std::string& skeletonRef, const std::string& ownerPath) {
        if (skeletonRef.empty()) return;
        const std::filesystem::path resolved = ResolveRefToAbsolute(skeletonRef, ownerPath);
        if (resolved.empty()) return;
        std::string err;
        LoadSkeletonSide(isSource, resolved, false, &err);
    }

    bool RetargetToolPanel::LoadSkeletonSide(bool isSource, const std::filesystem::path& skelPath, bool updateDocument, std::string* outError) {
        if (outError) outError->clear();
        const std::filesystem::path resolved = skelPath.is_absolute() ? skelPath : FileSystem::ResolveAssetPath(skelPath);
        if (resolved.empty() || !FileSystem::Exists(resolved)) {
            const std::string msg = isSource ? "Source skeleton file not found." : "Target skeleton file not found.";
            if (outError) *outError = msg;
            m_StatusMessage = msg;
            m_StatusIsError = true;
            return false;
        }
        SkeletonDefinition def;
        std::string err;
        if (!AnimationAssetCodec::LoadSkeleton(PathToUtf8(resolved), def, &err)) {
            if (outError) *outError = err;
            m_StatusMessage = err.empty() ? "Failed loading skeleton." : err;
            m_StatusIsError = true;
            return false;
        }
        auto skel = BuildAnimationSkeleton(def, &err);
        if (!skel) {
            if (outError) *outError = err;
            m_StatusMessage = err.empty() ? "Invalid skeleton." : err;
            m_StatusIsError = true;
            return false;
        }

        auto& sidePath = isSource ? m_SourceSkeletonPath : m_TargetSkeletonPath;
        auto& sideDef  = isSource ? m_SourceSkeletonDef  : m_TargetSkeletonDef;
        auto& sideSkel = isSource ? m_SourceSkeleton     : m_TargetSkeleton;
        auto& sideVp   = isSource ? m_SourceViewport     : m_TargetViewport;
        auto& sideMesh = isSource ? m_SourceMeshPath     : m_TargetMeshPath;
        auto& sideMeshes = isSource ? m_CompatibleSourceMeshPaths : m_CompatibleTargetMeshPaths;

        const bool changed = !sideSkel || !PathsEqualRT(sidePath, resolved);
        sidePath = resolved;
        sideDef = std::move(def);
        sideSkel = std::move(skel);
        sideVp.SetSkeleton(sideSkel, sidePath);

        if (changed) {
            sideMesh.clear();
            if (isSource) {
                m_SourceClipPath.clear();
                m_SourceClipDef = {};
                m_SourceClipRuntime.reset();
                m_SourcePreviewProgram.reset();
                m_SourcePreviewAnimator.reset();
            }
        }
        RefreshCompatibleAssets();
        if (sideMesh.empty() && !sideMeshes.empty()) {
            if (isSource) SetSourceMeshPath(sideMeshes.front());
            else SetTargetMeshPath(sideMeshes.front());
        }

        if (updateDocument) {
            const std::string resolvedRef = ToPreferredAssetRef(resolved);
            m_Document.Modify(isSource ? "Set Source Skeleton" : "Set Target Skeleton", [&](AnimationRetargetProfileDefinition& prof) {
                auto& refField = isSource ? prof.SourceSkeletonRef : prof.TargetSkeletonRef;
                auto& sigField = isSource ? prof.SourceRigSignature : prof.TargetRigSignature;
                auto& rootField = isSource ? prof.SourceRootBoneName : prof.TargetRootBoneName;
                refField = resolvedRef;
                sigField = sideDef.CompatibilitySignature;
                if (!sideDef.Bones.empty() && (rootField.empty() || sideSkel->FindBoneIndex(rootField) < 0)) {
                    rootField = sideDef.Bones.front().Name;
                }
                return true;
            }, outError);
        }

        RefreshAfterUndoRedo();
        m_StatusMessage = (isSource ? "Source Skeleton: " : "Target Skeleton: ") + sideDef.Name;
        m_StatusIsError = false;
        return true;
    }

    bool RetargetToolPanel::SetSourceSkeleton(const std::filesystem::path& skelPath, std::string* outError) {
        return LoadSkeletonSide(true, skelPath, true, outError);
    }

    bool RetargetToolPanel::SetTargetSkeleton(const std::filesystem::path& skelPath, std::string* outError) {
        return LoadSkeletonSide(false, skelPath, true, outError);
    }

    void RetargetToolPanel::SetTargetSkeletonPath(const std::filesystem::path& skelPath) {
        if (!skelPath.empty()) {
            SetTargetSkeleton(skelPath);
        }
    }

    void RetargetToolPanel::SetSourceMeshPath(const std::filesystem::path& meshPath) {
        m_SourceMeshPath = meshPath;
        m_SourceViewport.SetMeshPath(meshPath);
    }

    void RetargetToolPanel::SetTargetMeshPath(const std::filesystem::path& meshPath) {
        m_TargetMeshPath = meshPath;
        m_TargetViewport.SetMeshPath(meshPath);
    }

    bool RetargetToolPanel::SetSourceClip(const std::filesystem::path& clipPath, std::string* outError) {
        if (outError) outError->clear();
        const std::filesystem::path resolved = clipPath.is_absolute() ? clipPath : FileSystem::ResolveAssetPath(clipPath);
        if (resolved.empty() || !FileSystem::Exists(resolved)) {
            const std::string msg = "Source animation clip not found.";
            if (outError) *outError = msg;
            m_StatusMessage = msg;
            m_StatusIsError = true;
            return false;
        }
        AnimationClipDefinition clipDef;
        std::string err;
        if (!AnimationAssetCodec::LoadAnimationClip(PathToUtf8(resolved), clipDef, &err)) {
            if (outError) *outError = err;
            m_StatusMessage = err;
            m_StatusIsError = true;
            return false;
        }
        if (!m_SourceSkeleton && !clipDef.SkeletonRef.empty()) {
            LoadRigFromReference(true, clipDef.SkeletonRef, PathToUtf8(resolved));
        }
        if (!m_SourceSkeleton) {
            const std::string msg = "Source skeleton must be bound before assigning a source clip.";
            if (outError) *outError = msg;
            m_StatusMessage = msg;
            m_StatusIsError = true;
            return false;
        }
        m_SourceClipPath = resolved;
        m_SourceClipDef = std::move(clipDef);
        m_SourceClipRuntime = BuildRuntimeClipFromDef(m_SourceClipDef, m_SourceSkeleton);
        m_SourcePreviewProgram.reset();
        m_SourcePreviewAnimator.reset();
        m_SourcePreviewTimeSeconds = 0.0f;
        m_EvaluatedRev = 0;

        if (m_BakeOutputNameBuf[0] == '\0' && !m_SourceClipDef.Name.empty()) {
            std::snprintf(m_BakeOutputNameBuf, sizeof(m_BakeOutputNameBuf), "%s_Retargeted", m_SourceClipDef.Name.c_str());
        }
        if (m_BatchOutputDirBuf[0] == '\0' && !m_TargetSkeletonPath.empty()) {
            std::snprintf(m_BatchOutputDirBuf, sizeof(m_BatchOutputDirBuf), "%s", PathToUtf8(m_TargetSkeletonPath.parent_path()).c_str());
        }
        EvaluateRetargetPreview();
        UpdatePreviewPoses(m_PreviewTimeSeconds, m_SourcePreviewTimeSeconds);
        m_StatusMessage = "Source Clip: " + m_SourceClipDef.Name;
        m_StatusIsError = false;
        return true;
    }

    bool RetargetToolPanel::OpenAsset(const std::filesystem::path& path, std::string* outError) {
        if (outError) outError->clear();
        const std::filesystem::path resolved = path.is_absolute() ? path : FileSystem::ResolveAssetPath(path);
        const std::string resolvedStr = PathToUtf8(resolved);
        const AssetKind kind = AssetDSL::PeekAssetKindFromFile(resolvedStr);
        if (kind == AssetKind::Skeleton) {
            return SetTargetSkeleton(resolved, outError);
        }
        if (kind != AssetKind::AnimationRetargetProfile) {
            const std::string err = "Retarget Tool expects an AnimationRetargetProfile asset: " + resolvedStr;
            if (outError) *outError = err;
            m_StatusMessage = err;
            m_StatusIsError = true;
            return false;
        }

        std::string err;
        RetargetEditorDocument candidate;
        if (candidate.OpenProfile(resolvedStr, &err) != LifecycleResult::Executed) {
            if (outError) *outError = err;
            m_StatusMessage = err.empty() ? "Failed loading Retarget Profile" : err;
            m_StatusIsError = true;
            return false;
        }

        m_Document = std::move(candidate);
        m_Step = RetargetWizardStep::SourceAndTarget;
        const auto& def = m_Document.GetDefinition();
        if (!def.SourceSkeletonRef.empty()) LoadRigFromReference(true, def.SourceSkeletonRef, resolvedStr);
        if (!def.TargetSkeletonRef.empty()) LoadRigFromReference(false, def.TargetSkeletonRef, resolvedStr);
        m_StatusMessage = "Opened Retarget Profile: " + m_Document.GetDefinition().Name;
        m_StatusIsError = false;
        return true;
    }

    std::optional<std::filesystem::path> RetargetToolPanel::GetCurrentPath() const {
        if (m_Document.GetFilePath().empty()) return std::nullopt;
        return PathFromUtf8(m_Document.GetFilePath());
    }

    std::string RetargetToolPanel::GetWorkspaceTitle() const {
        if (!m_Document.GetDefinition().Name.empty()) return m_Document.GetDefinition().Name;
        if (!m_Document.GetFilePath().empty()) return PathToUtf8(PathFromUtf8(m_Document.GetFilePath()).stem());
        return "Retarget Tool";
    }

    bool RetargetToolPanel::SaveDocument(std::string* outError) {
        std::string err;
        if (!m_Document.Save(&err)) {
            if (outError) *outError = err;
            m_StatusMessage = err.empty() ? "Failed saving Retarget Profile" : err;
            m_StatusIsError = true;
            return false;
        }
        if (const auto p = GetCurrentPath(); p && m_OnPublished) m_OnPublished(*p);
        m_StatusMessage = "Saved Retarget Profile: " + m_Document.GetDefinition().Name;
        m_StatusIsError = false;
        return true;
    }

    bool RetargetToolPanel::SaveDocumentAs(const std::filesystem::path& path, std::string* outError) {
        std::string err;
        if (!m_Document.SaveAs(PathToUtf8(path), &err)) {
            if (outError) *outError = err;
            m_StatusMessage = err.empty() ? "Failed saving Retarget Profile" : err;
            m_StatusIsError = true;
            return false;
        }
        AssetManager::GetOrCreateMetadata(path);
        if (m_OnPublished) m_OnPublished(path);
        m_StatusMessage = "Saved Retarget Profile: " + PathToUtf8(path.filename());
        m_StatusIsError = false;
        return true;
    }

    bool RetargetToolPanel::DiscardChanges(std::string* outError) {
        if (m_Document.GetFilePath().empty()) {
            NewProfile("NewRetargetProfile");
            return true;
        }
        return OpenAsset(PathFromUtf8(m_Document.GetFilePath()), outError);
    }

    void RetargetToolPanel::RelocateCleanDocument(const std::filesystem::path& newPath) {
        if (IsDirty() || newPath.empty()) return;
        std::error_code ec;
        if (std::filesystem::exists(newPath, ec) && !ec) {
            m_Document.OpenProfile(PathToUtf8(newPath));
        }
    }

    bool RetargetToolPanel::AddMapping(const RetargetJointMapping& mapping, std::string* outError) {
        if (!m_Document.AddMapping(mapping, outError)) return false;
        RefreshAfterUndoRedo();
        return true;
    }

    bool RetargetToolPanel::UpdateMapping(const RetargetJointMapping& mapping, std::string* outError) {
        if (!m_Document.UpdateMapping(mapping, outError)) return false;
        RefreshAfterUndoRedo();
        return true;
    }

    bool RetargetToolPanel::RemoveMapping(const AnimationId& mappingId, std::string* outError) {
        if (!m_Document.RemoveMapping(mappingId, outError)) return false;
        if (m_SelectedMappingId == mappingId) m_SelectedMappingId.clear();
        RefreshAfterUndoRedo();
        return true;
    }

    size_t RetargetToolPanel::AutoMapBones(std::string* outError) {
        if (outError) outError->clear();
        if (!m_SourceSkeleton || !m_TargetSkeleton) {
            const std::string msg = "Both Source and Target Skeletons must be loaded to auto-map bones.";
            if (outError) *outError = msg;
            m_StatusMessage = msg;
            m_StatusIsError = true;
            return 0;
        }

        const auto& srcBones = m_SourceSkeleton->GetBones();
        const auto& tgtBones = m_TargetSkeleton->GetBones();
        std::vector<RetargetJointMapping> generated;
        std::vector<bool> tgtUsed(tgtBones.size(), false);

        auto tryFindTarget = [&](const std::string& srcName, bool allowSubstring) -> int {
            const std::string sNorm = NormalizeRetargetJointName(srcName);
            const int sSide = DetectJointSide(srcName);
            for (size_t ti = 0; ti < tgtBones.size(); ++ti) {
                if (tgtUsed[ti]) continue;
                const std::string tNorm = NormalizeRetargetJointName(tgtBones[ti].Name);
                const int tSide = DetectJointSide(tgtBones[ti].Name);
                if (sSide != 0 && tSide != 0 && sSide != tSide) continue;
                if (sNorm == tNorm && !sNorm.empty()) return static_cast<int>(ti);
            }
            if (allowSubstring && !sNorm.empty()) {
                for (size_t ti = 0; ti < tgtBones.size(); ++ti) {
                    if (tgtUsed[ti]) continue;
                    const std::string tNorm = NormalizeRetargetJointName(tgtBones[ti].Name);
                    const int tSide = DetectJointSide(tgtBones[ti].Name);
                    if (sSide != tSide) continue;
                    if (tNorm.find(sNorm) != std::string::npos || sNorm.find(tNorm) != std::string::npos) {
                        return static_cast<int>(ti);
                    }
                }
            }
            return -1;
        };

        for (const auto& sb : srcBones) {
            int ti = tryFindTarget(sb.Name, false);
            if (ti < 0) ti = tryFindTarget(sb.Name, true);
            if (ti >= 0) {
                tgtUsed[static_cast<size_t>(ti)] = true;
                RetargetJointMapping m;
                m.MappingId = GenerateAnimationId();
                m.SourceBoneName = sb.Name;
                m.TargetBoneName = tgtBones[static_cast<size_t>(ti)].Name;
                m.ChainRole = InferRetargetChainRole(m.TargetBoneName);
                m.Required = (m.ChainRole == RetargetChainRole::Root ||
                              m.ChainRole == RetargetChainRole::Spine ||
                              m.ChainRole == RetargetChainRole::Head);
                generated.push_back(std::move(m));
            }
        }
        if (generated.empty()) {
            const std::string msg = "Auto-map found no matching joints between source and target rigs.";
            if (outError) *outError = msg;
            m_StatusMessage = msg;
            m_StatusIsError = true;
            return 0;
        }

        const bool ok = m_Document.Modify("Auto-Map Retarget Bones", [&](AnimationRetargetProfileDefinition& prof) {
            prof.JointMappings = generated;
            for (const auto& m : prof.JointMappings) {
                if (m.ChainRole == RetargetChainRole::Root) {
                    prof.SourceRootBoneName = m.SourceBoneName;
                    prof.TargetRootBoneName = m.TargetBoneName;
                    break;
                }
            }
            return true;
        }, outError);
        if (!ok) return 0;

        RefreshAfterUndoRedo();
        m_StatusMessage = "Auto-mapped " + std::to_string(generated.size()) + " joint pairs.";
        m_StatusIsError = false;
        return generated.size();
    }

    bool RetargetToolPanel::UpdateSettings(const std::string& sourceRootBone,
                                           const std::string& targetRootBone,
                                           const glm::quat& basisRotation,
                                           RetargetTransformStrictness strictness,
                                           RetargetRootTranslationPolicy rootPolicy,
                                           float rootTranslationScale,
                                           uint32_t sampleRate,
                                           bool useExplicitRefPoses,
                                           std::string* outError) {
        const bool ok = m_Document.Modify("Update Retarget Settings", [&](AnimationRetargetProfileDefinition& prof) {
            prof.SourceRootBoneName = sourceRootBone;
            prof.TargetRootBoneName = targetRootBone;
            prof.SourceToTargetBasisRotation = basisRotation;
            prof.TransformStrictness = strictness;
            prof.RootTranslationPolicy = rootPolicy;
            prof.RootTranslationScale = rootTranslationScale;
            prof.SampleRate = std::max(1u, sampleRate);
            prof.UseExplicitReferencePoses = useExplicitRefPoses;
            return true;
        }, outError);
        if (ok) RefreshAfterUndoRedo();
        return ok;
    }

    bool RetargetToolPanel::SetReferencePoseOverride(bool isSource,
                                                     const std::string& boneName,
                                                     const BoneTransform& localTransform,
                                                     std::string* outError) {
        if (boneName.empty()) {
            if (outError) *outError = "Bone name cannot be empty.";
            return false;
        }
        const bool ok = m_Document.Modify("Set Reference Pose Override", [&](AnimationRetargetProfileDefinition& prof) {
            auto& entries = isSource ? prof.SourceReferencePose : prof.TargetReferencePose;
            for (auto& e : entries) {
                if (e.BoneName == boneName) {
                    e.LocalTransform = localTransform;
                    prof.UseExplicitReferencePoses = true;
                    return true;
                }
            }
            entries.push_back({ boneName, localTransform });
            prof.UseExplicitReferencePoses = true;
            return true;
        }, outError);
        if (ok) RefreshAfterUndoRedo();
        return ok;
    }

    bool RetargetToolPanel::ClearReferencePoseOverrides(bool isSource, std::string* outError) {
        const bool ok = m_Document.Modify("Clear Reference Pose Overrides", [&](AnimationRetargetProfileDefinition& prof) {
            auto& entries = isSource ? prof.SourceReferencePose : prof.TargetReferencePose;
            if (entries.empty()) return false;
            entries.clear();
            if (prof.SourceReferencePose.empty() && prof.TargetReferencePose.empty()) {
                prof.UseExplicitReferencePoses = false;
            }
            return true;
        }, outError);
        if (ok) RefreshAfterUndoRedo();
        return ok;
    }

    void RetargetToolPanel::RefreshAfterUndoRedo() {
        m_EvaluatedRev = 0;
        m_BakedPreviewClip.reset();
        m_TargetPreviewProgram.reset();
        m_TargetPreviewAnimator.reset();
        m_RuntimeRetargetTable.reset();
        if (m_LiveRuntimePreview && m_SourceSkeleton && m_TargetSkeleton) {
            EvaluateLiveRuntimeRetargetPreview();
        } else {
            EvaluateRetargetPreview();
        }
        UpdatePreviewPoses(m_PreviewTimeSeconds, m_SourcePreviewTimeSeconds);
    }

    bool RetargetToolPanel::EvaluateRetargetPreview() {
        m_EvaluatedRev = m_Document.GetCurrentRevision();
        if (!m_SourceSkeleton || !m_TargetSkeleton || !m_SourceClipRuntime) return false;
        RetargetBakeOptions opts;
        opts.OutputClipName = m_BakeOutputNameBuf[0] != '\0'
            ? std::string(m_BakeOutputNameBuf)
            : (m_SourceClipDef.Name.empty() ? "RetargetedClip" : m_SourceClipDef.Name + "_Retargeted");
        opts.SourceClipRef = ToPreferredAssetRef(m_SourceClipPath);
        opts.SourceSkeletonRef = ToPreferredAssetRef(m_SourceSkeletonPath);
        opts.TargetSkeletonRef = ToPreferredAssetRef(m_TargetSkeletonPath);
        if (!m_Document.GetFilePath().empty()) {
            opts.RetargetProfileRef = ToPreferredAssetRef(PathFromUtf8(m_Document.GetFilePath()));
        }
        return m_Document.EvaluatePreviewBake(m_SourceClipDef, m_SourceSkeletonDef, m_TargetSkeletonDef, opts);
    }

    bool RetargetToolPanel::EvaluateLiveRuntimeRetargetPreview(std::string* outError) {
        if (outError) outError->clear();
        if (!m_SourceSkeleton || !m_TargetSkeleton) {
            if (outError) *outError = "Source and target skeletons are required for live runtime retargeting.";
            return false;
        }
        std::string diag;
        std::vector<std::string> warns;
        auto table = RuntimeRetargetTable::Compile(m_Document.GetDefinition(), m_SourceSkeleton, m_TargetSkeleton, &diag, &warns);
        if (!table) {
            if (outError) *outError = diag;
            return false;
        }
        m_RuntimeRetargetTable = std::move(table);

        AnimatorControllerDefinition ctrlDef;
        ctrlDef.SchemaVersion = 1u;
        ctrlDef.Id = GenerateAnimationId();
        ctrlDef.Name = "LiveRuntimeRetargetPreview";
        ctrlDef.CompatibilitySignature = m_TargetSkeletonDef.CompatibilitySignature;

        PoseGraphNodeDefinition rtNode;
        rtNode.Id = GenerateAnimationId();
        rtNode.Name = "RuntimeRetarget";
        rtNode.NodeType = "RuntimeRetarget";
        rtNode.TargetRef = "preview://runtime_retarget";
        ctrlDef.PoseGraphNodes.push_back(rtNode);

        ControllerCompileExtras extras;
        extras.RuntimeRetargetTables["preview://runtime_retarget"] = m_RuntimeRetargetTable;
        if (m_SourceClipRuntime) {
            extras.RetargetSourceClips["preview://runtime_retarget"] = m_SourceClipRuntime;
        }
        std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> emptyClips;
        m_TargetPreviewProgram = CompiledControllerProgram::Compile(ctrlDef, m_TargetSkeleton, emptyClips, &diag, &extras);
        if (!m_TargetPreviewProgram) {
            if (outError) *outError = diag;
            return false;
        }
        auto sm = std::make_shared<AnimationStateMachine>("LiveRuntimeRetargetSM");
        sm->SetResourceRig(m_TargetSkeleton);
        sm->BindCompiledProgram(m_TargetPreviewProgram);
        m_TargetPreviewAnimator = std::make_shared<Animator>(m_TargetSkeleton);
        m_TargetPreviewAnimator->SetStateMachine(std::move(sm));
        m_TargetPreviewAnimator->Update(0.0f);
        return true;
    }

    RetargetBakeResult RetargetToolPanel::BakeTargetClip(const std::filesystem::path& outputPath,
                                                         const std::string& outputClipName,
                                                         std::string* outError) {
        if (outError) outError->clear();
        RetargetBakeResult failRes;
        if (!m_SourceSkeleton || !m_TargetSkeleton || !m_SourceClipRuntime) {
            failRes.Errors.push_back("Assign Source Skeleton, Target Skeleton, and Source Clip before baking.");
            if (outError) *outError = failRes.Errors.front();
            m_StatusMessage = failRes.Errors.front();
            m_StatusIsError = true;
            return failRes;
        }
        if (outputPath.empty()) {
            failRes.Errors.push_back("Output clip path cannot be empty.");
            if (outError) *outError = failRes.Errors.front();
            return failRes;
        }

        RetargetBakeOptions opts;
        opts.OutputClipName = !outputClipName.empty()
            ? outputClipName
            : (m_SourceClipDef.Name.empty() ? PathToUtf8(outputPath.stem()) : m_SourceClipDef.Name + "_Retargeted");
        opts.SourceClipRef = ToPreferredAssetRef(m_SourceClipPath);
        opts.SourceSkeletonRef = ToPreferredAssetRef(m_SourceSkeletonPath);
        opts.TargetSkeletonRef = ToPreferredAssetRef(m_TargetSkeletonPath);
        if (!m_Document.GetFilePath().empty()) {
            opts.RetargetProfileRef = ToPreferredAssetRef(PathFromUtf8(m_Document.GetFilePath()));
        }

        const std::filesystem::path absOut = outputPath.is_absolute() ? outputPath : (FileSystem::GetAssetDirectory() / outputPath);
        std::error_code ec;
        if (absOut.has_parent_path()) std::filesystem::create_directories(absOut.parent_path(), ec);
        RetargetBakeResult res = m_Document.BakeAndPublish(
            PathToUtf8(absOut), m_SourceClipDef, m_SourceSkeletonDef, m_TargetSkeletonDef, opts);
        if (!res.Success) {
            const std::string msg = res.Errors.empty() ? "Retarget bake failed." : res.Errors.front();
            if (outError) *outError = msg;
            m_StatusMessage = msg;
            m_StatusIsError = true;
            return res;
        }

        m_LastBakedClipPath = absOut;
        std::snprintf(m_BakeOutputPathBuf, sizeof(m_BakeOutputPathBuf), "%s", PathToUtf8(absOut).c_str());
        AssetManager::GetOrCreateMetadata(absOut);
        if (m_OnPublished) m_OnPublished(absOut);
        m_StatusMessage = "Baked Retarget Clip: " + opts.OutputClipName;
        m_StatusIsError = false;
        return res;
    }

    std::vector<RetargetBatchClipResult> RetargetToolPanel::BatchBakeClips(
        const std::vector<std::filesystem::path>& sourceClips,
        const std::filesystem::path& outputDir,
        const std::string& nameSuffix) {
        m_LastBatchResults.clear();
        std::error_code ec;
        if (!outputDir.empty()) std::filesystem::create_directories(outputDir, ec);

        for (const auto& clipPath : sourceClips) {
            RetargetBatchClipResult item;
            item.SourceClipPath = clipPath;
            AnimationClipDefinition srcDef;
            std::string err;
            if (!AnimationAssetCodec::LoadAnimationClip(PathToUtf8(clipPath), srcDef, &err)) {
                item.Success = false;
                item.Message = err.empty() ? "Failed loading source clip" : err;
                m_LastBatchResults.push_back(std::move(item));
                continue;
            }
            const std::string outName = (srcDef.Name.empty() ? PathToUtf8(clipPath.stem()) : srcDef.Name) + nameSuffix;
            const std::filesystem::path outPath = outputDir / (outName + ".kiteasset");
            item.OutputClipPath = outPath;

            RetargetBakeOptions opts;
            opts.OutputClipName = outName;
            opts.SourceClipRef = ToPreferredAssetRef(clipPath);
            opts.SourceSkeletonRef = ToPreferredAssetRef(m_SourceSkeletonPath);
            opts.TargetSkeletonRef = ToPreferredAssetRef(m_TargetSkeletonPath);
            if (!m_Document.GetFilePath().empty()) {
                opts.RetargetProfileRef = ToPreferredAssetRef(PathFromUtf8(m_Document.GetFilePath()));
            }
            const RetargetBakeResult res = m_Document.BakeAndPublish(
                PathToUtf8(outPath), srcDef, m_SourceSkeletonDef, m_TargetSkeletonDef, opts);
            item.Success = res.Success;
            item.Message = res.Success ? "Baked OK" : (res.Errors.empty() ? "Bake failed" : res.Errors.front());
            if (res.Success) {
                AssetManager::GetOrCreateMetadata(outPath);
                m_LastBakedClipPath = outPath;
                if (m_OnPublished) m_OnPublished(outPath);
            }
            m_LastBatchResults.push_back(std::move(item));
        }

        size_t okCount = 0;
        for (const auto& r : m_LastBatchResults) {
            if (r.Success) ++okCount;
        }
        m_StatusMessage = "Batch bake finished: " + std::to_string(okCount) + "/" +
                          std::to_string(m_LastBatchResults.size()) + " clips succeeded.";
        m_StatusIsError = (okCount != m_LastBatchResults.size());
        return m_LastBatchResults;
    }

    bool RetargetToolPanel::OpenBakedClipInAnimationStudio(std::string* outError) {
        if (m_LastBakedClipPath.empty() || !FileSystem::Exists(m_LastBakedClipPath)) {
            const std::string msg = "No baked clip available to open.";
            if (outError) *outError = msg;
            m_StatusMessage = msg;
            m_StatusIsError = true;
            return false;
        }
        if (m_OnOpenClipInAnimationStudio) {
            m_OnOpenClipInAnimationStudio(m_LastBakedClipPath);
            return true;
        }
        return false;
    }

    void RetargetToolPanel::SetPreviewTimeSeconds(float timeSeconds) {
        const float srcDur = m_SourceClipRuntime ? std::max(0.05f, m_SourceClipDef.Duration) : 1.0f;
        const float tgtDur = (m_Document.GetLastReadyBakedClip())
            ? std::max(0.05f, m_Document.GetLastReadyBakedClip()->Duration)
            : srcDur;
        m_PreviewTimeSeconds = std::clamp(timeSeconds, 0.0f, tgtDur);
        if (m_SyncPlayback) m_SourcePreviewTimeSeconds = std::clamp(timeSeconds, 0.0f, srcDur);
        UpdatePreviewPoses(m_PreviewTimeSeconds, m_SourcePreviewTimeSeconds);
    }

    void RetargetToolPanel::UpdatePreviewPoses(float targetTime, float sourceTime) {
        if (m_SourceSkeleton && m_SourceClipRuntime) {
            if (!m_SourcePreviewAnimator) {
                BuildSingleClipPreviewProgramAndAnimator(
                    m_SourceClipDef, m_SourceSkeleton, m_SourceSkeletonDef, m_SourceSkeletonPath,
                    m_SourceClipRuntime, true, m_SourcePreviewProgram, m_SourcePreviewAnimator);
            }
            if (m_SourcePreviewAnimator) {
                m_SourcePreviewAnimator->Reset();
                m_SourcePreviewAnimator->Update(std::max(0.0f, sourceTime));
            }
        }
        if (m_TargetSkeleton) {
            if (m_LiveRuntimePreview) {
                if (!m_TargetPreviewAnimator) EvaluateLiveRuntimeRetargetPreview();
                if (m_TargetPreviewAnimator) m_TargetPreviewAnimator->Update(0.0f);
            } else if (const auto* baked = m_Document.GetLastReadyBakedClip()) {
                if (!m_BakedPreviewClip) {
                    m_BakedPreviewClip = BuildRuntimeClipFromDef(*baked, m_TargetSkeleton);
                }
                if (m_BakedPreviewClip && !m_TargetPreviewAnimator) {
                    BuildSingleClipPreviewProgramAndAnimator(
                        *baked, m_TargetSkeleton, m_TargetSkeletonDef, m_TargetSkeletonPath,
                        m_BakedPreviewClip, true, m_TargetPreviewProgram, m_TargetPreviewAnimator);
                }
                if (m_TargetPreviewAnimator) {
                    m_TargetPreviewAnimator->Reset();
                    m_TargetPreviewAnimator->Update(std::max(0.0f, targetTime));
                }
            }
        }
    }

    void RetargetToolPanel::AdvancePlayback(float dt) {
        if (!m_Playing) return;
        const float srcDur = m_SourceClipRuntime ? std::max(0.05f, m_SourceClipDef.Duration) : 1.0f;
        float next = m_PreviewTimeSeconds + dt;
        if (next > srcDur) {
            if (m_Looping) next = std::fmod(next, srcDur);
            else { next = srcDur; m_Playing = false; }
        }
        SetPreviewTimeSeconds(next);
    }

    std::vector<glm::mat4> RetargetToolPanel::ComputeViewportGlobals(bool isSource) const {
        const auto& skel = isSource ? m_SourceSkeleton : m_TargetSkeleton;
        const auto& anim = isSource ? m_SourcePreviewAnimator : m_TargetPreviewAnimator;
        std::vector<glm::mat4> globals;
        if (anim) globals = anim->GetGlobalMatrices();
        if (skel && globals.size() != skel->GetBoneCount()) {
            skel->ComputeBindPoseGlobalTransforms(globals);
        }
        return globals;
    }

    void RetargetToolPanel::RenderTopStepperBar(float width) {
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        constexpr float kBarH = 40.0f;
        DrawStudioPaneShell(ImGui::GetWindowDrawList(), pos, ImVec2(pos.x + width, pos.y + kBarH), 0.0f);

        auto stepBtn = [&](const char* id, const char* label, RetargetWizardStep step, bool ready, float btnW) {
            const bool active = (m_Step == step);
            if (EditorWidgets::SegmentedTextButton(id, nullptr, label, active, label, btnW)) {
                m_Step = step;
            }
            if (ready) {
                const ImVec2 rMax = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddCircleFilled(
                    ImVec2(rMax.x - 8.0f, rMax.y - 12.0f), 3.5f, EditorTheme::ToU32(EditorTheme::PlayGreen));
            }
        };

        ImGui::SetCursorScreenPos(ImVec2(pos.x + 10.0f, pos.y + 8.0f));
        stepBtn("##RTStep1", "1. Source & Target  ", RetargetWizardStep::SourceAndTarget, IsStep1Ready(), 155.0f);
        ImGui::SameLine(0.0f, 6.0f);
        stepBtn("##RTStep2", "2. Map & Align  ", RetargetWizardStep::MapAndAlign, IsStep2Ready(), 135.0f);
        ImGui::SameLine(0.0f, 6.0f);
        stepBtn("##RTStep3", "3. Preview & Bake  ", RetargetWizardStep::PreviewAndBake, !m_LastBakedClipPath.empty(), 150.0f);

        ImGui::SetCursorScreenPos(ImVec2(std::max(pos.x + 470.0f, pos.x + width - 250.0f), pos.y + 8.0f));
        ImGui::BeginDisabled(!m_Document.CanUndo());
        if (ImGui::SmallButton("Undo##RTTop")) { m_Document.Undo(); RefreshAfterUndoRedo(); }
        ImGui::EndDisabled();
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::BeginDisabled(!m_Document.CanRedo());
        if (ImGui::SmallButton("Redo##RTTop")) { m_Document.Redo(); RefreshAfterUndoRedo(); }
        ImGui::EndDisabled();
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::SmallButton("Save##RTTop")) {
            if (!m_Document.GetFilePath().empty()) {
                SaveDocument();
            } else {
                const std::string picked = FileDialogs::SaveFile("Retarget Profile (*.kiteasset)\0*.kiteasset\0",
                                                                 PathToUtf8(FileSystem::GetAssetDirectory()).c_str(), "kiteasset");
                if (!picked.empty()) SaveDocumentAs(PathFromUtf8(picked));
            }
        }
        ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + kBarH + 6.0f));
    }

    void RetargetToolPanel::RenderDualViewportArea(float width, float height) {
        constexpr float kTransportH = 34.0f;
        const float vpH = std::max(100.0f, height - kTransportH - 6.0f);
        const float eachW = std::max(120.0f, (width - 6.0f) * 0.5f);

        const auto srcGlobals = ComputeViewportGlobals(true);
        const auto tgtGlobals = ComputeViewportGlobals(false);

        ImGui::BeginGroup();
        m_SourceViewport.RenderViewportPane("##RTSourceVp", eachW, vpH, srcGlobals, {},
                                            m_SelectedSourceBone, m_HoveredSourceBone, true, m_HoverHighlightSourceBone);
        ImGui::SameLine(0.0f, 6.0f);
        m_TargetViewport.RenderViewportPane("##RTTargetVp", eachW, vpH, tgtGlobals, {},
                                            m_SelectedTargetBone, m_HoveredTargetBone, true, m_HoverHighlightTargetBone);

        // Unified transport bar
        const ImVec2 tPos = ImGui::GetCursorScreenPos();
        DrawStudioPaneShell(ImGui::GetWindowDrawList(), tPos, ImVec2(tPos.x + width, tPos.y + kTransportH), 0.0f);
        ImGui::SetCursorScreenPos(ImVec2(tPos.x + 8.0f, tPos.y + 6.0f));
        if (ImGui::SmallButton(m_Playing ? "Pause##RT" : "Play##RT")) m_Playing = !m_Playing;
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::Checkbox("Loop##RT", &m_Looping);
        ImGui::SameLine(0.0f, 8.0f);
        const float dur = m_SourceClipRuntime ? std::max(0.1f, m_SourceClipDef.Duration) : 1.0f;
        float t = m_PreviewTimeSeconds;
        ImGui::SetNextItemWidth(std::clamp(width * 0.25f, 80.0f, 180.0f));
        if (ImGui::SliderFloat("##RTTime", &t, 0.0f, dur, "%.2fs")) SetPreviewTimeSeconds(t);
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::Checkbox("Sync Cam##RT", &m_SyncCamera);
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::Checkbox("Sync Play##RT", &m_SyncPlayback);
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::Checkbox("Live RT##RT", &m_LiveRuntimePreview)) {
            RefreshAfterUndoRedo();
        }
        ImGui::EndGroup();
    }

    void RetargetToolPanel::RenderWorkspaceContents() {
        AdvancePlayback(ImGui::GetIO().DeltaTime);
        m_HoverHighlightSourceBone.clear();
        m_HoverHighlightTargetBone.clear();

        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float totalW = std::max(360.0f, avail.x);
        const float totalH = std::max(240.0f, avail.y);

        RenderTopStepperBar(totalW);
        const float bodyH = std::max(160.0f, totalH - 46.0f);
        const float vpW = std::clamp(totalW * m_DualViewportRatio, 280.0f, totalW - 280.0f);
        const float stepW = std::max(260.0f, totalW - vpW - 8.0f);

        RenderDualViewportArea(vpW, bodyH);
        ImGui::SameLine(0.0f, 2.0f);
        DrawVerticalSplitter("##RTDualSplit", m_DualViewportRatio, totalW, 280.0f, 260.0f, bodyH);
        ImGui::SameLine(0.0f, 2.0f);

        switch (m_Step) {
            case RetargetWizardStep::SourceAndTarget: RenderStepSetupView(stepW, bodyH); break;
            case RetargetWizardStep::MapAndAlign:     RenderStepMappingView(stepW, bodyH); break;
            case RetargetWizardStep::PreviewAndBake:  RenderStepBakeView(stepW, bodyH); break;
        }
    }

    void RetargetToolPanel::RenderWorkspaceView(const ImVec2& pos, const ImVec2& size, std::string_view windowID) {
        m_IsOpen = true;
        std::string title = "##RetargetToolWorkspace";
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

    // ---- Temporary stubs replaced by RetargetStepMappingView & RetargetStepBakeView (M58-D0.2) ----
    void RetargetToolPanel::RenderStepMappingView(float width, float height) { ImGui::Dummy(ImVec2(width, height)); }
    void RetargetToolPanel::RenderStepBakeView(float width, float height) { ImGui::Dummy(ImVec2(width, height)); }

} // namespace Kite
