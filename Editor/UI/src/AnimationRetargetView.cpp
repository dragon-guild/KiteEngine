#include "AnimationStudioInternal.hpp"

namespace Kite {
using namespace Kite::AnimationStudioInternal;

    bool AnimationStudioPanel::SetRetargetSourceSkeleton(const std::filesystem::path& skelPath, std::string* outError) {
        if (outError) outError->clear();
        const std::filesystem::path resolved = skelPath.is_absolute() ? skelPath : FileSystem::ResolveAssetPath(skelPath);
        if (resolved.empty() || !FileSystem::Exists(resolved)) {
            const std::string msg = "Source skeleton file not found.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        SkeletonDefinition def;
        std::string err;
        if (!AnimationAssetCodec::LoadSkeleton(PathToUtf8(resolved), def, &err) || !BuildAnimationSkeleton(def, &err)) {
            const std::string msg = err.empty() ? "Invalid source skeleton." : err;
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        LoadSourceRigFromReference(PathToUtf8(resolved), {});

        std::string ref;
        if (!FileSystem::MakeAssetReference(resolved, ref)) ref = PathToUtf8(resolved);
        const bool modified = m_RetargetDoc.Modify("Set Source Skeleton", [&](AnimationRetargetProfileDefinition& prof) {
            prof.SourceSkeletonRef = ref;
            prof.SourceRigSignature = m_SourceSkeletonDef.CompatibilitySignature;
            if (!m_SourceSkeletonDef.Bones.empty()) {
                const bool hasRoot = !prof.SourceRootBoneName.empty() && m_SourceSkeleton &&
                                     m_SourceSkeleton->FindBoneIndex(prof.SourceRootBoneName) >= 0;
                if (!hasRoot) prof.SourceRootBoneName = m_SourceSkeletonDef.Bones.front().Name;
            }
            return true;
        }, outError);
        if (!modified) return false;
        RefreshRetargetAfterUndoRedo();
        m_StatusBanner = "Set Source Skeleton: " + m_SourceSkeletonDef.Name;
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::SetRetargetTargetSkeleton(const std::filesystem::path& skelPath, std::string* outError) {
        if (outError) outError->clear();
        const std::filesystem::path resolved = skelPath.is_absolute() ? skelPath : FileSystem::ResolveAssetPath(skelPath);
        if (resolved.empty() || !FileSystem::Exists(resolved)) {
            const std::string msg = "Target skeleton file not found.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        SkeletonDefinition def;
        std::string err;
        if (!AnimationAssetCodec::LoadSkeleton(PathToUtf8(resolved), def, &err) || !BuildAnimationSkeleton(def, &err)) {
            const std::string msg = err.empty() ? "Invalid target skeleton." : err;
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        LoadRigFromReference(PathToUtf8(resolved), {});

        std::string ref;
        if (!FileSystem::MakeAssetReference(resolved, ref)) ref = PathToUtf8(resolved);
        const bool modified = m_RetargetDoc.Modify("Set Target Skeleton", [&](AnimationRetargetProfileDefinition& prof) {
            prof.TargetSkeletonRef = ref;
            prof.TargetRigSignature = m_RigSignature;
            if (!m_SkeletonDef.Bones.empty()) {
                const bool hasRoot = !prof.TargetRootBoneName.empty() && m_Skeleton &&
                                     m_Skeleton->FindBoneIndex(prof.TargetRootBoneName) >= 0;
                if (!hasRoot) prof.TargetRootBoneName = m_SkeletonDef.Bones.front().Name;
            }
            return true;
        }, outError);
        if (!modified) return false;
        RefreshRetargetAfterUndoRedo();
        m_StatusBanner = "Set Target Skeleton: " + m_SkeletonDef.Name;
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::SetRetargetSourceClip(const std::filesystem::path& clipPath, std::string* outError) {
        if (outError) outError->clear();
        const std::filesystem::path resolved = clipPath.is_absolute() ? clipPath : FileSystem::ResolveAssetPath(clipPath);
        if (resolved.empty() || !FileSystem::Exists(resolved)) {
            const std::string msg = "Source animation clip not found.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        AnimationClipDefinition clipDef;
        std::string err;
        if (!AnimationAssetCodec::LoadAnimationClip(PathToUtf8(resolved), clipDef, &err)) {
            if (outError) *outError = err;
            m_StatusBanner = err;
            m_StatusIsError = true;
            return false;
        }
        if (!m_SourceSkeleton && !clipDef.SkeletonRef.empty()) {
            LoadSourceRigFromReference(clipDef.SkeletonRef, PathToUtf8(resolved));
        }
        if (!m_SourceSkeleton) {
            const std::string msg = "Source skeleton must be bound before assigning a source clip.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        if (!clipDef.CompatibilitySignature.empty() &&
            !m_SourceSkeletonDef.CompatibilitySignature.empty() &&
            clipDef.CompatibilitySignature != m_SourceSkeletonDef.CompatibilitySignature) {
            const std::string msg = "Source clip CompatibilitySignature does not match bound Source Skeleton.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }

        m_SourceClipPath = resolved;
        m_SourceClipDef = std::move(clipDef);
        m_SourceClipRuntime = BuildRuntimeClipFromDef(m_SourceClipDef, m_SourceSkeleton);
        m_SourcePreviewProgram.reset();
        m_SourcePreviewAnimator.reset();
        m_SourcePreviewTimeSeconds = 0.0f;
        m_RetargetEvaluatedRev = 0;
        if (m_Mode == AnimationStudioMode::Retarget) {
            EvaluateRetargetPreview();
            UpdateRetargetPreviewPoses(m_PreviewTimeSeconds, m_SourcePreviewTimeSeconds);
        }
        m_StatusBanner = "Assigned Source Clip: " + m_SourceClipDef.Name;
        m_StatusIsError = false;
        return true;
    }

    void AnimationStudioPanel::SetRetargetSourceMeshPath(const std::filesystem::path& meshPath) {
        m_SourceMeshPath = meshPath;
        m_SourcePreviewSceneDirty = true;
        if (m_Mode == AnimationStudioMode::Retarget) {
            RebuildSourcePreviewScene();
            UpdateRetargetPreviewPoses(m_PreviewTimeSeconds, m_SourcePreviewTimeSeconds);
        }
    }

    bool AnimationStudioPanel::AddRetargetMapping(const RetargetJointMapping& mapping, std::string* outError) {
        if (!m_RetargetDoc.AddMapping(mapping, outError)) {
            if (outError && !outError->empty()) {
                m_StatusBanner = *outError;
                m_StatusIsError = true;
            }
            return false;
        }
        RefreshRetargetAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::UpdateRetargetMapping(const RetargetJointMapping& mapping, std::string* outError) {
        if (!m_RetargetDoc.UpdateMapping(mapping, outError)) {
            if (outError && !outError->empty()) {
                m_StatusBanner = *outError;
                m_StatusIsError = true;
            }
            return false;
        }
        RefreshRetargetAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::RemoveRetargetMapping(const AnimationId& mappingId, std::string* outError) {
        if (!m_RetargetDoc.RemoveMapping(mappingId, outError)) {
            if (outError && !outError->empty()) {
                m_StatusBanner = *outError;
                m_StatusIsError = true;
            }
            return false;
        }
        if (m_SelectedMappingId == mappingId) m_SelectedMappingId.clear();
        RefreshRetargetAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    size_t AnimationStudioPanel::AutoMapRetargetBones(std::string* outError) {
        if (outError) outError->clear();
        if (!m_SourceSkeleton || !m_Skeleton) {
            const std::string msg = "Both Source Skeleton and Target Skeleton must be loaded to auto-map joints.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return 0;
        }

        const auto& srcBones = m_SourceSkeleton->GetBones();
        const auto& tgtBones = m_Skeleton->GetBones();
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
                m.Required = true;
                generated.push_back(std::move(m));
            }
        }
        if (generated.empty()) {
            const std::string msg = "Auto-map found no matching joints between source and target rigs.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return 0;
        }

        const bool ok = m_RetargetDoc.Modify("Auto-Map Retarget Bones", [&](AnimationRetargetProfileDefinition& prof) {
            prof.JointMappings = generated;
            if (!generated.empty()) {
                for (const auto& m : prof.JointMappings) {
                    if (m.ChainRole == RetargetChainRole::Root) {
                        prof.SourceRootBoneName = m.SourceBoneName;
                        prof.TargetRootBoneName = m.TargetBoneName;
                        break;
                    }
                }
            }
            return true;
        }, outError);
        if (!ok) return 0;

        RefreshRetargetAfterUndoRedo();
        m_StatusBanner = "Auto-mapped " + std::to_string(generated.size()) + " joint pairs.";
        m_StatusIsError = false;
        return generated.size();
    }

    bool AnimationStudioPanel::UpdateRetargetSettings(const std::string& sourceRootBone,
                                                      const std::string& targetRootBone,
                                                      const glm::quat& basisRotation,
                                                      RetargetTransformStrictness strictness,
                                                      RetargetRootTranslationPolicy rootPolicy,
                                                      float rootTranslationScale,
                                                      uint32_t sampleRate,
                                                      bool useExplicitRefPoses,
                                                      std::string* outError) {
        const bool ok = m_RetargetDoc.Modify("Update Retarget Alignment", [&](AnimationRetargetProfileDefinition& prof) {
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
        if (!ok) {
            if (outError && !outError->empty()) {
                m_StatusBanner = *outError;
                m_StatusIsError = true;
            }
            return false;
        }
        RefreshRetargetAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::SetRetargetReferencePoseOverride(bool isSource,
                                                                const std::string& boneName,
                                                                const BoneTransform& localTransform,
                                                                std::string* outError) {
        if (boneName.empty()) {
            if (outError) *outError = "Bone name cannot be empty.";
            return false;
        }
        const bool ok = m_RetargetDoc.Modify("Set Reference Pose Override", [&](AnimationRetargetProfileDefinition& prof) {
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
        if (!ok) return false;
        RefreshRetargetAfterUndoRedo();
        return true;
    }

    bool AnimationStudioPanel::ClearRetargetReferencePoseOverrides(bool isSource, std::string* outError) {
        const bool ok = m_RetargetDoc.Modify("Clear Reference Pose Overrides", [&](AnimationRetargetProfileDefinition& prof) {
            auto& entries = isSource ? prof.SourceReferencePose : prof.TargetReferencePose;
            if (entries.empty()) return false;
            entries.clear();
            if (prof.SourceReferencePose.empty() && prof.TargetReferencePose.empty()) {
                prof.UseExplicitReferencePoses = false;
            }
            return true;
        }, outError);
        if (ok) RefreshRetargetAfterUndoRedo();
        return ok;
    }

    bool AnimationStudioPanel::EvaluateRetargetPreview() {
        m_RetargetEvaluatedRev = m_RetargetDoc.GetCurrentRevision();
        if (!m_SourceSkeleton || !m_Skeleton || !m_SourceClipRuntime) {
            return false;
        }
        RetargetBakeOptions opts;
        opts.OutputClipName = m_BakeOutputNameBuf[0] != '\0'
            ? std::string(m_BakeOutputNameBuf)
            : (m_SourceClipDef.Name.empty() ? "RetargetedClip" : m_SourceClipDef.Name + "_Retargeted");
        if (!m_SourceClipPath.empty()) {
            if (!FileSystem::MakeAssetReference(m_SourceClipPath, opts.SourceClipRef)) {
                opts.SourceClipRef = PathToUtf8(m_SourceClipPath);
            }
        }
        if (!m_SourceSkeletonPath.empty()) {
            if (!FileSystem::MakeAssetReference(m_SourceSkeletonPath, opts.SourceSkeletonRef)) {
                opts.SourceSkeletonRef = PathToUtf8(m_SourceSkeletonPath);
            }
        }
        if (!m_SkeletonPath.empty()) {
            if (!FileSystem::MakeAssetReference(m_SkeletonPath, opts.TargetSkeletonRef)) {
                opts.TargetSkeletonRef = PathToUtf8(m_SkeletonPath);
            }
        }
        if (!m_RetargetDoc.GetFilePath().empty()) {
            const std::filesystem::path profPath = PathFromUtf8(m_RetargetDoc.GetFilePath());
            if (!FileSystem::MakeAssetReference(profPath, opts.RetargetProfileRef)) {
                opts.RetargetProfileRef = m_RetargetDoc.GetFilePath();
            }
        }

        const bool ok = m_RetargetDoc.EvaluatePreviewBake(m_SourceClipDef, m_SourceSkeletonDef, m_SkeletonDef, opts);
        if (ok && m_RetargetDoc.GetLastReadyBakedClip()) {
            m_RetargetBakedPreviewClip.reset();
            m_RetargetTargetProgram.reset();
            m_RetargetTargetAnimator.reset();
        }
        if (m_Mode == AnimationStudioMode::Retarget) {
            UpdateRetargetPreviewPoses(m_PreviewTimeSeconds, m_SourcePreviewTimeSeconds);
        }
        return ok;
    }

    RetargetBakeResult AnimationStudioPanel::BakeRetargetTargetClip(const std::filesystem::path& outputPath,
                                                                    const std::string& outputClipName,
                                                                    std::string* outError) {
        if (outError) outError->clear();
        RetargetBakeResult failRes;
        if (!m_SourceSkeleton || !m_Skeleton || !m_SourceClipRuntime) {
            failRes.Errors.push_back("Assign Source Skeleton, Target Skeleton, and Source Clip before baking.");
            if (outError) *outError = failRes.Errors.front();
            m_StatusBanner = failRes.Errors.front();
            m_StatusIsError = true;
            return failRes;
        }
        if (outputPath.empty()) {
            failRes.Errors.push_back("Output target clip path cannot be empty.");
            if (outError) *outError = failRes.Errors.front();
            m_StatusBanner = failRes.Errors.front();
            m_StatusIsError = true;
            return failRes;
        }

        RetargetBakeOptions opts;
        opts.OutputClipName = !outputClipName.empty()
            ? outputClipName
            : (m_SourceClipDef.Name.empty() ? PathToUtf8(outputPath.stem()) : m_SourceClipDef.Name + "_Retargeted");
        if (!m_SourceClipPath.empty()) {
            if (!FileSystem::MakeAssetReference(m_SourceClipPath, opts.SourceClipRef)) {
                opts.SourceClipRef = PathToUtf8(m_SourceClipPath);
            }
        }
        if (!m_SourceSkeletonPath.empty()) {
            if (!FileSystem::MakeAssetReference(m_SourceSkeletonPath, opts.SourceSkeletonRef)) {
                opts.SourceSkeletonRef = PathToUtf8(m_SourceSkeletonPath);
            }
        }
        if (!m_SkeletonPath.empty()) {
            if (!FileSystem::MakeAssetReference(m_SkeletonPath, opts.TargetSkeletonRef)) {
                opts.TargetSkeletonRef = PathToUtf8(m_SkeletonPath);
            }
        }
        if (!m_RetargetDoc.GetFilePath().empty()) {
            const std::filesystem::path profPath = PathFromUtf8(m_RetargetDoc.GetFilePath());
            if (!FileSystem::MakeAssetReference(profPath, opts.RetargetProfileRef)) {
                opts.RetargetProfileRef = m_RetargetDoc.GetFilePath();
            }
        }

        const std::filesystem::path absOut = outputPath.is_absolute()
            ? outputPath
            : (FileSystem::GetAssetDirectory() / outputPath);
        RetargetBakeResult res = m_RetargetDoc.BakeAndPublish(
            PathToUtf8(absOut), m_SourceClipDef, m_SourceSkeletonDef, m_SkeletonDef, opts);
        if (!res.Success) {
            const std::string msg = res.Errors.empty() ? "Retarget bake failed." : res.Errors.front();
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return res;
        }

        m_LastBakedClipPath = absOut;
        std::snprintf(m_BakeOutputPathBuf, sizeof(m_BakeOutputPathBuf), "%s", PathToUtf8(absOut).c_str());
        AssetManager::GetOrCreateMetadata(absOut);
        DiscoverCompatibleClipPaths();
        m_RetargetBakedPreviewClip.reset();
        m_RetargetTargetProgram.reset();
        m_RetargetTargetAnimator.reset();
        if (m_Mode == AnimationStudioMode::Retarget) {
            UpdateRetargetPreviewPoses(m_PreviewTimeSeconds, m_SourcePreviewTimeSeconds);
        }
        NotifyPublished(absOut);
        m_StatusBanner = "Baked Target Clip: " + PathToUtf8(absOut.filename());
        m_StatusIsError = false;
        return res;
    }

    bool AnimationStudioPanel::OpenBakedRetargetClipInClipMode(std::string* outError) {
        if (m_LastBakedClipPath.empty() || !FileSystem::Exists(m_LastBakedClipPath)) {
            const std::string msg = "No baked target clip on disk yet.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        const bool ok = OpenAsset(m_LastBakedClipPath, outError);
        if (ok && m_OnOpenClip) {
            m_OnOpenClip(m_LastBakedClipPath);
        }
        return ok;
    }

    bool AnimationStudioPanel::ReloadRetargetDocument(bool discardDirty, std::string* outError) {
        if (m_RetargetDoc.GetFilePath().empty()) {
            m_RetargetDoc.NewProfile("NewRetargetProfile");
            RefreshRetargetAfterUndoRedo();
            return true;
        }
        const LifecycleResult res = m_RetargetDoc.Reload(outError);
        if (res == LifecycleResult::PendingConfirmation) {
            if (!discardDirty) {
                if (outError) *outError = "Retarget profile has unsaved changes.";
                return false;
            }
            if (m_RetargetDoc.ConfirmDiscardAndProceed(outError) != LifecycleResult::Executed) {
                m_RetargetDoc.CancelPendingAction();
                return false;
            }
        } else if (res != LifecycleResult::Executed) {
            return false;
        }
        RefreshRetargetAfterUndoRedo();
        return true;
    }

    void AnimationStudioPanel::RefreshRetargetAfterUndoRedo() {
        m_RetargetEvaluatedRev = 0;
        if (m_Mode == AnimationStudioMode::Retarget) {
            EvaluateRetargetPreview();
            UpdateRetargetPreviewPoses(m_PreviewTimeSeconds, m_SourcePreviewTimeSeconds);
        }
    }


    void AnimationStudioPanel::RenderSourcePreviewPane(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kDockH = 44.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimSourcePreviewPane", ImVec2(width, height), false,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(dl, panePos, ImVec2(panePos.x + width, panePos.y + height), 0.0f);

        const float viewW = std::max(32.0f, width - 2.0f);
        const float viewH = std::max(64.0f, height - kDockH - 2.0f);
        ImGui::SetCursorPos(ImVec2(1.0f, 1.0f));
        SetSourcePreviewSize(static_cast<uint32_t>(viewW), static_cast<uint32_t>(viewH));
        RenderSourcePreviewToTarget();

        const ImVec2 viewSize(viewW, viewH);
        if (RHI::RHIDevice::Get().IsNativeReady() &&
            m_SourcePreviewRHIViewport && m_SourcePreviewRHIViewport->GetImTextureID()) {
            ImGui::Image((ImTextureID)m_SourcePreviewRHIViewport->GetImTextureID(), viewSize);
        } else {
            ImGui::Dummy(viewSize);
        }

        const ImVec2 srcImgMin = ImGui::GetItemRectMin();
        const ImVec2 srcImgMax = ImGui::GetItemRectMax();
        const ImVec2 srcImgSize(srcImgMax.x - srcImgMin.x, srcImgMax.y - srcImgMin.y);
        const bool srcImgHovered = ImGui::IsItemHovered();

        if (m_ShowBones && m_SourceSkeleton && srcImgSize.x > 1.0f && srcImgSize.y > 1.0f) {
            const float srcAspect = srcImgSize.x / std::max(1.0f, srcImgSize.y);
            const PerspectiveCamera srcCam = m_RetargetSyncCamera
                ? BuildOrbitCamera(srcAspect, m_SourceFocusCenter, m_SourceFocusRadius, m_CameraYaw, m_CameraPitch, m_CameraZoom, m_CameraPanOffset)
                : BuildOrbitCamera(srcAspect, m_SourceFocusCenter, m_SourceFocusRadius, m_SourceCameraYaw, m_SourceCameraPitch, m_SourceCameraZoom, m_SourceCameraPanOffset);
            RenderViewportBoneOverlay(
                dl, srcImgMin, srcImgMax,
                m_SourceSkeleton.get(), m_SourcePreviewScene.get(), m_SourcePreviewActor,
                GetCurrentSourcePreviewGlobalMatrices(), srcCam, m_SourceFocusRadius,
                {}, {}, true);
        } else if (!m_SourceSkeleton) {
            ImGui::SetCursorScreenPos(ImVec2(srcImgMin.x, srcImgMin.y + std::max(12.0f, viewH * 0.30f)));
            EditorWidgets::DrawEmptyState(EditorIconId::Joint, "No Source Rig",
                                          "Select a source Skeleton in Setup to compare.");
        }

        // Top-Left Floating HUD Pill: Source Tag + Mesh Combo
        bool hudHovered = false;
        ImGui::SetCursorScreenPos(ImVec2(srcImgMin.x + 10.0f, srcImgMin.y + 10.0f));
        ImDrawListSplitter srcLeftSplit;
        EditorWidgets::BeginFloatingHudPill(srcLeftSplit, ImVec2(6.0f, 3.0f));
        {
            const std::string curSrcMesh = m_SourceMeshPath.empty()
                ? "Source"
                : StripAssetExtension(PathToUtf8(m_SourceMeshPath.filename()));
            ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, EditorTheme::BgHover);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 2.0f));
            ImGui::SetNextItemWidth(std::clamp(srcImgSize.x - 165.0f, 68.0f, 150.0f));
            if (ImGui::BeginCombo("##RetargetSrcMeshCombo", curSrcMesh.c_str())) {
                for (const auto& candidate : m_CompatibleSourceMeshPaths) {
                    const bool selected = PathsReferToSameFile(candidate, m_SourceMeshPath);
                    if (ImGui::Selectable(StripAssetExtension(PathToUtf8(candidate.filename())).c_str(), selected)) {
                        SetRetargetSourceMeshPath(candidate);
                    }
                }
                ImGui::EndCombo();
            }
            hudHovered |= ImGui::IsItemHovered() || ImGui::IsPopupOpen("##RetargetSrcMeshCombo");
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(2);
        }
        EditorWidgets::EndFloatingHudPill(srcLeftSplit, ImVec2(6.0f, 3.0f), 6.0f);

        // Top-Right Floating HUD Pill: Sync Play / Sync Cam
        if (srcImgSize.x >= 210.0f) {
            ImGui::SetCursorScreenPos(ImVec2(srcImgMax.x - 134.0f, srcImgMin.y + 10.0f));
            ImDrawListSplitter srcRightSplit;
            EditorWidgets::BeginFloatingHudPill(srcRightSplit, ImVec2(4.0f, 3.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3.0f, 0.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3.0f);
            auto syncChip = [&](const char* lbl, bool& flag, const char* tip) {
                if (flag) {
                    ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::AccentPrimarySoft);
                    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::AccentPrimaryHover);
                } else {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
                    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::TextSecondary);
                }
                if (ImGui::SmallButton(lbl)) flag = !flag;
                hudHovered |= ImGui::IsItemHovered();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tip);
                ImGui::PopStyleColor(2);
            };
            syncChip("Sync Play", m_RetargetSyncPlayback, "Synchronize source & target timeline playback");
            ImGui::SameLine();
            syncChip("Cam", m_RetargetSyncCamera, "Synchronize camera orbit with target viewport");
            ImGui::PopStyleVar(2);
            EditorWidgets::EndFloatingHudPill(srcRightSplit, ImVec2(4.0f, 3.0f), 6.0f);
        }

        if (!m_RetargetSyncCamera && srcImgHovered && !hudHovered) {
            const ImGuiIO& io = ImGui::GetIO();
            const bool altDrag = io.KeyAlt && ImGui::IsMouseDragging(ImGuiMouseButton_Left);
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Right) || altDrag) {
                const ImGuiMouseButton btn = altDrag ? ImGuiMouseButton_Left : ImGuiMouseButton_Right;
                const ImVec2 delta = ImGui::GetMouseDragDelta(btn);
                ImGui::ResetMouseDragDelta(btn);
                m_SourceCameraYaw -= delta.x * 0.45f;
                m_SourceCameraPitch = std::clamp(m_SourceCameraPitch + delta.y * 0.45f, -85.0f, 85.0f);
            }
            const float wheel = io.MouseWheel;
            if (std::abs(wheel) > 1e-3f) {
                m_SourceCameraZoom = std::clamp(m_SourceCameraZoom * (1.0f - wheel * 0.1f), 0.2f, 5.0f);
            }
        }

        // Bottom matte scrub dock
        const ImVec2 dockMin(panePos.x + 1.0f, panePos.y + viewH + 1.0f);
        const ImVec2 dockMax(panePos.x + width - 1.0f, panePos.y + height - 1.0f);
        dl->AddRectFilled(dockMin, dockMax, EditorTheme::ToU32(EditorTheme::BgElevated), 6.0f, ImDrawFlags_RoundCornersBottom);
        dl->AddLine(ImVec2(dockMin.x, dockMin.y), ImVec2(dockMax.x, dockMin.y),
                    EditorTheme::ToU32(EditorTheme::BorderSubtle), 1.0f);

        const float srcDur = std::max(0.001f, m_SourceClipRuntime ? m_SourceClipDef.Duration : 1.0f);
        float srcT = m_SourcePreviewTimeSeconds;
        ImGui::SetCursorPos(ImVec2(10.0f, viewH + 6.0f));
        ImGui::TextColored(EditorTheme::TextSecondary, "Source  ·  %.2fs / %.2fs", srcT, srcDur);
        ImGui::SetCursorPos(ImVec2(10.0f, viewH + 25.0f));
        const float railW = std::max(32.0f, width - 20.0f);
        const ImVec2 railPos = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##SrcScrubRail", ImVec2(railW, 12.0f));
        if (ImGui::IsItemActive()) {
            const float f = std::clamp((ImGui::GetIO().MousePos.x - railPos.x) / railW, 0.0f, 1.0f);
            m_Playing = false;
            SetSourcePreviewTimeSeconds(f * srcDur);
        }
        const float sf = std::clamp(m_SourcePreviewTimeSeconds / srcDur, 0.0f, 1.0f);
        const float rMid = railPos.y + 6.0f;
        dl->AddRectFilled(ImVec2(railPos.x, rMid - 2.0f), ImVec2(railPos.x + railW, rMid + 2.0f),
                          EditorTheme::ToU32(EditorTheme::BgInput), 2.0f);
        if (sf > 0.002f) {
            dl->AddRectFilled(ImVec2(railPos.x, rMid - 2.0f), ImVec2(railPos.x + sf * railW, rMid + 2.0f),
                              EditorTheme::ToU32(EditorTheme::CompileCyan), 2.0f);
        }
        dl->AddRectFilled(ImVec2(railPos.x + sf * railW - 2.0f, rMid - 4.5f),
                          ImVec2(railPos.x + sf * railW + 2.0f, rMid + 4.5f),
                          EditorTheme::ToU32(EditorTheme::TextPrimary), 2.0f);

        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    void AnimationStudioPanel::RenderRetargetSetupTab() {
        const auto& def = m_RetargetDoc.GetDefinition();
        const std::string srcSkelName = m_SourceSkeletonPath.empty() ? "Unassigned" : StripAssetExtension(PathToUtf8(m_SourceSkeletonPath.filename()));
        const std::string tgtSkelName = m_SkeletonPath.empty() ? "Unassigned" : StripAssetExtension(PathToUtf8(m_SkeletonPath.filename()));

        if (EditorWidgets::BeginComponentCardSvg("RetargetRigCard", "Skeletons & Source Clip", EditorIconId::Joint, true)) {
            if (EditorWidgets::BeginPropertyGrid("##RetargetRigGrid", 0.34f)) {
                EditorWidgets::PropertyRow("Profile");
                ImGui::TextColored(EditorTheme::TextPrimary, "%s", def.Name.c_str());

                EditorWidgets::PropertyRow("Source Skeleton");
                ImGui::TextColored(m_SourceSkeletonPath.empty() ? EditorTheme::TextMuted : EditorTheme::TextPrimary,
                                   "%s", srcSkelName.c_str());
                ImGui::SameLine(0.0f, 8.0f);
                if (ImGui::SmallButton("Pick...##PickSrcSkel")) {
                    const auto dir = !m_SourceSkeletonPath.empty() ? m_SourceSkeletonPath.parent_path() : FileSystem::GetAssetDirectory();
                    const std::string picked = FileDialogs::OpenFile("Skeleton Asset (*.kiteasset)\0*.kiteasset\0", PathToUtf8(dir).c_str());
                    if (!picked.empty()) SetRetargetSourceSkeleton(PathFromUtf8(picked));
                }

                EditorWidgets::PropertyRow("Target Skeleton");
                ImGui::TextColored(m_SkeletonPath.empty() ? EditorTheme::TextMuted : EditorTheme::TextPrimary,
                                   "%s", tgtSkelName.c_str());
                ImGui::SameLine(0.0f, 8.0f);
                if (ImGui::SmallButton("Pick...##PickTgtSkel")) {
                    const auto dir = !m_SkeletonPath.empty() ? m_SkeletonPath.parent_path() : FileSystem::GetAssetDirectory();
                    const std::string picked = FileDialogs::OpenFile("Skeleton Asset (*.kiteasset)\0*.kiteasset\0", PathToUtf8(dir).c_str());
                    if (!picked.empty()) SetRetargetTargetSkeleton(PathFromUtf8(picked));
                }

                EditorWidgets::PropertyRow("Source Clip");
                const std::string clipLabel = m_SourceClipPath.empty() ? "<Select Clip>" : StripAssetExtension(PathToUtf8(m_SourceClipPath.filename()));
                const float browseW = 68.0f;
                ImGui::SetNextItemWidth(std::max(80.0f, ImGui::GetContentRegionAvail().x - browseW - 6.0f));
                if (ImGui::BeginCombo("##RetargetSrcClipCombo", clipLabel.c_str())) {
                    for (const auto& candidate : m_CompatibleSourceClipPaths) {
                        const bool selected = PathsReferToSameFile(candidate, m_SourceClipPath);
                        if (ImGui::Selectable(StripAssetExtension(PathToUtf8(candidate.filename())).c_str(), selected)) {
                            SetRetargetSourceClip(candidate);
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (ImGui::Button("Browse##RetargetClipBrowse", ImVec2(browseW, 0.0f))) {
                    const auto dir = !m_SourceClipPath.empty() ? m_SourceClipPath.parent_path() : FileSystem::GetAssetDirectory();
                    const std::string picked = FileDialogs::OpenFile("Clip Asset (*.kiteasset)\0*.kiteasset\0", PathToUtf8(dir).c_str());
                    if (!picked.empty()) SetRetargetSourceClip(PathFromUtf8(picked));
                }

                EditorWidgets::PropertyRow("Live Preview");
                ImGui::Checkbox("##RetargetLivePrevToggle", &m_RetargetLiveRuntimePreview);
                EditorWidgets::EndPropertyGrid();
            }
            EditorWidgets::EndComponentCard();
        }

        if (EditorWidgets::BeginComponentCardSvg("RetargetBakeCard", "Bake Output", EditorIconId::Animation, true)) {
            if (EditorWidgets::BeginPropertyGrid("##RetargetBakeGrid", 0.34f)) {
                EditorWidgets::PropertyRow("Clip Name");
                ImGui::InputTextWithHint("##RetargetBakeName", "Baked clip name...", m_BakeOutputNameBuf, sizeof(m_BakeOutputNameBuf));

                EditorWidgets::PropertyRow("Output Path");
                ImGui::InputTextWithHint("##RetargetBakeOut", "animations/baked.kiteasset", m_BakeOutputPathBuf, sizeof(m_BakeOutputPathBuf));
                EditorWidgets::EndPropertyGrid();
            }
            ImGui::Spacing();
            if (EditorWidgets::AccentButton("Bake / Rebake Target Clip", EditorTheme::AccentPrimary, ImVec2(190.0f, 26.0f))) {
                if (m_BakeOutputPathBuf[0] != '\0') {
                    BakeRetargetTargetClip(PathFromUtf8(m_BakeOutputPathBuf), m_BakeOutputNameBuf);
                }
            }
            ImGui::SameLine(0.0f, 6.0f);
            ImGui::BeginDisabled(m_LastBakedClipPath.empty());
            if (ImGui::Button("Open Baked Clip", ImVec2(126.0f, 26.0f))) {
                OpenBakedRetargetClipInClipMode();
            }
            ImGui::EndDisabled();
            if (!m_LastBakedClipPath.empty()) {
                ImGui::Spacing();
                ImGui::TextColored(EditorTheme::PlayGreen, "Last Baked: %s", PathToUtf8(m_LastBakedClipPath.filename()).c_str());
            }
            EditorWidgets::EndComponentCard();
        }
    }

    void AnimationStudioPanel::RenderRetargetMappingsTab() {
        const auto& def = m_RetargetDoc.GetDefinition();
        if (EditorWidgets::AccentButton("Auto-Map Joints", EditorTheme::AccentPrimary, ImVec2(126.0f, 24.0f))) {
            AutoMapRetargetBones();
        }
        ImGui::SameLine(0.0f, 8.0f);
        char mappedBuf[16];
        std::snprintf(mappedBuf, sizeof(mappedBuf), "%zu", def.JointMappings.size());
        DrawStudioMetricPill("Mapped", mappedBuf);

        if (m_SourceSkeleton && m_Skeleton &&
            !m_SourceSkeleton->GetBones().empty() && !m_Skeleton->GetBones().empty()) {
            ImGui::Spacing();
            const auto& srcBones = m_SourceSkeleton->GetBones();
            const auto& tgtBones = m_Skeleton->GetBones();
            m_NewMapSourceIdx = std::clamp(m_NewMapSourceIdx, 0, static_cast<int>(srcBones.size()) - 1);
            m_NewMapTargetIdx = std::clamp(m_NewMapTargetIdx, 0, static_cast<int>(tgtBones.size()) - 1);
            const float comboW = std::max(80.0f, (ImGui::GetContentRegionAvail().x - 130.0f) * 0.5f);
            ImGui::SetNextItemWidth(comboW);
            if (ImGui::BeginCombo("##NewMapSrc", srcBones[m_NewMapSourceIdx].Name.c_str())) {
                for (int i = 0; i < static_cast<int>(srcBones.size()); ++i) {
                    if (ImGui::Selectable(srcBones[i].Name.c_str(), i == m_NewMapSourceIdx)) m_NewMapSourceIdx = i;
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine(0.0f, 4.0f);
            ImGui::SetNextItemWidth(comboW);
            if (ImGui::BeginCombo("##NewMapTgt", tgtBones[m_NewMapTargetIdx].Name.c_str())) {
                for (int i = 0; i < static_cast<int>(tgtBones.size()); ++i) {
                    if (ImGui::Selectable(tgtBones[i].Name.c_str(), i == m_NewMapTargetIdx)) m_NewMapTargetIdx = i;
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine(0.0f, 6.0f);
            ImGui::Checkbox("Req##NewMapReq", &m_NewMapRequired);
            ImGui::SameLine(0.0f, 6.0f);
            if (EditorWidgets::AccentButton(KITE_ICON_PLUS " Map##AddMap", EditorTheme::AccentPrimary, ImVec2(56.0f, ImGui::GetFrameHeight()))) {
                RetargetJointMapping m;
                m.MappingId = GenerateAnimationId();
                m.SourceBoneName = srcBones[m_NewMapSourceIdx].Name;
                m.TargetBoneName = tgtBones[m_NewMapTargetIdx].Name;
                m.ChainRole = InferRetargetChainRole(m.TargetBoneName);
                m.Required = m_NewMapRequired;
                AddRetargetMapping(m);
            }
        }

        ImGui::Spacing();
        if (def.JointMappings.empty()) {
            EditorWidgets::DrawEmptyState(EditorIconId::Joint, "No Joint Mappings",
                                          "Bind Source and Target skeletons, then click Auto-Map Joints.");
            return;
        }

        ImGui::BeginChild("##RetargetMappingList", ImVec2(0.0f, 0.0f), false);
        for (const auto& m : def.JointMappings) {
            ImGui::PushID(m.MappingId.c_str());
            const bool selected = (m_SelectedMappingId == m.MappingId);
            std::string row = m.SourceBoneName + "  ->  " + m.TargetBoneName + "  [" + RetargetChainRoleLabel(m.ChainRole) + "]";
            if (ImGui::Selectable(row.c_str(), selected, ImGuiSelectableFlags_AllowOverlap, ImVec2(std::max(80.0f, ImGui::GetContentRegionAvail().x - 28.0f), 0.0f))) {
                m_SelectedMappingId = m.MappingId;
            }
            ImGui::SameLine(0.0f, 4.0f);
            if (EditorWidgets::HudIconButton("##DelMapBtn", KITE_ICON_TRASH, false, "Remove Mapping", {}, ImVec2(22.0f, 20.0f))) {
                RemoveRetargetMapping(m.MappingId);
                ImGui::PopID();
                break;
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
    }

    void AnimationStudioPanel::RenderRetargetAlignmentTab() {
        const auto& def = m_RetargetDoc.GetDefinition();
        if (EditorWidgets::BeginComponentCardSvg("RetargetAlignCard", "Alignment & Root Policy", EditorIconId::Settings, true)) {
            if (EditorWidgets::BeginPropertyGrid("##RetargetAlignGrid", 0.36f)) {
                EditorWidgets::PropertyRow("Strictness");
                int strictIdx = static_cast<int>(def.TransformStrictness);
                const char* strictItems[] = { "StrictRotationOnly", "PreserveTargetOffsets" };
                if (ImGui::Combo("##RetargetStrict", &strictIdx, strictItems, 2)) {
                    UpdateRetargetSettings(def.SourceRootBoneName, def.TargetRootBoneName, def.SourceToTargetBasisRotation,
                                           static_cast<RetargetTransformStrictness>(strictIdx),
                                           def.RootTranslationPolicy, def.RootTranslationScale,
                                           def.SampleRate, def.UseExplicitReferencePoses);
                }

                EditorWidgets::PropertyRow("Root Policy");
                int policyIdx = static_cast<int>(def.RootTranslationPolicy);
                const char* policyItems[] = { "InPlace", "TransferScaled", "TransferProportional" };
                if (ImGui::Combo("##RetargetRootPolicy", &policyIdx, policyItems, 3)) {
                    UpdateRetargetSettings(def.SourceRootBoneName, def.TargetRootBoneName, def.SourceToTargetBasisRotation,
                                           def.TransformStrictness, static_cast<RetargetRootTranslationPolicy>(policyIdx),
                                           def.RootTranslationScale, def.SampleRate, def.UseExplicitReferencePoses);
                }

                EditorWidgets::PropertyRow("Root Scale");
                float scale = def.RootTranslationScale;
                if (ImGui::DragFloat("##RetargetRootScale", &scale, 0.02f, 0.01f, 10.0f, "%.2f")) {
                    UpdateRetargetSettings(def.SourceRootBoneName, def.TargetRootBoneName, def.SourceToTargetBasisRotation,
                                           def.TransformStrictness, def.RootTranslationPolicy,
                                           std::max(0.01f, scale), def.SampleRate, def.UseExplicitReferencePoses);
                }

                EditorWidgets::PropertyRow("Sample Rate");
                int sampleRate = static_cast<int>(def.SampleRate);
                if (ImGui::DragInt("##RetargetSampleRate", &sampleRate, 1.0f, 5, 120, "%d Hz")) {
                    UpdateRetargetSettings(def.SourceRootBoneName, def.TargetRootBoneName, def.SourceToTargetBasisRotation,
                                           def.TransformStrictness, def.RootTranslationPolicy,
                                           def.RootTranslationScale, static_cast<uint32_t>(std::max(5, sampleRate)), def.UseExplicitReferencePoses);
                }

                EditorWidgets::PropertyRow("Basis Rot");
                const glm::vec3 basisEuler = glm::degrees(glm::eulerAngles(def.SourceToTargetBasisRotation));
                float basisArr[3] = { basisEuler.x, basisEuler.y, basisEuler.z };
                if (EditorWidgets::DrawVec3Control("##RetargetBasisRot", basisArr, 0.0f, 1.0f)) {
                    const glm::quat q = glm::normalize(glm::quat(glm::radians(glm::vec3(basisArr[0], basisArr[1], basisArr[2]))));
                    UpdateRetargetSettings(def.SourceRootBoneName, def.TargetRootBoneName, q,
                                           def.TransformStrictness, def.RootTranslationPolicy,
                                           def.RootTranslationScale, def.SampleRate, def.UseExplicitReferencePoses);
                }
                EditorWidgets::EndPropertyGrid();
            }
            EditorWidgets::EndComponentCard();
        }

        if (EditorWidgets::BeginComponentCardSvg("RetargetRefPoseCard", "Reference Pose Overrides", EditorIconId::Joint, true)) {
            if (EditorWidgets::BeginPropertyGrid("##RetargetRefPoseGrid", 0.44f)) {
                EditorWidgets::PropertyRow("Explicit Ref Poses");
                bool explicitRef = def.UseExplicitReferencePoses;
                if (ImGui::Checkbox("##RetargetExplicitRef", &explicitRef)) {
                    UpdateRetargetSettings(def.SourceRootBoneName, def.TargetRootBoneName, def.SourceToTargetBasisRotation,
                                           def.TransformStrictness, def.RootTranslationPolicy,
                                           def.RootTranslationScale, def.SampleRate, explicitRef);
                }
                EditorWidgets::PropertyRow("Override Count");
                ImGui::TextColored(EditorTheme::TextSecondary, "Src: %zu  ·  Tgt: %zu",
                                   def.SourceReferencePose.size(), def.TargetReferencePose.size());
                EditorWidgets::EndPropertyGrid();
            }
            ImGui::Spacing();
            if (ImGui::SmallButton("Clear Src Ref")) ClearRetargetReferencePoseOverrides(true);
            ImGui::SameLine(0.0f, 6.0f);
            if (ImGui::SmallButton("Clear Tgt Ref")) ClearRetargetReferencePoseOverrides(false);
            EditorWidgets::EndComponentCard();
        }
    }

    void AnimationStudioPanel::RenderRetargetDiagnosticsTab() {
        const auto& errs = m_RetargetDoc.GetLastBakeErrors();
        const auto& diags = m_RetargetDoc.GetLastBakeDiagnostics();
        const auto* ready = m_RetargetDoc.GetLastReadyBakedClip();
        if (EditorWidgets::BeginComponentCardSvg("RetargetDiagCard", "Bake Diagnostics", EditorIconId::Info, true)) {
            char chBuf[16], cvBuf[16], evBuf[16], erBuf[16];
            std::snprintf(chBuf, sizeof(chBuf), "%zu", ready ? ready->Channels.size() : size_t(0));
            std::snprintf(cvBuf, sizeof(cvBuf), "%zu", ready ? ready->Curves.size() : size_t(0));
            std::snprintf(evBuf, sizeof(evBuf), "%zu", ready ? ready->Events.size() : size_t(0));
            std::snprintf(erBuf, sizeof(erBuf), "%zu", errs.size());
            const ImVec4 errCol = errs.empty() ? EditorTheme::PlayGreen : EditorTheme::StopRed;
            DrawStudioMetricPill("Channels", chBuf); ImGui::SameLine(0.0f, 4.0f);
            DrawStudioMetricPill("Curves", cvBuf); ImGui::SameLine(0.0f, 4.0f);
            DrawStudioMetricPill("Events", evBuf); ImGui::SameLine(0.0f, 4.0f);
            DrawStudioMetricPill("Errors", erBuf, &errCol);
            ImGui::Spacing();

            if (ready) {
                ImGui::TextColored(EditorTheme::PlayGreen, "Preview Ready: %s", ready->Name.c_str());
            } else {
                ImGui::TextDisabled("Preview not baked yet.");
            }
            if (!errs.empty()) {
                ImGui::Spacing();
                for (size_t ei = 0; ei < errs.size(); ++ei) {
                    const std::string bid = "##RetargetErr_" + std::to_string(ei);
                    EditorWidgets::DrawValidationBadge(bid.c_str(), EditorWidgets::ValidationSeverity::Error, errs[ei].c_str());
                }
            }
            if (!diags.empty()) {
                ImGui::Spacing();
                for (size_t di = 0; di < diags.size(); ++di) {
                    const std::string bid = "##RetargetDiag_" + std::to_string(di);
                    EditorWidgets::DrawValidationBadge(bid.c_str(), EditorWidgets::ValidationSeverity::Warning, diags[di].c_str());
                }
            }
            EditorWidgets::EndComponentCard();
        }
    }

    void AnimationStudioPanel::RenderRetargetMode(float height) {
        const float paneW = ImGui::GetContentRegionAvail().x;
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 34.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimRetargetInspector", ImVec2(paneW, height), false);
        DrawStudioPaneShell(ImGui::GetWindowDrawList(), panePos, ImVec2(panePos.x + paneW, panePos.y + height), kHeaderH);

        ImGui::SetCursorPos(ImVec2(4.0f, 2.0f));
        static const StudioTabItem kRetargetTabs[] = {
            { "Setup",     nullptr, false },
            { "Mappings",  nullptr, false },
            { "Alignment", nullptr, false },
            { "Diag",      nullptr, false }
        };
        int activeTab = static_cast<int>(m_RetargetTab);
        if (DrawUnderlineTabStrip("##RetargetTabs", kRetargetTabs, 4, activeTab, 30.0f)) {
            m_RetargetTab = static_cast<RetargetAuthoringTab>(activeTab);
        }

        ImGui::SetCursorPos(ImVec2(paneW - 32.0f, 5.0f));
        if (EditorWidgets::HudIconButton("##RetargetReloadBtn", KITE_ICON_REFRESH, false, "Reload Retarget Profile", {}, ImVec2(24.0f, 24.0f))) {
            ReloadRetargetDocument(false);
        }

        ImGui::SetCursorPos(ImVec2(10.0f, kHeaderH + 8.0f));
        ImGui::BeginChild("##AnimRetargetBody", ImVec2(std::max(40.0f, paneW - 20.0f), std::max(40.0f, height - kHeaderH - 12.0f)), false);
        switch (m_RetargetTab) {
            case RetargetAuthoringTab::Setup:       RenderRetargetSetupTab(); break;
            case RetargetAuthoringTab::Mappings:    RenderRetargetMappingsTab(); break;
            case RetargetAuthoringTab::Alignment:   RenderRetargetAlignmentTab(); break;
            case RetargetAuthoringTab::Diagnostics: RenderRetargetDiagnosticsTab(); break;
        }
        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }


} // namespace Kite
