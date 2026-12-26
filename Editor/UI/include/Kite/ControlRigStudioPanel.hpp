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
#include <Kite/NodeCanvasWidget.hpp>
#include <Kite/RigGraph.hpp>
#include <Kite/RigGraphEditorDocument.hpp>
#include <Kite/RigGraphSequence.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/SceneSerializer.hpp>
#include <Kite/SkeletalPreviewViewport.hpp>
#include <Kite/Skeleton.hpp>
#include <glm/glm.hpp>
#include <imgui.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Kite {

    class ImGuiLayer;

    struct ControlRigPickResult {
        bool Hit = false;
        std::string ControlName;
        int ControlIndex = -1;
        float DistancePx = 0.0f;
        float Depth = 0.0f;
    };

    enum class ControlRigBottomDrawerTab : uint8_t {
        RigGraph = 0,
        ControlTimeline = 1
    };

    /**
     * Dedicated Control Rig Studio workspace (WorkspaceTabKind::ControlRig).
     * Migrates M57 Control Rig 2.0 authoring out of AnimationStudioPanel atop
     * the shared SkeletalPreviewViewport host with a 4-pane layout, guided
     * empty state, IK/Aim wizards, and switchable Rig Graph / Control Timeline.
     */
    class ControlRigStudioPanel {
    public:
        ControlRigStudioPanel();
        ~ControlRigStudioPanel();

        ControlRigStudioPanel(const ControlRigStudioPanel&) = delete;
        ControlRigStudioPanel& operator=(const ControlRigStudioPanel&) = delete;

        // Lifecycle
        void InitRHI(ImGuiLayer* imguiLayer);
        void SetSceneContext(Scene* scene, const SceneSerializerContext* serializerContext = nullptr);
        void SetSceneRenderSettings(const SceneRenderSettings& settings);
        void Shutdown();
        void TickBackground();
        void RenderWorkspaceView(const ImVec2& pos, const ImVec2& size, std::string_view windowID = {});

        void SetOpen(bool open) noexcept { m_IsOpen = open; }
        bool IsOpen() const noexcept { return m_IsOpen; }

        // Rig & skeleton context
        bool SetTargetSkeletonPath(const std::filesystem::path& skelPath, std::string* outError = nullptr);
        void SetPreviewMeshPath(const std::filesystem::path& meshPath);
        void RefreshCompatibleAssets();

        const std::filesystem::path& GetSkeletonPath() const noexcept { return m_SkeletonPath; }
        const std::shared_ptr<const Skeleton>& GetSkeleton() const noexcept { return m_Skeleton; }
        const SkeletonDefinition& GetSkeletonDefinition() const noexcept { return m_SkeletonDef; }
        const std::filesystem::path& GetPreviewMeshPath() const noexcept { return m_PreviewMeshPath; }
        const std::vector<std::filesystem::path>& GetCompatibleMeshPaths() const noexcept { return m_CompatibleMeshPaths; }
        const std::vector<std::filesystem::path>& GetCompatibleClipPaths() const noexcept { return m_CompatibleClipPaths; }
        const std::vector<std::filesystem::path>& GetDiscoveredRigGraphPaths() const noexcept { return m_DiscoveredRigGraphPaths; }

        // Documents & templates
        bool OpenAsset(const std::filesystem::path& path, std::string* outError = nullptr);
        void NewDocument(const std::string& name = "NewControlRig");
        bool NewStarterHumanoidIKRig(const std::string& name = "StarterHumanoidIKRig", std::string* outError = nullptr);
        bool HasExplicitDocument() const noexcept { return m_HasExplicitDocument; }

        std::optional<std::filesystem::path> GetCurrentPath() const;
        std::string GetWorkspaceTitle() const;
        bool IsDirty() const noexcept { return m_HasExplicitDocument && m_Document.IsDirty(); }
        bool SaveDocument(std::string* outError = nullptr);
        bool SaveDocumentAs(const std::filesystem::path& path, std::string* outError = nullptr);
        bool DiscardChanges(std::string* outError = nullptr);
        void RelocateCleanDocument(const std::filesystem::path& newPath);

        RigGraphEditorDocument& Document() noexcept { return m_Document; }
        const RigGraphEditorDocument& Document() const noexcept { return m_Document; }
        RigGraphDefinition& RigGraphDefinitionRef() noexcept { return m_Document.GetMutableDefinition(); }
        const RigGraphDefinition& RigGraphDefinitionRef() const noexcept { return m_Document.GetDefinition(); }

        // Controls, null spaces & authoring wizards
        bool AddRigControl(const RigControlDefinition& ctrl, std::string* outError = nullptr);
        bool CreateRigControlFromBone(const std::string& boneName, std::string* outError = nullptr);
        bool RemoveRigControl(const std::string& name, std::string* outError = nullptr);
        bool AddRigNull(const RigNullDefinition& nullDef, std::string* outError = nullptr);
        bool RemoveRigNull(const std::string& name, std::string* outError = nullptr);
        bool MirrorRigControlDefinition(const std::string& name, std::string* outError = nullptr);
        bool AddTwoBoneIKChainWizard(const std::string& rootBone,
                                     const std::string& midBone,
                                     const std::string& endBone,
                                     const std::string& chainLabel = "",
                                     std::string* outError = nullptr);
        bool AddAimConstraintWizard(const std::string& primaryBone,
                                    const std::string& chainLabel = "",
                                    std::string* outError = nullptr);

        // Graph canvas & nodes
        bool AddRigGraphNode(const RigGraphNodeDefinition& node, std::string* outError = nullptr);
        bool RemoveRigGraphNode(const std::string& nodeId, bool backward = false, std::string* outError = nullptr);
        bool ConnectRigGraphNodes(const std::string& fromNodeId, const std::string& toNodeId, bool backward = false, std::string* outError = nullptr);
        bool DisconnectRigGraphInput(const std::string& toNodeId, const std::string& fromNodeId, bool backward = false);
        NodeCanvasModel BuildRigGraphCanvasModel() const;
        NodeCanvasWidget& RigGraphCanvas() noexcept { return m_RigGraphCanvas; }
        const NodeCanvasWidget& RigGraphCanvas() const noexcept { return m_RigGraphCanvas; }
        void SetActiveRigSolveTab(int tab) noexcept { m_ActiveRigSolveTab = (tab == 1) ? 1 : 0; }
        int GetActiveRigSolveTab() const noexcept { return m_ActiveRigSolveTab; }

        // Compilation & pose evaluation
        bool CompilePreviewRigGraph(std::string* outError = nullptr);
        const std::shared_ptr<const RigGraphProgram>& GetCompiledPreviewRigGraph() const noexcept { return m_CompiledRigGraph; }
        const std::string& GetCompileError() const noexcept { return m_CompileError; }
        bool UpdatePreviewPose();
        RigControlStateBuffer& PreviewRigControlState() noexcept { return m_ControlState; }
        const RigControlStateBuffer& PreviewRigControlState() const noexcept { return m_ControlState; }
        std::vector<glm::mat4> GetCurrentPreviewGlobalMatrices() const;

        // 3D gizmos, picking, pose tools & presets
        void SetShowControlGizmos(bool show) noexcept { m_ShowControlGizmos = show; }
        bool GetShowControlGizmos() const noexcept { return m_ShowControlGizmos; }
        void AppendRigGraphConstraintGizmos(std::vector<RenderDebugLine>& outLines) const;
        void AppendRigControlShapeGizmos(std::vector<RenderDebugLine>& outLines) const;
        bool ProjectControlToNormalized(const std::string& controlName, glm::vec2& outNormXY) const;
        ControlRigPickResult PickPreviewControlAtNormalized(float normX, float normY, float pickRadiusPx = 18.0f) const;
        bool PickAndSelectPreviewControlAtNormalized(float normX, float normY, float pickRadiusPx = 18.0f);
        bool ApplyControlWorldEdit(const std::string& controlName, const glm::mat4& newWorldMat);
        void DrawRigControlImGuizmo(ImDrawList* dl,
                                    const ImVec2& imgMin,
                                    const ImVec2& imgMax,
                                    const PerspectiveCamera& cam,
                                    bool& inOutHudHovered);

        bool UndoRigControlPose();
        bool RedoRigControlPose();
        bool CanUndoRigControlPose() const noexcept { return !m_ControlPoseUndoStack.empty(); }
        bool CanRedoRigControlPose() const noexcept { return !m_ControlPoseRedoStack.empty(); }
        void ResetSelectedRigControl();
        void ResetAllRigControls();
        void MirrorRigControlPose();
        void CopyRigControlPose();
        bool PasteRigControlPose();
        bool SaveRigPosePreset(const std::string& name, std::string* outError = nullptr);
        bool ApplyRigPosePreset(const std::string& name, std::string* outError = nullptr);
        void SetRigGizmoOperation(int op) noexcept { m_RigGizmoOperation = std::clamp(op, 0, 2); }
        int GetRigGizmoOperation() const noexcept { return m_RigGizmoOperation; }
        void SetRigGizmoWorldSpace(bool world) noexcept { m_RigGizmoWorldSpace = world; }
        bool IsRigGizmoWorldSpace() const noexcept { return m_RigGizmoWorldSpace; }

        // Selection
        void SetSelectedRigControlName(const std::string& name) {
            m_SelectedRigControlName = name;
            if (!name.empty()) {
                m_SelectedRigNullName.clear();
                m_SelectedRigNodeIdx = -1;
            }
        }
        const std::string& GetSelectedRigControlName() const noexcept { return m_SelectedRigControlName; }
        void SetSelectedRigNullName(const std::string& name) {
            m_SelectedRigNullName = name;
            if (!name.empty()) {
                m_SelectedRigControlName.clear();
                m_SelectedRigNodeIdx = -1;
            }
        }
        const std::string& GetSelectedRigNullName() const noexcept { return m_SelectedRigNullName; }
        void SetSelectedBoneName(const std::string& name) { m_SelectedBoneName = name; }
        const std::string& GetSelectedBoneName() const noexcept { return m_SelectedBoneName; }

        // Sequence, playback & baking
        RigGraphSequence& RigSequence() noexcept { return m_RigSequence; }
        const RigGraphSequence& RigSequence() const noexcept { return m_RigSequence; }
        void SetRigAutoKey(bool enabled) noexcept { m_RigAutoKey = enabled; }
        bool IsRigAutoKeyEnabled() const noexcept { return m_RigAutoKey; }
        void SetPlaying(bool playing) noexcept { m_Playing = playing; }
        bool IsPlaying() const noexcept { return m_Playing; }
        void SetLooping(bool looping) noexcept { m_Looping = looping; }
        bool IsLooping() const noexcept { return m_Looping; }
        void SetPreviewTimeSeconds(float timeSeconds);
        float GetPreviewTimeSeconds() const noexcept { return m_PreviewTimeSeconds; }
        void KeySelectedRigControl(float timeSeconds);
        void KeyAllRigControls(float timeSeconds);
        bool ImportClipToControlRig(const std::filesystem::path& clipPath, std::string* outError = nullptr);
        bool BakeRigSequenceToClip(const std::filesystem::path& outClipPath, const RigBakeOptions& opts, std::string* outError = nullptr);
        bool BakeAndOpenInAnimationStudio(const std::filesystem::path& outClipPath, const RigBakeOptions& opts, std::string* outError = nullptr);

        void SetBottomDrawerTab(ControlRigBottomDrawerTab tab) noexcept { m_BottomDrawerTab = tab; }
        ControlRigBottomDrawerTab GetBottomDrawerTab() const noexcept { return m_BottomDrawerTab; }
        const std::filesystem::path& GetLastBakedClipPath() const noexcept { return m_LastBakedClipPath; }

        SkeletalPreviewViewport& PreviewViewport() noexcept { return m_PreviewViewport; }
        const SkeletalPreviewViewport& PreviewViewport() const noexcept { return m_PreviewViewport; }
        const std::string& GetStatusMessage() const noexcept { return m_StatusMessage; }
        uint64_t GetBackgroundTickCount() const noexcept { return m_BackgroundTickCount; }

        void SetOnPublishedCallback(std::function<void(const std::filesystem::path&)> cb) { m_OnPublished = std::move(cb); }
        void SetOnOpenInAnimationStudioCallback(std::function<void(const std::filesystem::path&)> cb) {
            m_OnOpenInAnimationStudio = std::move(cb);
        }

    private:
        void RenderWorkspaceContents();
        void RenderTopToolbar(float width);
        void RenderGuidedEmptyState(float width, float height);
        void RenderViewportPane(float width, float height);
        void RenderHierarchyPane(float width, float height);
        void RenderBottomDrawerPane(float width, float height);
        void RenderGraphCanvasPane(float width, float height);
        void RenderSequenceTimelinePane(float width, float height);
        void RenderInspectorPane(float width, float height);

        void LoadSkeletonFromReference(const std::string& skeletonRef, const std::string& ownerPath);
        void DiscoverAllSkeletonPaths();
        std::filesystem::path ComputeDefaultBakePath() const;
        void AdvancePlayback(float dt);

    private:
        bool m_IsOpen = false;
        bool m_HasExplicitDocument = false;
        Scene* m_HostScene = nullptr;
        const SceneSerializerContext* m_SerializerContext = nullptr;

        // Shared rig & preview context
        std::filesystem::path m_SkeletonPath;
        SkeletonDefinition m_SkeletonDef;
        std::shared_ptr<const Skeleton> m_Skeleton;
        std::string m_RigSignature;
        std::filesystem::path m_PreviewMeshPath;
        std::vector<std::filesystem::path> m_CompatibleMeshPaths;
        std::vector<std::filesystem::path> m_CompatibleClipPaths;
        std::vector<std::filesystem::path> m_DiscoveredRigGraphPaths;
        std::vector<std::filesystem::path> m_AllSkeletonPaths;

        // Authoring document & compiled VM state
        RigGraphEditorDocument m_Document;
        std::filesystem::path m_FilePath;
        std::shared_ptr<const RigGraphProgram> m_CompiledRigGraph;
        std::string m_CompileError;
        std::string m_ErrorNodeId;
        RigControlStateBuffer m_ControlState;
        RigGraphScratch m_RigGraphScratch;
        AnimationPose m_EvaluatedPose;
        std::vector<glm::mat4> m_EvaluatedGlobals;
        bool m_HasEvaluatedPose = false;

        // Shared 3D preview viewport
        SkeletalPreviewViewport m_PreviewViewport;
        bool m_ShowControlGizmos = true;
        bool m_ShowPreviewBones = false;
        bool m_ShowConstraintLines = false;
        bool m_LiveSimulate = true;
        int m_ActiveGraphModuleFilter = 0; // 0=All,1=Root,2=Turret,3=Legs,4=FK,5=Pistons,6=Jiggle,7=World

        // Selection & authoring UI state
        std::string m_SelectedRigControlName;
        std::string m_SelectedRigNullName;
        std::string m_SelectedBoneName;
        std::string m_HoveredBoneName;
        std::string m_HoveredRigControlName;
        int m_SelectedRigNodeIdx = -1;
        int m_ActiveRigSolveTab = 0; // 0 = Forward Solve, 1 = Backward Solve
        std::string m_HierarchyFilter;
        NodeCanvasWidget m_RigGraphCanvas;
        ControlRigBottomDrawerTab m_BottomDrawerTab = ControlRigBottomDrawerTab::RigGraph;
        float m_ViewportSplitRatio = 0.58f;
        float m_LeftPaneRatio = 0.19f;
        float m_RightPaneRatio = 0.24f;

        // Gizmo & pose tools state
        int m_RigGizmoOperation = 0; // 0 = Translate, 1 = Rotate, 2 = Scale
        bool m_RigGizmoWorldSpace = true;
        bool m_RigGizmoDragging = false;
        RigControlStateBuffer m_RigGizmoDragStartState;
        std::vector<RigControlStateBuffer> m_ControlPoseUndoStack;
        std::vector<RigControlStateBuffer> m_ControlPoseRedoStack;
        std::unordered_map<std::string, RigControlValue> m_ControlPoseClipboard;
        std::string m_PosePresetNameBuf = "Pose_1";

        // Sequence & playback state
        RigGraphSequence m_RigSequence;
        bool m_RigAutoKey = false;
        bool m_Playing = false;
        bool m_Looping = true;
        float m_PreviewTimeSeconds = 0.0f;
        int m_ImportClipComboIdx = 0;
        std::filesystem::path m_LastBakedClipPath;

        // Wizard popup state
        char m_WizardLabelBuf[64]{ "Arm_L" };
        std::string m_WizardRootBone;
        std::string m_WizardMidBone;
        std::string m_WizardEndBone;
        std::string m_WizardAimBone;

        std::string m_StatusMessage;
        bool m_StatusIsError = false;
        uint64_t m_BackgroundTickCount = 0;

        std::function<void(const std::filesystem::path&)> m_OnPublished;
        std::function<void(const std::filesystem::path&)> m_OnOpenInAnimationStudio;
    };

} // namespace Kite
