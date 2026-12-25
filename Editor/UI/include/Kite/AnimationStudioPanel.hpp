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

#include <Kite/AnimationClip.hpp>
#include <Kite/AnimationDefinition.hpp>
#include <Kite/AnimationMontage.hpp>
#include <Kite/AnimationEditorDocument.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/Animator.hpp>
#include <Kite/AnimatorEditorDocument.hpp>
#include <Kite/ChooserTable.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/CurveEditorWidget.hpp>
#include <Kite/Entity.hpp>
#include <Kite/GuiTextureLease.hpp>
#include <Kite/MirrorDataTable.hpp>
#include <Kite/MotionMatchRewindDebuggerPanel.hpp>
#include <Kite/NodeCanvasWidget.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/PoseSearchSchema.hpp>
#include <Kite/PoseSearchNormalizationSet.hpp>
#include <Kite/RHIViewportDescriptor.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/SceneSerializer.hpp>
#include <Kite/Skeleton.hpp>
#include <Kite/StudioTransformGizmo.hpp>
#include <Kite/PoseSearchDatabase.hpp>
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

    enum class AnimationStudioMode : uint8_t {
        Rig = 0,
        Clip = 1,
        Controller = 2,
        Montage = 4
    };

    enum class AnimationActiveDocKind : uint8_t {
        None = 0,
        Clip = 1,
        Montage = 2
    };

    enum class AnimationBoneDisplayStyle : uint8_t {
        Octahedral = 0,
        Stick = 1,
        Wire = 2
    };

    enum class ClipTrackKind : uint8_t {
        Position = 0,
        Rotation = 1,
        Scale = 2,
        FloatCurve = 3,
        Event = 4,
        SyncMarker = 5,
        MotionWarp = 6,
        PoseSearchWindow = 7
    };

    enum class ClipEditorSubView : uint8_t {
        Split = 0,
        DopeSheet = 1,
        FloatCurves = 2
    };

    struct ClipKeyRef {
        ClipTrackKind TrackKind = ClipTrackKind::Position;
        std::string TrackName;
        size_t KeyIndex = 0;

        bool operator==(const ClipKeyRef& other) const = default;
    };

    struct ClipKeyClipboard {
        ClipTrackKind Kind = ClipTrackKind::Position;
        float AnchorTime = 0.0f;
        std::vector<Keyframe<glm::vec3>> Vec3Keys;
        std::vector<Keyframe<glm::quat>> QuatKeys;
        std::vector<Keyframe<float>> FloatKeys;
        std::vector<AnimationEventDefinition> Events;
        std::vector<SyncMarkerDefinition> SyncMarkers;

        bool HasData() const noexcept {
            return !Vec3Keys.empty() || !QuatKeys.empty() || !FloatKeys.empty() || !Events.empty() || !SyncMarkers.empty();
        }
    };

    struct BonePickResult {
        bool Hit = false;
        int BoneIndex = -1;
        std::string BoneName;
        float ScreenDistancePx = 0.0f;
    };

    enum class ControllerAuthoringTab : uint8_t {
        Inspector = 0,
        Parameters = 1,
        Masks = 2,
        Layers = 3,
        Actions = 4
    };

    enum class ControllerGraphSubMode : uint8_t {
        StateMachine = 0,
        PoseGraph = 1
    };

    enum class RetargetAuthoringTab : uint8_t {
        Setup = 0,
        Mappings = 1,
        Alignment = 2,
        Diagnostics = 3
    };

    struct AnimationAssetHeaderInfo {
        AssetKind Kind = AssetKind::Unknown;
        std::string Name;
        std::string SkeletonRef;
        std::string CompatibilitySignature;
    };

    struct AnimationFiredFeedback {
        bool IsMarker = false;
        std::string Name;
        float ClipTime = 0.0f;
        float RemainingFlashSec = 0.0f;
    };

    struct RigHealthReport {
        float CharacterHeightMeters = 0.0f;
        size_t TotalBoneCount = 0;
        size_t SkinnedBoneCount = 0;
        size_t HelperOrUnweightedBoneCount = 0;
        size_t NegativeScaleBoneCount = 0;
        size_t DegenerateBindBoneCount = 0;
        bool HasMeshSkinningData = false;
        std::vector<std::string> Warnings;

        bool IsHealthy() const noexcept { return Warnings.empty(); }
    };

    struct ControllerLiveTelemetry {
        bool HasValidProgram = false;
        std::string ActiveStateName;
        std::string ActiveHierarchyPath;
        AnimationId ActiveTransitionSourceId;
        AnimationId ActiveTransitionAliasId;
        std::vector<AnimationId> ActiveTransitionConduitIds;
        float NormalizedPhase = 0.0f;
        bool IsTransitioning = false;
        float TransitionProgress = 0.0f;
        bool IsInertializing = false;
        float InertializeProgress = 0.0f;
        uint32_t TotalOps = 0;
        uint32_t ExecutedOps = 0;
        uint32_t PrunedOps = 0;
        uint32_t RequiredRegisters = 0;
        std::vector<std::pair<std::string, float>> CurveValues;
        size_t RecentEventCount = 0;
    };

    class AnimationStudioPanel {
    public:
        AnimationStudioPanel();
        ~AnimationStudioPanel();

        AnimationStudioPanel(const AnimationStudioPanel&) = delete;
        AnimationStudioPanel& operator=(const AnimationStudioPanel&) = delete;

        void InitRHI(ImGuiLayer* imguiLayer);
        void SetSceneContext(Scene* scene, const SceneSerializerContext* serializerContext = nullptr);
        void SetSceneRenderSettings(const SceneRenderSettings& settings);
        void SetMatchSceneRenderPolicy(bool enabled) { m_MatchSceneRenderPolicy = enabled; }
        bool GetMatchSceneRenderPolicy() const noexcept { return m_MatchSceneRenderPolicy; }

        void Shutdown();
        void TickBackground();
        void OnImGuiRender(bool* p_open = nullptr);
        void RenderWorkspaceView(const ImVec2& pos, const ImVec2& size, std::string_view windowID = {});

        void SetOpen(bool open) { m_IsOpen = open; }
        bool IsOpen() const noexcept { return m_IsOpen; }

        // Mode & Shared Rig Context
        AnimationStudioMode GetMode() const noexcept { return m_Mode; }
        void SetMode(AnimationStudioMode mode);
        static const char* ModeLabel(AnimationStudioMode mode) noexcept;

        void NewClipDocument(const std::string& name = "NewClip");
        void NewControllerDocument(const std::string& name = "NewController");
        bool NewLocomotionStarterController(const std::string& name = "LocomotionController", std::string* outError = nullptr);
        void NewMontageDocument(const std::string& name = "NewMontage");
        bool OpenAsset(const std::filesystem::path& path, std::string* outError = nullptr);
        void ResetToUntitled();

        bool MatchesRigContext(const std::filesystem::path& skeletonPath, const std::string& rigSignature) const;
        bool HasOpenAssetPath(const std::filesystem::path& path) const;
        static std::optional<AnimationStudioMode> ModeForAssetKind(AssetKind kind) noexcept;

        const std::filesystem::path& GetSkeletonPath() const noexcept { return m_SkeletonPath; }
        const std::string& GetRigSignature() const noexcept { return m_RigSignature; }
        const std::shared_ptr<const Skeleton>& GetSkeleton() const noexcept { return m_Skeleton; }
        const SkeletonDefinition& GetSkeletonDefinition() const noexcept { return m_SkeletonDef; }
        const SkeletalMeshDefinition& GetPreviewMeshDefinition() const noexcept { return m_PreviewMeshDef; }
        const std::filesystem::path& GetPreviewMeshPath() const noexcept { return m_PreviewMeshPath; }
        void SetPreviewMeshPath(const std::filesystem::path& meshPath);
        std::string GetWorkspaceTitle() const;
        std::optional<std::filesystem::path> GetActiveDocumentPath() const;

        // Multi-document management for EditorLayer::m_DocumentGuard
        AnimationEditorDocument& ClipDocument() noexcept { return m_ClipDoc; }
        const AnimationEditorDocument& ClipDocument() const noexcept { return m_ClipDoc; }
        AnimatorEditorDocument& ControllerDocument() noexcept { return m_ControllerDoc; }
        const AnimatorEditorDocument& ControllerDocument() const noexcept { return m_ControllerDoc; }

        bool IsClipDirty() const noexcept { return m_ClipDoc.IsDirty(); }
        bool IsControllerDirty() const noexcept { return m_ControllerDoc.IsDirty(); }
        bool IsMontageDirty() const noexcept { return m_MontageDirty; }
        bool IsDirty() const noexcept { return IsClipDirty() || IsControllerDirty() || IsMontageDirty(); }

        AnimationMontageDefinition& MontageDefinition() noexcept { return m_MontageDef; }
        const AnimationMontageDefinition& MontageDefinition() const noexcept { return m_MontageDef; }
        bool AddMontageSection(const MontageSectionDefinition& sec, std::string* outError = nullptr);
        bool UpdateMontageSection(size_t index, const MontageSectionDefinition& updated, std::string* outError = nullptr);
        bool AddMontageNotifyState(const AnimationNotifyStateDefinition& ns, std::string* outError = nullptr);
        bool RenameMontageNotifyState(size_t index, const std::string& newName, std::string* outError = nullptr);
        bool ResizeMontageNotifyState(size_t index, float newStart, float newEnd, std::string* outError = nullptr);
        bool CanUndoMontage() const noexcept { return !m_MontageUndoStack.empty(); }
        bool CanRedoMontage() const noexcept { return !m_MontageRedoStack.empty(); }
        bool UndoMontage();
        bool RedoMontage();
        bool AddClipMotionWarpWindow(const MotionWarpWindowDefinition& mw, std::string* outError = nullptr);
        bool AddClipPoseSearchWindow(const PoseSearchWindowDefinition& win, std::string* outError = nullptr);
        void AddDefaultSchemaChannel(PoseSearchChannelKind kind, float timeOffset = 0.0f, const std::string& boneName = "");
        void AddDefaultChooserRow();
        bool AutoPopulateMirrorDataTableFromRig(MirrorAxis axis = MirrorAxis::X, std::string* outError = nullptr);
        const PoseSearchSchemaDefinition& GetSchemaDraft() const noexcept { return m_SchemaDraft; }
        const ChooserTableDefinition& GetChooserDraft() const noexcept { return m_ChooserDraft; }
        const MirrorDataTableDefinition& GetMirrorTableDraft() const noexcept { return m_MirrorDraft; }

        bool AddControllerPoseGraphNode(const std::string& nodeType,
                                        const std::string& name,
                                        const std::string& targetRef = "",
                                        std::string* outError = nullptr);
        bool UpdateControllerPoseGraphNode(size_t index,
                                           const PoseGraphNodeDefinition& updated,
                                           std::string* outError = nullptr);
        bool RemoveControllerPoseGraphNode(size_t index, std::string* outError = nullptr);
        bool ReorderControllerPoseGraphNodes(size_t fromIndex, size_t toIndex, std::string* outError = nullptr);

        bool SaveActiveDocument(std::string* outError = nullptr);
        bool SaveAllDocuments(std::string* outError = nullptr);
        bool SaveClipDocument(std::string* outError = nullptr);
        bool SaveClipDocumentAs(const std::filesystem::path& path, std::string* outError = nullptr);
        bool DiscardClipChanges(std::string* outError = nullptr);
        bool SaveControllerDocument(std::string* outError = nullptr);
        bool SaveControllerDocumentAs(const std::filesystem::path& path, std::string* outError = nullptr);
        bool DiscardControllerChanges(std::string* outError = nullptr);
        bool SaveMontageDocument(std::string* outError = nullptr);
        bool SaveMontageDocumentAs(const std::filesystem::path& path, std::string* outError = nullptr);
        bool DiscardAllChanges(std::string* outError = nullptr);
        void RelocateCleanDocuments(const std::filesystem::path& oldAssets, const std::filesystem::path& newAssets);

        // Preview Transport & Viewport Controls (isolated private Scene)
        void SetPlaying(bool playing) { m_Playing = playing; }
        bool IsPlaying() const noexcept { return m_Playing; }
        void SetLooping(bool looping) { m_Looping = looping; }
        bool IsLooping() const noexcept { return m_Looping; }
        void SetPlaybackSpeed(float speed);
        float GetPlaybackSpeed() const noexcept { return m_PlaybackSpeed; }
        void SetPreviewTimeSeconds(float timeSeconds);
        float GetPreviewTimeSeconds() const noexcept { return m_PreviewTimeSeconds; }
        float GetActiveTransportDuration() const;
        float GetActiveTransportFrameRate() const;
        bool UpdateMontagePreviewPose(float timeSeconds);
        void StepFrame(int deltaFrames);
        void ResetPreviewPose();
        void ResetPreviewCamera();
        void FocusPreviewBounds();
        bool FocusBone(const std::string& boneName);
        bool FocusSelectedBone();
        void SetPreviewCameraOrbit(float yawDeg,
                                   float pitchDeg,
                                   float zoom,
                                   const glm::vec3& panOffset = glm::vec3(0.0f)) {
            m_CameraYaw = yawDeg;
            m_CameraPitch = pitchDeg;
            m_CameraZoom = std::clamp(zoom, 0.06f, 5.0f);
            m_CameraPanOffset = panOffset;
            m_PreviewCameraReset = false;
        }
        float GetCameraYaw() const noexcept { return m_CameraYaw; }
        float GetCameraPitch() const noexcept { return m_CameraPitch; }
        float GetCameraZoom() const noexcept { return m_CameraZoom; }
        const glm::vec3& GetCameraPanOffset() const noexcept { return m_CameraPanOffset; }

        void SetShowBones(bool show) { m_ShowBones = show; }
        bool GetShowBones() const noexcept { return m_ShowBones; }
        void SetShowBoneAxes(bool show) noexcept { m_ShowBoneAxes = show; }
        bool GetShowBoneAxes() const noexcept { return m_ShowBoneAxes; }
        void SetShowBoneNames(bool show) noexcept { m_ShowBoneNames = show; }
        bool GetShowBoneNames() const noexcept { return m_ShowBoneNames; }
        void SetBoneDisplayStyle(AnimationBoneDisplayStyle style) noexcept { m_BoneDisplayStyle = style; }
        AnimationBoneDisplayStyle GetBoneDisplayStyle() const noexcept { return m_BoneDisplayStyle; }
        void SetShowInfluenceAABBs(bool show) { m_ShowInfluenceAABBs = show; }
        bool GetShowInfluenceAABBs() const noexcept { return m_ShowInfluenceAABBs; }
        void SetShowIKAndSpringGizmos(bool show) noexcept { m_ShowIKAndSpringGizmos = show; }
        bool GetShowIKAndSpringGizmos() const noexcept { return m_ShowIKAndSpringGizmos; }
        void AppendPreviewIKAndSpringGizmos(std::vector<RenderDebugLine>& outLines) const;
        void SetShowMotionMatchingGizmos(bool show) noexcept { m_ShowMotionMatchingGizmos = show; }
        bool GetShowMotionMatchingGizmos() const noexcept { return m_ShowMotionMatchingGizmos; }
        void AppendPreviewMotionMatchingGizmos(std::vector<RenderDebugLine>& outLines) const;

        // M38 Morph Preview & Pose Search Debugger
        void SetPreviewMorphWeight(const std::string& targetName, float weight);
        void ClearPreviewMorphWeights();
        const std::unordered_map<std::string, float>& GetPreviewMorphWeights() const noexcept { return m_PreviewMorphWeights; }
        void ApplyPreviewMorphWeightsToActor();

        void SetPreviewMotionMatchDirection(float yawDegrees, float speed);
        bool BuildAndSavePoseSearchDatabase(const PoseSearchDatabaseDefinition& def,
                                            const std::filesystem::path& outputPath,
                                            std::string* outError = nullptr);
        const std::vector<std::filesystem::path>& GetCompatiblePoseDatabasePaths() const noexcept { return m_CompatiblePoseDatabasePaths; }

        // M64B-C1.2: Direct Motion Matching asset editing (Undo/Redo/Lint/Save)
        bool OpenMotionMatchAsset(const std::filesystem::path& path, std::string* outError = nullptr);
        bool SaveActiveMotionMatchAsset(std::string* outError = nullptr);
        bool UndoMotionMatchAsset();
        bool RedoMotionMatchAsset();
        void PushMotionMatchUndoSnapshot();
        std::vector<std::string> ValidateActiveMotionMatchAsset() const;
        void RenderActiveMotionMatchAssetEditor();
        AssetKind GetActiveMotionMatchAssetKind() const noexcept { return m_ActiveMMAssetKind; }
        PoseSearchSchemaDefinition& GetMutableSchemaDraft() noexcept { return m_SchemaDraft; }
        PoseSearchDatabaseDefinition& GetMutableDatabaseDraft() noexcept { return m_PoseDbDraft; }
        PoseSearchNormalizationSetDefinition& GetMutableNormSetDraft() noexcept { return m_NormSetDraft; }
        ChooserTableDefinition& GetMutableChooserDraft() noexcept { return m_ChooserDraft; }
        MirrorDataTableDefinition& GetMutableMirrorDraft() noexcept { return m_MirrorDraft; }
        void SetSelectedBoneName(const std::string& boneName) { m_SelectedBoneName = boneName; }
        const std::string& GetSelectedBoneName() const noexcept { return m_SelectedBoneName; }
        const std::string& GetRevealedBoneTrack() const noexcept { return m_RevealedBoneTrack; }
        bool IsCameraNavigating() const noexcept { return m_CameraNavigating; }

        // Rig Mode Socket Preview & Viewport Bone Picking (M19-B1.2)
        void SetPreviewSocketTest(bool enabled,
                                  const std::string& boneName,
                                  const glm::vec3& localPos = { 0.0f, 0.1f, 0.0f },
                                  const glm::vec3& localRotEulerDeg = { 0.0f, 0.0f, 0.0f },
                                  const glm::vec3& localScale = { 0.12f, 0.12f, 0.12f });
        bool IsPreviewSocketTestEnabled() const noexcept { return m_TestSocketEnabled; }
        bool GetPreviewSocketWorldTransform(glm::mat4& outTransform) const;

        bool ProjectBoneToNormalized(const std::string& boneName, glm::vec2& outNormXY) const;
        BonePickResult PickPreviewBoneAtNormalized(float normX, float normY, float pickRadiusPx = 14.0f) const;
        bool PickAndSelectPreviewBoneAtNormalized(float normX, float normY, float pickRadiusPx = 14.0f);

        // Clip Mode Dope Sheet, Float Curve Editor, Clipboard & Single-Command Drag Transactions (M19-B1.2)
        void SetTimelineSnapEnabled(bool enabled) { m_TimelineSnap = enabled; }
        bool IsTimelineSnapEnabled() const noexcept { return m_TimelineSnap; }
        float SnapTimeIfEnabled(float t) const;
        int GetDopeSheetRowCount() const;

        const std::vector<ClipKeyRef>& GetSelectedKeys() const noexcept { return m_SelectedKeys; }
        void ClearKeySelection() { m_SelectedKeys.clear(); }
        void SelectKey(const ClipKeyRef& ref, bool additive = false);
        void SelectKeyRange(ClipTrackKind kind, const std::string& trackName, float tMin, float tMax, bool additive = false);
        void SelectKeysInBox(float tMin, float tMax, int rowMin, int rowMax, bool additive = false);

        bool InsertPositionKey(const std::string& boneName, float time, const glm::vec3& value, std::string* outError = nullptr);
        bool InsertRotationKey(const std::string& boneName, float time, const glm::quat& value, std::string* outError = nullptr);
        bool InsertScaleKey(const std::string& boneName, float time, const glm::vec3& value, std::string* outError = nullptr);
        bool AddFloatCurve(const std::string& name, AnimationInterpolation interp = AnimationInterpolation::Linear, std::string* outError = nullptr);
        bool InsertFloatCurveKey(const std::string& curveName, float time, float value, std::string* outError = nullptr);
        bool EditFloatCurveKey(const std::string& curveName, size_t keyIndex, float time, float value, float inTangent = 0.0f, float outTangent = 0.0f, std::string* outError = nullptr);
        bool InsertEvent(const AnimationEventDefinition& ev, std::string* outError = nullptr);
        bool InsertSyncMarker(const SyncMarkerDefinition& marker, std::string* outError = nullptr);
        bool EditSelectedVec3Key(const glm::vec3& value, std::string* outError = nullptr);
        bool EditSelectedQuatKey(const glm::quat& value, std::string* outError = nullptr);
        bool EditSelectedFloatCurveKey(float value, float inTangent = 0.0f, float outTangent = 0.0f, std::string* outError = nullptr);
        bool SetTrackInterpolation(const std::string& boneName, ClipTrackKind kind, AnimationInterpolation interp, std::string* outError = nullptr);
        bool SetFloatCurveInterpolation(const std::string& curveName, AnimationInterpolation interp, std::string* outError = nullptr);
        bool DeleteSelectedKeys(std::string* outError = nullptr);
        bool SetClipRootMotionConfig(const RootMotionConfig& config, std::string* outError = nullptr);
        bool TrimClipRange(float startSec, float endSec, std::string* outError = nullptr);
        void CollectCrossedClipFeedback(float prevTime, float nextTime, bool wrapped);
        const std::vector<AnimationFiredFeedback>& GetFiredClipFeedback() const noexcept { return m_FiredClipFeedback; }
        void ClearFiredClipFeedback() { m_FiredClipFeedback.clear(); }

        bool CopySelectedKeys(std::string* outError = nullptr);
        const ClipKeyClipboard& GetClipboard() const noexcept { return m_Clipboard; }
        bool PasteKeys(ClipTrackKind targetKind, const std::string& targetTrackName, float pasteTime, std::string* outError = nullptr);

        bool BeginKeyDrag(std::string* outError = nullptr);
        bool UpdateKeyDrag(float deltaTimeSeconds, bool forceFreeMove = false, std::string* outError = nullptr);
        bool EndKeyDrag(const std::string& label = "Move Keyframes", std::string* outError = nullptr);
        void CancelKeyDrag();

        bool BeginCurveKeyDrag(const std::string& curveName, size_t keyIndex, std::string* outError = nullptr);
        bool UpdateCurveKeyDrag(float newTime, float newValue, bool forceFreeMove = false, std::string* outError = nullptr);
        bool EndCurveKeyDrag(const std::string& label = "Edit Float Curve Key", std::string* outError = nullptr);
        void CancelCurveKeyDrag();

        bool ReloadClipDocument(bool discardDirty = false, std::string* outError = nullptr);

        // Controller Mode Authoring, Directed FSM & Live Pose VM Telemetry (M19-B2.1)
        bool AddControllerParameter(const ParameterDefinition& param, std::string* outError = nullptr);
        bool UpdateControllerParameter(const ParameterDefinition& param, std::string* outError = nullptr);
        bool RemoveControllerParameter(const AnimationId& paramId, std::string* outError = nullptr);

        bool AddControllerState(const StateDefinition& state, std::string* outError = nullptr);
        bool UpdateControllerState(const StateDefinition& state, std::string* outError = nullptr);
        bool RemoveControllerState(const AnimationId& stateId, std::string* outError = nullptr);
        bool SetControllerEntryState(const AnimationId& stateId, std::string* outError = nullptr);

        bool AddControllerStateAlias(const StateAliasDefinition& alias, std::string* outError = nullptr);
        bool UpdateControllerStateAlias(const StateAliasDefinition& alias, std::string* outError = nullptr);
        bool RemoveControllerStateAlias(const AnimationId& aliasId, std::string* outError = nullptr);

        bool AddControllerConduit(const ConduitDefinition& conduit, std::string* outError = nullptr);
        bool UpdateControllerConduit(const ConduitDefinition& conduit, std::string* outError = nullptr);
        bool RemoveControllerConduit(const AnimationId& conduitId, std::string* outError = nullptr);

        bool AddControllerSubStateMachine(const SubStateMachineDefinition& sub, std::string* outError = nullptr);
        bool UpdateControllerSubStateMachine(const SubStateMachineDefinition& sub, std::string* outError = nullptr);
        bool RemoveControllerSubStateMachine(const AnimationId& subId, std::string* outError = nullptr);
        bool GroupStatesIntoSubStateMachine(const std::vector<AnimationId>& stateIds,
                                            const std::string& subName = "SubMachine",
                                            AnimationId* outSubId = nullptr,
                                            std::string* outError = nullptr);
        bool MoveStateToSubMachine(const AnimationId& stateId,
                                   const AnimationId& targetSubMachineId,
                                   std::string* outError = nullptr);
        bool EnterSubStateMachine(const AnimationId& subMachineId);
        bool ExitToParentSubStateMachine();
        const AnimationId& GetActiveSubMachineId() const noexcept { return m_ActiveSubMachineId; }
        std::vector<std::pair<AnimationId, std::string>> GetSubMachineBreadcrumb() const;

        bool AddControllerTransition(const TransitionDefinition& trans, std::string* outError = nullptr);
        bool UpdateControllerTransition(const TransitionDefinition& trans, std::string* outError = nullptr);
        bool RemoveControllerTransition(const AnimationId& transId, std::string* outError = nullptr);

        bool AddControllerMask(const AvatarMaskDefinition& mask, std::string* outError = nullptr);
        bool UpdateControllerMask(const AvatarMaskDefinition& mask, std::string* outError = nullptr);
        bool RemoveControllerMask(const AnimationId& maskId, std::string* outError = nullptr);
        bool SetControllerMaskBranchWeight(const AnimationId& maskId, const std::string& rootBoneName, float weight, std::string* outError = nullptr);
        bool SetControllerMaskAllWeights(const AnimationId& maskId, float weight, std::string* outError = nullptr);
        bool InvertControllerMaskWeights(const AnimationId& maskId, std::string* outError = nullptr);

        bool AddControllerLayer(const AnimationLayerDefinition& layer, std::string* outError = nullptr);
        bool UpdateControllerLayer(const AnimationLayerDefinition& layer, std::string* outError = nullptr);
        bool RemoveControllerLayer(const AnimationId& layerId, std::string* outError = nullptr);
        bool ReorderControllerLayers(size_t fromIndex, size_t toIndex, std::string* outError = nullptr);

        bool AddControllerAction(const OneShotActionDefinition& action, std::string* outError = nullptr);
        bool UpdateControllerAction(const OneShotActionDefinition& action, std::string* outError = nullptr);
        bool RemoveControllerAction(const AnimationId& actionId, std::string* outError = nullptr);

        bool MoveControllerStateGraphPositions(const std::vector<std::pair<AnimationId, glm::vec2>>& positions, std::string* outError = nullptr);
        bool AutoLayoutControllerStates(std::string* outError = nullptr);
        bool SetSoloPreviewState(const AnimationId& stateId);
        void ClearSoloPreviewState();
        const AnimationId& GetSoloPreviewStateId() const noexcept { return m_SoloPreviewStateId; }
        bool OpenStateClipInClipMode(const AnimationId& stateId, std::string* outError = nullptr);
        bool ReloadControllerDocument(bool discardDirty = false, std::string* outError = nullptr);

        static std::string FormatTransitionConditionSummary(const AnimatorControllerDefinition& def,
                                                            const TransitionDefinition& tr,
                                                            size_t maxChars = 0);
        static std::string FormatTransitionTooltip(const AnimatorControllerDefinition& def,
                                                   const TransitionDefinition& tr);

        NodeCanvasModel BuildControllerCanvasModel() const;
        void ShowAnyStateInActiveScope(glm::vec2 graphPos = { -260.0f, -80.0f });
        void HideAnyStateInActiveScope();
        void SetAnyStatePositionInActiveScope(glm::vec2 graphPos);
        NodeCanvasWidget& ControllerCanvas() noexcept { return m_ControllerCanvas; }
        const NodeCanvasWidget& ControllerCanvas() const noexcept { return m_ControllerCanvas; }
        ControllerGraphSubMode GetControllerGraphSubMode() const noexcept { return m_ControllerGraphSubMode; }
        void SetControllerGraphSubMode(ControllerGraphSubMode mode) noexcept { m_ControllerGraphSubMode = mode; }
        NodeCanvasModel BuildPoseGraphCanvasModel() const;
        NodeCanvasWidget& PoseGraphCanvas() noexcept { return m_PoseGraphCanvas; }
        const NodeCanvasWidget& PoseGraphCanvas() const noexcept { return m_PoseGraphCanvas; }
        bool InitializeDefaultPoseGraph(std::string* outError = nullptr);
        bool AddControllerPoseGraphLink(const AnimationId& fromNodeId,
                                        const AnimationId& toNodeId,
                                        const std::string& inputPin = "Input",
                                        std::string* outError = nullptr);
        bool RemoveControllerPoseGraphLink(const AnimationId& linkId, std::string* outError = nullptr);
        bool MoveControllerPoseGraphNodePositions(const std::vector<std::pair<AnimationId, glm::vec2>>& positions,
                                                  std::string* outError = nullptr);
        ControllerAuthoringTab GetControllerTab() const noexcept { return m_ControllerTab; }
        void SetControllerTab(ControllerAuthoringTab tab) noexcept { m_ControllerTab = tab; }
        ControllerLiveTelemetry GetControllerTelemetry() const;
        Animator* GetPreviewControllerAnimator() const noexcept { return m_PreviewControllerAnimator.get(); }
        MotionMatchRewindDebuggerPanel& GetRewindDebugger() noexcept { return m_RewindDebugger; }
        const MotionMatchRewindDebuggerPanel& GetRewindDebugger() const noexcept { return m_RewindDebugger; }
        const std::shared_ptr<const CompiledControllerProgram>& GetLastValidControllerProgram() const noexcept { return m_LastValidProgram; }

        void SetPreviewControllerParameterFloat(const std::string& name, float value);
        void SetPreviewControllerParameterInt(const std::string& name, int32_t value);
        void SetPreviewControllerParameterBool(const std::string& name, bool value);
        void TriggerPreviewControllerParameter(const std::string& name);
        void ResetControllerPreviewParametersToDefaults();
        ActionCommandResult TriggerPreviewControllerAction(const std::string& name);
        bool SetPreviewLinkedLayer(const std::string& slotName,
                                   const std::filesystem::path& controllerPath,
                                   float blendSeconds = 0.18f,
                                   std::string* outError = nullptr);
        bool ClearPreviewLinkedLayer(const std::string& slotName, float blendSeconds = 0.18f);
        std::filesystem::path GetPreviewLinkedLayerPath(const std::string& slotName) const;
        void StepControllerPreview(float dt);

        const std::vector<std::string>& GetPreviewRecentEvents() const noexcept { return m_PreviewRecentEvents; }
        const std::vector<std::string>& GetControllerErrorNodeIds() const noexcept { return m_ControllerErrorNodeIds; }
        const std::vector<std::filesystem::path>& GetCompatibleClipPaths() const noexcept { return m_CompatibleClipPaths; }

        void SetPreviewSize(uint32_t width, uint32_t height);
        bool RenderPreviewToTarget();

        RHI::RHITexture* GetPreviewColorTexture() const;
        RHIViewportDescriptor* GetPreviewRHIViewport() const noexcept { return m_PreviewRHIViewport.get(); }
        Scene* GetPreviewScene() const noexcept { return m_PreviewScene.get(); }
        const RenderResult& GetLastPreviewRenderResult() const noexcept { return m_LastPreviewResult; }
        const std::string& GetPreviewDiagnostic() const noexcept { return m_PreviewDiagnostic; }
        const std::string& GetStatusMessage() const noexcept { return m_StatusBanner; }

        // Resizable Studio Layout & Shell Visibility (M56 / M58)
        void SetShowClipBottomDrawer(bool show) noexcept { m_ShowClipBottomDrawer = show; }
        bool IsClipBottomDrawerVisible() const noexcept { return m_ShowClipBottomDrawer; }
        void SetShowStudioInspectorPane(bool show) noexcept { m_ShowStudioInspectorPane = show; }
        bool IsStudioInspectorPaneVisible() const noexcept { return m_ShowStudioInspectorPane; }
        void SetShowAssetShelf(bool show) noexcept { m_ShowAssetShelf = show; }
        bool IsAssetShelfVisible() const noexcept { return m_ShowAssetShelf; }
        void SetRigMainBonesOnly(bool mainOnly) noexcept { m_RigMainBonesOnly = mainOnly; }
        bool IsRigMainBonesOnly() const noexcept { return m_RigMainBonesOnly; }

        bool HasExplicitClipDocument() const noexcept { return m_HasExplicitClipDoc; }
        bool HasExplicitControllerDocument() const noexcept { return m_HasExplicitControllerDoc; }
        bool HasExplicitMontageDocument() const noexcept { return m_HasExplicitMontageDoc; }
        AnimationActiveDocKind GetActiveAnimationDocKind() const noexcept {
            if (m_Mode == AnimationStudioMode::Montage && m_HasExplicitMontageDoc) return AnimationActiveDocKind::Montage;
            if (m_HasExplicitClipDoc) return AnimationActiveDocKind::Clip;
            if (m_HasExplicitMontageDoc) return AnimationActiveDocKind::Montage;
            return AnimationActiveDocKind::None;
        }
        const std::vector<std::filesystem::path>& GetCompatibleMeshPaths() const noexcept { return m_CompatibleMeshPaths; }
        const std::vector<std::filesystem::path>& GetCompatibleMontagePaths() const noexcept { return m_CompatibleMontagePaths; }
        const std::vector<std::filesystem::path>& GetCompatibleControllerPaths() const noexcept { return m_CompatibleControllerPaths; }
        void RefreshCompatibleAssets();
        bool RenameCompatibleAsset(const std::filesystem::path& assetPath, const std::string& newStemName, std::string* outError = nullptr);
        bool DeleteCompatibleAsset(const std::filesystem::path& assetPath, std::string* outError = nullptr);
        static bool PeekAnimationAssetHeader(const std::filesystem::path& path, AnimationAssetHeaderInfo& outInfo);

        // In-place clip preview from Character Asset Browser (M58-B0.2)
        bool PreviewClipInPlace(const std::filesystem::path& clipPath, std::string* outError = nullptr);
        void ClearInPlacePreview();
        const std::filesystem::path& GetPreviewedClipPath() const noexcept { return m_InPlacePreviewClipPath; }
        const std::string& GetPreviewedClipName() const noexcept { return m_InPlacePreviewClipName; }

        // Smart bone filter, FK pose test & direct keyframing (M58-B1.1)
        static bool IsMainAnatomicalBone(std::string_view boneName);
        void SetStudioFKBoneOverride(const std::string& boneName, const glm::vec3& transDelta, const glm::quat& rotDelta,
                                     bool hasTrans, bool hasRot);
        glm::vec3 GetStudioFKBoneRotationEulerDeg(const std::string& boneName) const;
        void SetStudioFKBoneRotationEulerDeg(const std::string& boneName, const glm::vec3& eulerDeg);
        bool HasAnyStudioFKBoneOverrides() const noexcept { return !m_StudioFKBoneOverrides.empty(); }
        bool HasStudioFKBoneOverridesInSubtree(const std::string& boneName) const;
        void ResetStudioBoneOverride(const std::string& boneName);
        size_t ResetStudioBoneAndChildrenOverrides(const std::string& boneName);
        void ResetAllStudioBoneOverrides();
        std::string FindOppositeBoneName(const std::string& boneName) const;
        bool SelectOppositeBone();
        RigHealthReport ComputeRigHealthReport() const;
        bool KeySelectedBoneAtCurrentTime(bool autoKey = false, std::string* outError = nullptr);
        void SetFKPoseGizmoEnabled(bool enabled) noexcept { m_StudioFKGizmoEnabled = enabled; }
        bool IsFKPoseGizmoEnabled() const noexcept { return m_StudioFKGizmoEnabled; }
        void SetFKGizmoOperation(int op) noexcept { m_StudioFKGizmoOp = (op == 0) ? 0 : 1; }
        int GetFKGizmoOperation() const noexcept { return m_StudioFKGizmoOp; }
        void SetFKGizmoSpace(StudioGizmoSpace space) noexcept { m_StudioFKGizmoSpace = space; }
        StudioGizmoSpace GetFKGizmoSpace() const noexcept { return m_StudioFKGizmoSpace; }
        void SetFKSnapEnabled(bool enabled) noexcept { m_StudioFKSnapEnabled = enabled; }
        bool IsFKSnapEnabled() const noexcept { return m_StudioFKSnapEnabled; }
        void SetFKRotateSnapDegrees(float deg) noexcept { m_StudioFKRotateSnapDeg = std::clamp(deg, 1.0f, 90.0f); }
        float GetFKRotateSnapDegrees() const noexcept { return m_StudioFKRotateSnapDeg; }
        void SetFKTranslateSnapMeters(float step) noexcept { m_StudioFKTranslateSnapMeters = std::clamp(step, 0.001f, 5.0f); }
        float GetFKTranslateSnapMeters() const noexcept { return m_StudioFKTranslateSnapMeters; }
        void SetFKAutoKey(bool enabled) noexcept { m_StudioFKAutoKey = enabled; }
        bool IsFKAutoKeyEnabled() const noexcept { return m_StudioFKAutoKey; }

        // Clip Timeline Track View Filters & Pin/Mute/Lock/Isolate (M56)
        void SetTimelineShowBones(bool show) noexcept { m_TimelineShowBones = show; }
        bool GetTimelineShowBones() const noexcept { return m_TimelineShowBones; }
        void SetTimelineShowCurves(bool show) noexcept { m_TimelineShowCurves = show; }
        bool GetTimelineShowCurves() const noexcept { return m_TimelineShowCurves; }
        void SetTimelineShowEvents(bool show) noexcept { m_TimelineShowEvents = show; }
        bool GetTimelineShowEvents() const noexcept { return m_TimelineShowEvents; }
        void SetTimelineShowMarkers(bool show) noexcept { m_TimelineShowMarkers = show; }
        bool GetTimelineShowMarkers() const noexcept { return m_TimelineShowMarkers; }
        void SetTimelineShowMotionWarp(bool show) noexcept { m_TimelineShowMotionWarp = show; }
        bool GetTimelineShowMotionWarp() const noexcept { return m_TimelineShowMotionWarp; }
        void CollapseAllDopeBones();
        void ExpandAllDopeBones();
        size_t GetCollapsedDopeBoneCount() const noexcept { return m_CollapsedDopeBones.size(); }

        void ToggleTrackPinned(const std::string& trackName) {
            if (!m_PinnedTracks.insert(trackName).second) m_PinnedTracks.erase(trackName);
        }
        void ToggleTrackMuted(const std::string& trackName) {
            if (!m_MutedTracks.insert(trackName).second) m_MutedTracks.erase(trackName);
        }
        void ToggleTrackLocked(const std::string& trackName) {
            if (!m_LockedTracks.insert(trackName).second) m_LockedTracks.erase(trackName);
        }
        bool IsTrackPinned(const std::string& trackName) const { return m_PinnedTracks.count(trackName) > 0; }
        bool IsTrackMuted(const std::string& trackName) const { return m_MutedTracks.count(trackName) > 0; }
        bool IsTrackLocked(const std::string& trackName) const { return m_LockedTracks.count(trackName) > 0; }
        void SetIsolatedTrack(const std::string& trackName) { m_IsolatedTrack = trackName; }
        void ClearIsolatedTrack() { m_IsolatedTrack.clear(); }
        const std::string& GetIsolatedTrack() const noexcept { return m_IsolatedTrack; }

        // Test & Diagnostic Telemetry
        uint64_t GetPreviewRenderCount() const noexcept { return m_PreviewRenderCount; }
        uint64_t GetBackgroundTickCount() const noexcept { return m_BackgroundTickCount; }
        std::vector<glm::mat4> GetPreviewSkinningMatrices() const;
        bool GetPreviewPose(AnimationPose& outPose) const;
        const std::vector<std::string>& GetControllerCompileErrors() const noexcept { return m_ControllerErrors; }

        void SetOnPublishedCallback(std::function<void(const std::filesystem::path&)> cb) { m_OnPublished = std::move(cb); }
        void SetOnOpenClipCallback(std::function<void(const std::filesystem::path&)> cb) { m_OnOpenClip = std::move(cb); }
        void SetOnOpenControlRigCallback(std::function<void(const std::filesystem::path&)> cb) { m_OnOpenControlRig = std::move(cb); }
        void SetOnOpenRetargetCallback(std::function<void(const std::filesystem::path&)> cb) { m_OnOpenRetarget = std::move(cb); }

    private:
        void RenderWorkspaceContents();
        void RenderToolbar();
        void RenderAssetShelfPane(float width, float height);
        void RenderSharedPreviewPane(float width, float height);
        void RenderTransportBar();
        void RenderRigMode(float height);
        void RenderAnimationsEmptyState(float width, float height);
        void RenderAnimatorEmptyState(float width, float height);
        void DrawStudioFKBoneImGuizmo(ImDrawList* dl,
                                      const ImVec2& imgMin,
                                      const ImVec2& imgMax,
                                      const PerspectiveCamera& cam,
                                      bool& inOutHudHovered);
        void DrawStudioGizmoMiniHud(const ImVec2& imgMin,
                                    const ImVec2& imgSize,
                                    float leftPillRightX,
                                    float rightPillLeftX,
                                    bool& inOutHudHovered);
        void ApplyStudioFKBoneOverridesToActor();
        void ApplyStudioFKBoneOverridesFromBasePose();
        void RenderRigMorphPreviewSection();
        void RenderPoseSearchDebuggerSection();
        void RenderPoseSearchSchemaSection();
        void RenderChooserTableSection();
        void RenderMirrorDataTableSection();
        void RenderClipMode(float height);
        void RenderClipDopeSheet(float width, float height);
        void RenderClipFloatCurveEditor(float height);
        void RenderClipSelectedKeyInspector();
        void RenderControllerMode(float height);
        void RenderControllerFSMGraphPane(float width, float height);
        void RenderControllerPoseGraphPane(float width, float height);
        void RenderPoseGraphNodeInspector();
        void RenderControllerAuthoringPane(float height);
        bool RenderControllerBlendSpace1DPlot(StateDefinition& state);
        bool RenderControllerBlendSpace2DPlot(StateDefinition& state);
        void RenderControllerParametersTab();
        void RenderControllerInspectorTab();
        void RenderControllerMasksTab();
        void RenderControllerLayersTab();
        void RenderControllerActionsTab();
        void RenderControllerTelemetrySection();
        void RenderMontageMode(float height);

        void LoadRigFromReference(const std::string& skeletonRef, const std::string& ownerPath);
        void DiscoverCompatiblePreviewMeshes();
        void DiscoverCompatibleClipPaths();
        void RebuildPreviewScene();
        void ShutdownPreviewScene();
        void SyncPreviewLighting(Scene& targetScene);
        void SyncPreviewSocketProp();
        void AdvancePreviewPose(float dt);
        void UpdateClipPreviewPose(float timeSeconds);
        void ClearMontagePreviewCache();
        void PushMontageUndoSnapshot();
        void RecompileControllerForPreview();
        void RefreshControllerAfterUndoRedo();
        void RepairClipKeySelection();
        void EnsurePrimaryPreviewTargets(uint32_t width, uint32_t height);
        PerspectiveCamera BuildPreviewCamera(float aspect, const glm::vec3& center, float radius) const;
        PerspectiveCamera BuildOrbitCamera(float aspect,
                                           const glm::vec3& center,
                                           float radius,
                                           float yawDeg,
                                           float pitchDeg,
                                           float zoom,
                                           const glm::vec3& panOffset) const;
        void ComputePreviewDebugLines(std::vector<RenderDebugLine>& outLines) const;
        std::vector<glm::mat4> GetCurrentPreviewGlobalMatrices() const;
        void RenderViewportBoneOverlay(ImDrawList* drawList,
                                       const ImVec2& imgMin,
                                       const ImVec2& imgMax,
                                       const Skeleton* skel,
                                       const Scene* scene,
                                       Entity actor,
                                       const std::vector<glm::mat4>& globals,
                                       const PerspectiveCamera& camera,
                                       float focusRadius,
                                       const std::string& selectedBone,
                                       const std::string& hoveredBone,
                                       bool isSourceViewport = false) const;
        void NotifyPublished(const std::filesystem::path& path);
        static bool PathsReferToSameFile(const std::filesystem::path& a, const std::filesystem::path& b);

    private:
        bool m_IsOpen = false;
        AnimationStudioMode m_Mode = AnimationStudioMode::Rig;

        // Shared Rig Context
        std::filesystem::path m_SkeletonPath;
        SkeletonDefinition m_SkeletonDef;
        SkeletalMeshDefinition m_PreviewMeshDef;
        std::shared_ptr<const Skeleton> m_Skeleton;
        std::string m_RigSignature;
        std::filesystem::path m_PreviewMeshPath;
        std::vector<std::filesystem::path> m_CompatibleMeshPaths;
        std::vector<std::filesystem::path> m_CompatibleClipPaths;
        std::vector<std::filesystem::path> m_CompatibleMontagePaths;
        std::vector<std::filesystem::path> m_CompatibleControllerPaths;
        std::vector<std::filesystem::path> m_CompatiblePoseDatabasePaths;
        std::string m_SelectedBoneName;
        std::string m_HoveredBoneName;
        std::string m_RevealedBoneTrack;
        bool m_ScrollToSelectedTrack = false;
        char m_RigSearchBuf[128]{};

        // Transactional Documents (M19-B1.1 / B1.2 / B2.1 / B2.2)
        AnimationEditorDocument m_ClipDoc;
        AnimatorEditorDocument m_ControllerDoc;
        AnimationMontageDefinition m_MontageDef;
        std::filesystem::path m_MontagePath;
        bool m_MontageDirty = false;
        std::vector<AnimationMontageDefinition> m_MontageUndoStack;
        std::vector<AnimationMontageDefinition> m_MontageRedoStack;
        int m_SelectedMontageSectionIdx = -1;
        int m_SelectedNotifyStateIdx = -1;
        int m_SelectedWarpWindowIdx = -1;
        std::shared_ptr<const AnimationClip> m_CompiledPreviewClip;
        std::shared_ptr<const CompiledControllerProgram> m_ClipPreviewProgram;
        std::shared_ptr<Animator> m_ClipPreviewAnimator;
        std::shared_ptr<const Skeleton> m_ClipPreviewSkeleton;
        bool m_ClipPreviewLooping = true;
        uint64_t m_ClipPreviewRev = 0;
        bool m_ClipPreviewWasInTransaction = false;

        // Clip Mode Dope Sheet, Curve Editor & Drag Session State
        ClipEditorSubView m_ClipSubView = ClipEditorSubView::Split;
        bool m_TimelineSnap = true;
        float m_TimelineZoom = 1.0f;
        std::vector<ClipKeyRef> m_SelectedKeys;
        ClipKeyClipboard m_Clipboard;
        std::string m_ActiveCurveName;
        int m_SelectedCurveKeyIndex = -1;
        char m_NewCurveNameBuf[128]{ "IKWeight" };
        char m_NewEventNameBuf[128]{ "Footstep" };
        char m_NewMarkerNameBuf[128]{ "LeftFoot" };

        bool m_ClipDragActive = false;
        AnimationClipDefinition m_ClipDragAnchorDef;
        std::vector<ClipKeyRef> m_ClipDragAnchorSelection;
        bool m_ClipDragHadChange = false;
        bool m_ClipDragHasError = false;
        std::string m_ClipDragError;

        bool m_CurveDragActive = false;
        std::string m_CurveDragName;
        size_t m_CurveDragKeyIndex = 0;
        bool m_CurveDragHadChange = false;
        bool m_CurveDragHasError = false;
        std::string m_CurveDragError;

        bool m_DopeBoxSelecting = false;
        ImVec2 m_DopeBoxAnchorScreen{ 0.0f, 0.0f };
        bool m_DopeKeyDragging = false;
        float m_DopeKeyDragStartMouseX = 0.0f;
        float m_DopeKeyDragLastDelta = 0.0f;

        std::shared_ptr<const CompiledControllerProgram> m_LastValidProgram;
        std::shared_ptr<Animator> m_PreviewControllerAnimator;
        std::vector<std::string> m_ControllerErrors;
        std::vector<std::string> m_ControllerErrorNodeIds;
        uint64_t m_ControllerCompiledRev = 0;

        // Controller Mode UI & Canvas State
        NodeCanvasWidget m_ControllerCanvas;
        NodeCanvasWidget m_PoseGraphCanvas;
        ControllerGraphSubMode m_ControllerGraphSubMode = ControllerGraphSubMode::StateMachine;
        bool m_PoseGraphNodeDragActive = false;
        ControllerAuthoringTab m_ControllerTab = ControllerAuthoringTab::Inspector;
        std::vector<AnimationId> m_ControllerCanvasNodeMap; // Canvas NodeID -> AnimationId ("__ANY__" for ID 1)
        std::vector<AnimationId> m_ControllerCanvasWireMap; // Wire index -> Transition Id
        std::vector<std::string> m_PreviewRecentEvents;
        std::string m_SelectedMaskId;
        std::string m_SelectedLayerId;
        std::string m_SelectedActionId;
        int m_SelectedPoseNodeIdx = -1;
        bool m_ControllerNodeDragActive = false;
        bool m_ControllerShowAllWireLabels = false;
        AnimationId m_SoloPreviewStateId;
        AnimationId m_CompiledSoloStateId;
        AnimationId m_ActiveSubMachineId;
        AnimationId m_PendingSubExitFromId;
        bool m_PendingSubExitIsAnyState = false;
        bool m_OpenSubExitTargetPopup = false;
        uint64_t m_ContextMenuNodeID = 0;
        bool m_OpenNodeContextMenu = false;
        std::unordered_set<AnimationId> m_VisibleAnyStateScopes;
        std::unordered_set<AnimationId> m_VisibleSubExitScopes;
        std::unordered_map<AnimationId, glm::vec2> m_AnyStateGraphPosByScope;
        std::unordered_map<AnimationId, glm::vec2> m_SubExitGraphPosByScope;
        std::unordered_map<AnimationId, glm::vec2> m_SubEntryGraphPosByScope;
        std::unordered_map<std::string, float> m_PreviewFloatCache;
        std::unordered_map<std::string, int32_t> m_PreviewIntCache;
        std::unordered_map<std::string, bool> m_PreviewBoolCache;
        std::unordered_map<std::string, std::filesystem::path> m_PreviewLinkedLayerPaths;
        std::unordered_map<std::string, std::shared_ptr<const CompiledControllerProgram>> m_PreviewLinkedLayerPrograms;
        std::string m_PreviewLinkedLayerError;
        char m_NewParamNameBuf[128]{ "Speed" };
        char m_NewStateNameBuf[128]{ "Locomotion" };
        char m_NewMaskNameBuf[128]{ "UpperBody" };
        char m_MaskBoneFilterBuf[128]{};
        char m_NewLayerNameBuf[128]{ "Overlay" };
        char m_NewActionNameBuf[128]{ "Reload" };
        std::string m_DraggingBlendStateId;
        int m_DraggingBlendPointIdx = -1;
        bool m_RequestOpenPoseDbModal = false;
        bool m_PoseDbModalInitialized = false;
        char m_PoseDbNameBuf[128]{ "LocomotionPoseDB" };
        std::string m_PoseDbPelvisBone;
        std::string m_PoseDbLeftFootBone;
        std::string m_PoseDbRightFootBone;
        std::vector<uint8_t> m_PoseDbSelectedClips;
        float m_PoseDbSampleRate = 30.0f;
        float m_PoseDbTrajectoryWeight = 1.5f;
        float m_PoseDbPoseWeight = 1.0f;
        float m_PoseDbVelocityWeight = 0.75f;
        float m_PoseDbContinuingBias = -0.15f;
        float m_PoseDbInertializeSec = 0.2f;
        std::string m_PoseDbTargetStateId;
        std::string m_PoseDbModalError;

        // Primary Isolated 3D Preview Scene & Render Targets
        Scene* m_HostScene = nullptr;
        const SceneSerializerContext* m_SerializerContext = nullptr;
        ImGuiLayer* m_ImGuiLayer = nullptr;
        GuiDeferredReleaser m_DeferredRelease;
        SceneRenderSettings m_HostRenderSettings{};
        bool m_HasHostRenderSettings = false;
        bool m_MatchSceneRenderPolicy = true;

        std::shared_ptr<Scene> m_PreviewScene;
        Entity m_PreviewActor;
        Entity m_PreviewKeyLight;
        Entity m_PreviewFillLight;
        Entity m_PreviewPedestal;
        Entity m_PreviewSocketProp;
        std::unique_ptr<RHIViewportDescriptor> m_PreviewRHIViewport;
        std::shared_ptr<RHI::RHIViewTargets> m_HeadlessPreviewTargets;
        uint32_t m_PreviewWidth = 480;
        uint32_t m_PreviewHeight = 360;
        RenderResult m_LastPreviewResult{};
        std::string m_PreviewDiagnostic;

        // Transport & Viewport Controls
        bool m_Playing = false;
        bool m_Looping = true;
        float m_PlaybackSpeed = 1.0f;
        float m_PreviewTimeSeconds = 0.0f;
        bool m_PreviewSceneDirty = true;
        bool m_PreviewCameraReset = true;
        bool m_ShowBones = true;
        bool m_ShowBoneAxes = false;
        bool m_ShowBoneNames = false;
        AnimationBoneDisplayStyle m_BoneDisplayStyle = AnimationBoneDisplayStyle::Octahedral;
        bool m_ShowInfluenceAABBs = false;
        bool m_ShowIKAndSpringGizmos = true;
        bool m_ShowMotionMatchingGizmos = true;
        MotionMatchRewindDebuggerPanel m_RewindDebugger;
        std::unordered_map<std::string, float> m_PreviewMorphWeights;
        float m_PoseSearchDebugYawDeg = 0.0f;
        float m_PoseSearchDebugSpeed = 1.5f;
        PoseSearchSchemaDefinition m_SchemaDraft{};
        ChooserTableDefinition m_ChooserDraft{};
        MirrorDataTableDefinition m_MirrorDraft{};
        PoseSearchDatabaseDefinition m_PoseDbDraft{};
        PoseSearchNormalizationSetDefinition m_NormSetDraft{};
        AssetKind m_ActiveMMAssetKind = AssetKind::Unknown;
        std::string m_SchemaDraftPath;
        std::string m_PoseDbDraftPath;
        std::string m_NormSetDraftPath;
        std::string m_ChooserDraftPath;
        std::string m_MirrorDraftPath;
        struct MMDraftSnapshot {
            AssetKind Kind = AssetKind::Unknown;
            PoseSearchSchemaDefinition Schema{};
            PoseSearchDatabaseDefinition Database{};
            PoseSearchNormalizationSetDefinition NormSet{};
            ChooserTableDefinition Chooser{};
            MirrorDataTableDefinition Mirror{};
        };
        std::vector<MMDraftSnapshot> m_MMUndoStack;
        std::vector<MMDraftSnapshot> m_MMRedoStack;
        bool m_ShowPedestal = true;
        bool m_Wireframe = false;

        float m_CameraYaw = 35.0f;
        float m_CameraPitch = 18.0f;
        float m_CameraZoom = 1.0f;
        glm::vec3 m_CameraPanOffset{ 0.0f };
        glm::vec3 m_PreviewFocusCenter{ 0.0f, 0.9f, 0.0f };
        float m_PreviewFocusRadius = 1.6f;

        // Socket Preview Test Controls
        bool m_TestSocketEnabled = false;
        std::string m_TestSocketBoneName;
        glm::vec3 m_TestSocketOffset{ 0.0f, 0.1f, 0.0f };
        glm::vec3 m_TestSocketRotEuler{ 0.0f, 0.0f, 0.0f };
        glm::vec3 m_TestSocketScale{ 0.12f, 0.12f, 0.12f };
        bool m_CameraNavigating = false;
        bool m_ViewportClickDown = false;
        bool m_ViewportClickMoved = false;
        ImVec2 m_ViewportClickStartPos{ 0.0f, 0.0f };

        // Status / UI State
        std::string m_StatusBanner;
        bool m_StatusIsError = false;
        uint64_t m_PreviewRenderCount = 0;
        uint64_t m_BackgroundTickCount = 0;
        bool m_RequestOpenSaveAs = false;
        char m_SaveAsPathBuf[512]{};

        // Resizable Studio Layout & Filter State
        float m_PreviewSplitRatio = 0.65f;
        float m_ClipTimelineRatio = 0.38f;
        float m_ClipDopeSplitRatio = 0.60f;
        float m_CtrlLeftRatio = 0.28f;
        float m_CtrlRightRatio = 0.28f;
        float m_CtrlPreviewHeightRatio = 0.60f;
        bool m_ShowClipBottomDrawer = true;
        bool m_ShowStudioInspectorPane = true;
        bool m_ShowAssetShelf = true;
        bool m_RigMainBonesOnly = true;
        bool m_HasExplicitClipDoc = false;
        bool m_HasExplicitControllerDoc = false;
        bool m_HasExplicitMontageDoc = false;
        float m_AssetShelfWidth = 220.0f;
        char m_AssetShelfSearchBuf[128]{};
        std::filesystem::path m_ShelfModalAssetPath;
        char m_ShelfRenameBuf[128]{};
        bool m_RequestOpenShelfRename = false;
        bool m_RequestOpenShelfDelete = false;
        std::filesystem::path m_InPlacePreviewClipPath;
        std::string m_InPlacePreviewClipName;
        AnimationClipDefinition m_InPlacePreviewClipDef{};
        std::shared_ptr<const AnimationClip> m_InPlacePreviewClipRuntime;
        std::shared_ptr<const CompiledControllerProgram> m_InPlacePreviewProgram;
        std::shared_ptr<Animator> m_InPlacePreviewAnimator;
        std::string m_MontagePreviewClipRef;
        AnimationClipDefinition m_MontagePreviewClipDef{};
        std::shared_ptr<const AnimationClip> m_MontagePreviewClipRuntime;
        std::shared_ptr<const CompiledControllerProgram> m_MontagePreviewProgram;
        std::shared_ptr<Animator> m_MontagePreviewAnimator;
        std::shared_ptr<const Skeleton> m_MontagePreviewSkeleton;
        bool m_MontagePreviewLooping = true;
        struct StudioFKOverride {
            glm::vec3 TranslationDelta{ 0.0f };
            glm::quat RotationDelta{ 1.0f, 0.0f, 0.0f, 0.0f };
            glm::vec3 RotationDeltaEulerDeg{ 0.0f };
            bool HasTranslation = false;
            bool HasRotation = false;
        };
        std::unordered_map<std::string, StudioFKOverride> m_StudioFKBoneOverrides;
        AnimationPose m_StudioFKBasePose;
        bool m_HasStudioFKBasePose = false;
        std::shared_ptr<Animator> m_StudioFKBindAnimator;
        bool m_StudioFKGizmoEnabled = true;
        int m_StudioFKGizmoOp = 1; // 0 = Translate, 1 = Rotate
        StudioGizmoSpace m_StudioFKGizmoSpace = StudioGizmoSpace::Local;
        bool m_StudioFKSnapEnabled = false;
        float m_StudioFKRotateSnapDeg = 15.0f;
        float m_StudioFKTranslateSnapMeters = 0.05f;
        StudioGizmoState m_StudioFKGizmoState{};
        bool m_StudioFKAutoKey = false;
        bool m_StudioFKDragging = false;
        std::string m_StudioFKDragBone;
        BoneTransform m_StudioFKLastLocal{};
        bool m_TimelineShowBones = true;
        bool m_TimelineShowCurves = true;
        bool m_TimelineShowEvents = true;
        bool m_TimelineShowMarkers = true;
        bool m_TimelineShowMotionWarp = true;
        std::unordered_set<std::string> m_PinnedTracks;
        std::unordered_set<std::string> m_MutedTracks;
        std::unordered_set<std::string> m_LockedTracks;
        std::string m_IsolatedTrack;
        std::string m_ContextMenuTrackName;
        char m_TimelineSearchBuf[128]{};
        float m_ClipTrimStart = 0.0f;
        float m_ClipTrimEnd = 1.0f;
        uint64_t m_ClipTrimSyncedRev = 0;
        std::string m_ClipTrimSyncedId;
        std::vector<AnimationFiredFeedback> m_FiredClipFeedback;
        std::unordered_set<std::string> m_CollapsedDopeBones;
        int m_RigTreeExpandCmd = 0; // 0=none, 1=expand all, -1=collapse to roots
        mutable const Skeleton* m_CachedRigHealthSkeleton = nullptr;
        mutable std::filesystem::path m_CachedRigHealthMeshPath;
        mutable size_t m_CachedRigHealthJointBoundsCount = 0;
        mutable RigHealthReport m_CachedRigHealth;

        std::function<void(const std::filesystem::path&)> m_OnPublished;
        std::function<void(const std::filesystem::path&)> m_OnOpenClip;
        std::function<void(const std::filesystem::path&)> m_OnOpenControlRig;
        std::function<void(const std::filesystem::path&)> m_OnOpenRetarget;
    };

}
