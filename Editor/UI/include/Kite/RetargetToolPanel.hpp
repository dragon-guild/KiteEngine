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

#pragma once

#include <Kite/AnimationDefinition.hpp>
#include <Kite/AnimationRetargeter.hpp>
#include <Kite/Animator.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/RetargetEditorDocument.hpp>
#include <Kite/RuntimeRetargetTable.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/SceneSerializer.hpp>
#include <Kite/SkeletalPreviewViewport.hpp>
#include <Kite/Skeleton.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <imgui.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace Kite {

    class ImGuiLayer;

    enum class RetargetWizardStep : uint8_t {
        SourceAndTarget = 0,
        MapAndAlign = 1,
        PreviewAndBake = 2
    };

    struct RetargetBatchClipResult {
        std::filesystem::path SourceClipPath;
        std::filesystem::path OutputClipPath;
        bool Success = false;
        std::string Message;
    };

    /**
     * Dedicated 3-step Retarget Tool workspace (WorkspaceTabKind::Retarget).
     * Hosts two synced SkeletalPreviewViewport instances (Source & Target)
     * with a guided Stepper (1. Source & Target -> 2. Map & Align -> 3. Preview & Bake),
     * Auto-Map, T/A-Pose alignment, Live Runtime Retarget, and Single/Batch Bake.
     */
    class RetargetToolPanel {
    public:
        RetargetToolPanel();
        ~RetargetToolPanel();

        RetargetToolPanel(const RetargetToolPanel&) = delete;
        RetargetToolPanel& operator=(const RetargetToolPanel&) = delete;

        // Lifecycle
        void InitRHI(ImGuiLayer* imguiLayer);
        void SetSceneContext(Scene* scene, const SceneSerializerContext* serializerContext = nullptr);
        void SetSceneRenderSettings(const SceneRenderSettings& settings);
        void Shutdown();
        void TickBackground();
        void RenderWorkspaceView(const ImVec2& pos, const ImVec2& size, std::string_view windowID = {});

        void SetOpen(bool open) noexcept { m_IsOpen = open; }
        bool IsOpen() const noexcept { return m_IsOpen; }

        // Documents & wizard step
        bool OpenAsset(const std::filesystem::path& path, std::string* outError = nullptr);
        void NewProfile(const std::string& name = "NewRetargetProfile");
        RetargetWizardStep GetStep() const noexcept { return m_Step; }
        void SetStep(RetargetWizardStep step) noexcept { m_Step = step; }
        bool IsStep1Ready() const noexcept { return m_SourceSkeleton != nullptr && m_TargetSkeleton != nullptr; }
        bool IsStep2Ready() const noexcept { return IsStep1Ready() && !m_Document.GetDefinition().JointMappings.empty(); }

        std::optional<std::filesystem::path> GetCurrentPath() const;
        std::string GetWorkspaceTitle() const;
        bool IsDirty() const noexcept { return m_Document.IsDirty(); }
        bool SaveDocument(std::string* outError = nullptr);
        bool SaveDocumentAs(const std::filesystem::path& path, std::string* outError = nullptr);
        bool DiscardChanges(std::string* outError = nullptr);
        void RelocateCleanDocument(const std::filesystem::path& newPath);

        // Skeletons, meshes & clips
        bool SetSourceSkeleton(const std::filesystem::path& skelPath, std::string* outError = nullptr);
        bool SetTargetSkeleton(const std::filesystem::path& skelPath, std::string* outError = nullptr);
        void SetTargetSkeletonPath(const std::filesystem::path& skelPath);
        bool SetSourceClip(const std::filesystem::path& clipPath, std::string* outError = nullptr);
        void SetSourceMeshPath(const std::filesystem::path& meshPath);
        void SetTargetMeshPath(const std::filesystem::path& meshPath);
        void RefreshCompatibleAssets();

        const std::filesystem::path& GetSourceSkeletonPath() const noexcept { return m_SourceSkeletonPath; }
        const std::filesystem::path& GetTargetSkeletonPath() const noexcept { return m_TargetSkeletonPath; }
        const std::shared_ptr<const Skeleton>& GetSourceSkeleton() const noexcept { return m_SourceSkeleton; }
        const std::shared_ptr<const Skeleton>& GetTargetSkeleton() const noexcept { return m_TargetSkeleton; }
        const SkeletonDefinition& GetSourceSkeletonDefinition() const noexcept { return m_SourceSkeletonDef; }
        const SkeletonDefinition& GetTargetSkeletonDefinition() const noexcept { return m_TargetSkeletonDef; }
        const std::filesystem::path& GetSourceMeshPath() const noexcept { return m_SourceMeshPath; }
        const std::filesystem::path& GetTargetMeshPath() const noexcept { return m_TargetMeshPath; }
        const std::filesystem::path& GetSourceClipPath() const noexcept { return m_SourceClipPath; }
        const AnimationClipDefinition& GetSourceClipDefinition() const noexcept { return m_SourceClipDef; }
        const std::vector<std::filesystem::path>& GetCompatibleSourceMeshPaths() const noexcept { return m_CompatibleSourceMeshPaths; }
        const std::vector<std::filesystem::path>& GetCompatibleTargetMeshPaths() const noexcept { return m_CompatibleTargetMeshPaths; }
        const std::vector<std::filesystem::path>& GetCompatibleSourceClipPaths() const noexcept { return m_CompatibleSourceClipPaths; }
        const std::vector<std::filesystem::path>& GetAllSkeletonPaths() const noexcept { return m_AllSkeletonPaths; }

        // Mapping & reference pose alignment
        bool AddMapping(const RetargetJointMapping& mapping, std::string* outError = nullptr);
        bool UpdateMapping(const RetargetJointMapping& mapping, std::string* outError = nullptr);
        bool RemoveMapping(const AnimationId& mappingId, std::string* outError = nullptr);
        size_t AutoMapBones(std::string* outError = nullptr);
        bool UpdateSettings(const std::string& sourceRootBone,
                            const std::string& targetRootBone,
                            const glm::quat& basisRotation,
                            RetargetTransformStrictness strictness,
                            RetargetRootTranslationPolicy rootPolicy,
                            float rootTranslationScale,
                            uint32_t sampleRate,
                            bool useExplicitRefPoses,
                            std::string* outError = nullptr);
        bool SetReferencePoseOverride(bool isSource,
                                      const std::string& boneName,
                                      const BoneTransform& localTransform,
                                      std::string* outError = nullptr);
        bool ClearReferencePoseOverrides(bool isSource, std::string* outError = nullptr);

        // Preview, sync & playback
        void SetSyncCamera(bool sync) noexcept { m_SyncCamera = sync; }
        bool GetSyncCamera() const noexcept { return m_SyncCamera; }
        void SetSyncPlayback(bool sync) noexcept { m_SyncPlayback = sync; }
        bool GetSyncPlayback() const noexcept { return m_SyncPlayback; }
        void SetLiveRuntimePreview(bool enabled) noexcept { m_LiveRuntimePreview = enabled; }
        bool IsLiveRuntimePreview() const noexcept { return m_LiveRuntimePreview; }
        void SetPlaying(bool playing) noexcept { m_Playing = playing; }
        bool IsPlaying() const noexcept { return m_Playing; }
        void SetLooping(bool looping) noexcept { m_Looping = looping; }
        bool IsLooping() const noexcept { return m_Looping; }
        void SetPreviewTimeSeconds(float timeSeconds);
        float GetPreviewTimeSeconds() const noexcept { return m_PreviewTimeSeconds; }

        bool EvaluateRetargetPreview();
        bool EvaluateLiveRuntimeRetargetPreview(std::string* outError = nullptr);
        const std::shared_ptr<const RuntimeRetargetTable>& GetLastRuntimeRetargetTable() const noexcept { return m_RuntimeRetargetTable; }
        const std::vector<std::string>& GetBakeErrors() const noexcept { return m_Document.GetLastBakeErrors(); }
        const std::vector<std::string>& GetBakeDiagnostics() const noexcept { return m_Document.GetLastBakeDiagnostics(); }
        const AnimationClipDefinition* GetLastReadyBakedClip() const noexcept { return m_Document.GetLastReadyBakedClip(); }

        // Baking (Single & Batch)
        RetargetBakeResult BakeTargetClip(const std::filesystem::path& outputPath,
                                          const std::string& outputClipName = "",
                                          std::string* outError = nullptr);
        std::vector<RetargetBatchClipResult> BatchBakeClips(const std::vector<std::filesystem::path>& sourceClips,
                                                            const std::filesystem::path& outputDir,
                                                            const std::string& nameSuffix = "_Retargeted");
        bool OpenBakedClipInAnimationStudio(std::string* outError = nullptr);
        const std::filesystem::path& GetLastBakedClipPath() const noexcept { return m_LastBakedClipPath; }
        const std::vector<RetargetBatchClipResult>& GetLastBatchResults() const noexcept { return m_LastBatchResults; }

        SkeletalPreviewViewport& SourceViewport() noexcept { return m_SourceViewport; }
        const SkeletalPreviewViewport& SourceViewport() const noexcept { return m_SourceViewport; }
        SkeletalPreviewViewport& TargetViewport() noexcept { return m_TargetViewport; }
        const SkeletalPreviewViewport& TargetViewport() const noexcept { return m_TargetViewport; }
        RetargetEditorDocument& Document() noexcept { return m_Document; }
        const RetargetEditorDocument& Document() const noexcept { return m_Document; }
        const std::string& GetStatusMessage() const noexcept { return m_StatusMessage; }
        uint64_t GetBackgroundTickCount() const noexcept { return m_BackgroundTickCount; }

        void SetOnPublishedCallback(std::function<void(const std::filesystem::path&)> cb) { m_OnPublished = std::move(cb); }
        void SetOnOpenClipInAnimationStudioCallback(std::function<void(const std::filesystem::path&)> cb) {
            m_OnOpenClipInAnimationStudio = std::move(cb);
        }

    private:
        void RenderWorkspaceContents();
        void RenderTopStepperBar(float width);
        void RenderDualViewportArea(float width, float height);
        void RenderStepSetupView(float width, float height);
        void RenderStepMappingView(float width, float height);
        void RenderStepBakeView(float width, float height);

        bool LoadSkeletonSide(bool isSource, const std::filesystem::path& skelPath, bool updateDocument, std::string* outError);
        void LoadRigFromReference(bool isSource, const std::string& skeletonRef, const std::string& ownerPath);
        void DiscoverAllSkeletonPaths();
        void RefreshAfterUndoRedo();
        void UpdatePreviewPoses(float targetTime, float sourceTime);
        void AdvancePlayback(float dt);
        void SyncReferencePoseGizmoCallbacks();
        std::vector<glm::mat4> ComputeViewportGlobals(bool isSource) const;

    private:
        bool m_IsOpen = false;
        Scene* m_HostScene = nullptr;
        const SceneSerializerContext* m_SerializerContext = nullptr;

        RetargetEditorDocument m_Document;
        RetargetWizardStep m_Step = RetargetWizardStep::SourceAndTarget;
        float m_DualViewportRatio = 0.56f;

        // Source & Target rigs/assets
        std::filesystem::path m_SourceSkeletonPath;
        std::filesystem::path m_TargetSkeletonPath;
        SkeletonDefinition m_SourceSkeletonDef;
        SkeletonDefinition m_TargetSkeletonDef;
        std::shared_ptr<const Skeleton> m_SourceSkeleton;
        std::shared_ptr<const Skeleton> m_TargetSkeleton;
        std::filesystem::path m_SourceMeshPath;
        std::filesystem::path m_TargetMeshPath;
        std::filesystem::path m_SourceClipPath;
        AnimationClipDefinition m_SourceClipDef;
        std::shared_ptr<const AnimationClip> m_SourceClipRuntime;
        std::vector<std::filesystem::path> m_CompatibleSourceMeshPaths;
        std::vector<std::filesystem::path> m_CompatibleTargetMeshPaths;
        std::vector<std::filesystem::path> m_CompatibleSourceClipPaths;
        std::vector<std::filesystem::path> m_AllSkeletonPaths;

        // Runtime preview animators
        std::shared_ptr<const CompiledControllerProgram> m_SourcePreviewProgram;
        std::shared_ptr<Animator> m_SourcePreviewAnimator;
        std::shared_ptr<const AnimationClip> m_BakedPreviewClip;
        std::shared_ptr<const CompiledControllerProgram> m_TargetPreviewProgram;
        std::shared_ptr<Animator> m_TargetPreviewAnimator;
        std::shared_ptr<const RuntimeRetargetTable> m_RuntimeRetargetTable;
        uint64_t m_EvaluatedRev = 0;

        // Dual synced viewports
        SkeletalPreviewViewport m_SourceViewport;
        SkeletalPreviewViewport m_TargetViewport;
        bool m_SyncCamera = true;
        bool m_SyncingCamera = false;
        bool m_SyncPlayback = true;
        bool m_LiveRuntimePreview = false;
        bool m_Playing = false;
        bool m_Looping = true;
        float m_PreviewTimeSeconds = 0.0f;
        float m_SourcePreviewTimeSeconds = 0.0f;

        // Selection & hover bone sync
        std::string m_SelectedSourceBone;
        std::string m_HoveredSourceBone;
        std::string m_SelectedTargetBone;
        std::string m_HoveredTargetBone;
        std::string m_HoverHighlightSourceBone;
        std::string m_HoverHighlightTargetBone;
        std::string m_SelectedMappingId;
        bool m_AlignSourceActive = true;

        // Single & Batch Bake state
        std::filesystem::path m_LastBakedClipPath;
        char m_BakeOutputNameBuf[128]{};
        char m_BakeOutputPathBuf[512]{};
        char m_BatchOutputDirBuf[512]{};
        char m_BatchSuffixBuf[64]{ "_Retargeted" };
        std::unordered_set<std::string> m_BatchSelectedClips;
        std::vector<RetargetBatchClipResult> m_LastBatchResults;

        std::string m_StatusMessage;
        bool m_StatusIsError = false;
        uint64_t m_BackgroundTickCount = 0;

        std::function<void(const std::filesystem::path&)> m_OnPublished;
        std::function<void(const std::filesystem::path&)> m_OnOpenClipInAnimationStudio;
    };

} // namespace Kite
