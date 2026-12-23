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
#include <Kite/AnimationResources.hpp>
#include <Kite/Entity.hpp>
#include <Kite/GuiTextureLease.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RHIViewportDescriptor.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/Skeleton.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <imgui.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Kite {

    class ImGuiLayer;

    enum class SkeletalBoneDisplayStyle : uint8_t {
        Octahedral = 0,
        Stick = 1,
        Wire = 2
    };

    struct SkeletalPreviewCameraState {
        float YawDeg = 35.0f;
        float PitchDeg = 18.0f;
        float Zoom = 1.0f;
        glm::vec3 PanOffset{ 0.0f };
    };

    struct SkeletalBonePickResult {
        bool Hit = false;
        int BoneIndex = -1;
        std::string BoneName;
        float ScreenDistancePx = 0.0f;
    };

    struct SkeletalSocketPreviewDesc {
        bool Enabled = false;
        std::string BoneName;
        glm::vec3 LocalPos{ 0.0f, 0.1f, 0.0f };
        glm::vec3 LocalRotEulerDeg{ 0.0f, 0.0f, 0.0f };
        glm::vec3 LocalScale{ 0.12f, 0.12f, 0.12f };
    };

    struct FKBoneOverride {
        glm::vec3 TranslationDelta{ 0.0f };
        glm::quat RotationDelta{ 1.0f, 0.0f, 0.0f, 0.0f };
        bool HasTranslation = false;
        bool HasRotation = false;
    };

    /**
     * Reusable isolated 3D skeletal preview host shared by Animation Studio,
     * Control Rig Studio, and Retarget Tool.
     *
     * Owns a private Scene, RHI viewport/headless targets, orbit camera (with
     * optional dual-viewport camera sync), morph target weights, socket prop
     * attachment, bone overlays (Octahedral/Stick/Wire), and CPU bone picking.
     */
    class SkeletalPreviewViewport {
    public:
        SkeletalPreviewViewport();
        ~SkeletalPreviewViewport();

        SkeletalPreviewViewport(const SkeletalPreviewViewport&) = delete;
        SkeletalPreviewViewport& operator=(const SkeletalPreviewViewport&) = delete;

        // Lifecycle & GPU resources
        void InitRHI(ImGuiLayer* imguiLayer, const char* debugName = "SkeletalPreviewViewport");
        void Shutdown();
        void ReleaseResources();
        bool IsAllocated() const noexcept;

        // Render policy & viewport size
        void SetSceneRenderSettings(const SceneRenderSettings& settings);
        void SetMatchSceneRenderPolicy(bool enabled) noexcept { m_MatchSceneRenderPolicy = enabled; }
        bool GetMatchSceneRenderPolicy() const noexcept { return m_MatchSceneRenderPolicy; }
        void SetSize(uint32_t width, uint32_t height);
        uint32_t GetWidth() const noexcept { return m_Width; }
        uint32_t GetHeight() const noexcept { return m_Height; }

        // Rig & mesh binding
        void SetSkeleton(std::shared_ptr<const Skeleton> skeleton, const std::filesystem::path& skelPath = {});
        void SetMeshPath(const std::filesystem::path& meshPath);
        void RebuildScene();
        void MarkSceneDirty() noexcept { m_SceneDirty = true; }
        bool IsSceneDirty() const noexcept { return m_SceneDirty; }

        const std::shared_ptr<const Skeleton>& GetSkeleton() const noexcept { return m_Skeleton; }
        const std::filesystem::path& GetSkeletonPath() const noexcept { return m_SkeletonPath; }
        const std::filesystem::path& GetMeshPath() const noexcept { return m_MeshPath; }
        Scene* GetScene() const noexcept { return m_Scene.get(); }
        Entity GetActor() const noexcept { return m_Actor; }

        // Camera & framing
        void SetCameraState(const SkeletalPreviewCameraState& state);
        const SkeletalPreviewCameraState& GetCameraState() const noexcept { return m_Camera; }
        void ResetCamera();
        void FocusBounds(const std::vector<glm::mat4>& globals);
        PerspectiveCamera BuildCamera(float aspect) const;
        PerspectiveCamera BuildOrbitCamera(float aspect,
                                           const glm::vec3& center,
                                           float radius,
                                           const SkeletalPreviewCameraState& camState) const;
        const glm::vec3& GetFocusCenter() const noexcept { return m_FocusCenter; }
        float GetFocusRadius() const noexcept { return m_FocusRadius; }
        void SetCameraSyncCallback(std::function<void(const SkeletalPreviewCameraState&)> cb) {
            m_OnCameraChanged = std::move(cb);
        }
        bool IsCameraNavigating() const noexcept { return m_CameraNavigating; }

        // Display options
        void SetShowBones(bool show) noexcept { m_ShowBones = show; }
        bool GetShowBones() const noexcept { return m_ShowBones; }
        void SetBoneDisplayStyle(SkeletalBoneDisplayStyle style) noexcept { m_BoneDisplayStyle = style; }
        SkeletalBoneDisplayStyle GetBoneDisplayStyle() const noexcept { return m_BoneDisplayStyle; }
        void SetShowPedestal(bool show);
        bool GetShowPedestal() const noexcept { return m_ShowPedestal; }
        void SetWireframe(bool wire) noexcept { m_Wireframe = wire; }
        bool GetWireframe() const noexcept { return m_Wireframe; }
        void SetShowInfluenceAABBs(bool show) noexcept { m_ShowInfluenceAABBs = show; }
        bool GetShowInfluenceAABBs() const noexcept { return m_ShowInfluenceAABBs; }
        void SetSourceTint(bool useSourceTint) noexcept { m_SourceTint = useSourceTint; }
        bool GetSourceTint() const noexcept { return m_SourceTint; }

        // Morph targets & socket preview
        void SetMorphWeight(const std::string& targetName, float weight);
        void ClearMorphWeights();
        const std::unordered_map<std::string, float>& GetMorphWeights() const noexcept { return m_MorphWeights; }
        void ApplyMorphWeightsToActor();

        void SetSocketPreview(const SkeletalSocketPreviewDesc& desc);
        const SkeletalSocketPreviewDesc& GetSocketPreview() const noexcept { return m_Socket; }
        bool GetSocketWorldTransform(glm::mat4& outTransform, const std::vector<glm::mat4>& globals) const;
        void SyncSocketProp(const std::vector<glm::mat4>& globals);

        // Interactive FK bone pose overrides & ImGuizmo hook (M58-A0.2)
        void SetFKBoneOverride(const std::string& boneName, const FKBoneOverride& ov);
        const FKBoneOverride* GetFKBoneOverride(const std::string& boneName) const;
        bool HasAnyFKBoneOverrides() const noexcept { return !m_FKBoneOverrides.empty(); }
        void ResetBoneOverride(const std::string& boneName);
        void ResetAllBoneOverrides();
        void ApplyFKOverridesToPose(AnimationPose& inOutPose) const;
        bool ComputePosedGlobalsWithOverrides(const AnimationPose& basePose, std::vector<glm::mat4>& outGlobals) const;

        void SetFKGizmoEnabled(bool enabled) noexcept { m_FKGizmoEnabled = enabled; }
        bool IsFKGizmoEnabled() const noexcept { return m_FKGizmoEnabled; }
        void SetFKGizmoOperation(int op) noexcept { m_FKGizmoOperation = (op == 0) ? 0 : 1; } // 0=Translate, 1=Rotate
        int GetFKGizmoOperation() const noexcept { return m_FKGizmoOperation; }
        void SetOnFKPoseCommittedCallback(std::function<void(const std::string&, const BoneTransform&)> cb) {
            m_OnFKPoseCommitted = std::move(cb);
        }
        void SetDebugLineProvider(std::function<void(std::vector<RenderDebugLine>&)> cb) {
            m_DebugLineProvider = std::move(cb);
        }

        void DrawFKBoneImGuizmo(ImDrawList* dl,
                                const ImVec2& imgMin,
                                const ImVec2& imgMax,
                                const PerspectiveCamera& cam,
                                const std::string& selectedBone,
                                const AnimationPose& basePose,
                                bool& inOutHudHovered);

        // Rendering & picking
        bool RenderToTarget(const std::vector<glm::mat4>& globals,
                            const std::vector<RenderDebugLine>& extraDebugLines = {},
                            const std::string& selectedBone = {},
                            const std::string& hoveredBone = {},
                            float deltaTime = 1.0f / 60.0f);
        RHI::RHITexture* GetColorTexture() const;
        RHIViewportDescriptor* GetRHIViewport() const noexcept { return m_RHIViewport.get(); }
        const RenderResult& GetLastRenderResult() const noexcept { return m_LastRenderResult; }
        const std::string& GetDiagnostic() const noexcept { return m_Diagnostic; }
        uint64_t GetRenderCount() const noexcept { return m_RenderCount; }
        std::vector<glm::mat4> GetCurrentGlobalMatrices() const;

        bool ProjectBoneToNormalized(const std::string& boneName,
                                     const std::vector<glm::mat4>& globals,
                                     glm::vec2& outNormXY) const;
        SkeletalBonePickResult PickBoneAtNormalized(float normX,
                                                    float normY,
                                                    const std::vector<glm::mat4>& globals,
                                                    float pickRadiusPx = 14.0f) const;

        // ImGui overlay & interactive viewport pane
        void RenderBoneOverlay(ImDrawList* drawList,
                               const ImVec2& imgMin,
                               const ImVec2& imgMax,
                               const std::vector<glm::mat4>& globals,
                               const PerspectiveCamera& camera,
                               const std::string& selectedBone,
                               const std::string& hoveredBone,
                               const std::string& externalHighlightBone = {}) const;

        /**
         * Renders the viewport image, orbit/pan/zoom navigation, bone overlay,
         * and optional click-to-pick interaction. Returns true if the user
         * changed the selected bone this frame.
         */
        bool RenderViewportPane(const char* id,
                                float width,
                                float height,
                                const std::vector<glm::mat4>& globals,
                                const std::vector<RenderDebugLine>& extraDebugLines,
                                std::string& inOutSelectedBone,
                                std::string& inOutHoveredBone,
                                bool allowBonePick = true,
                                const std::string& externalHighlightBone = {},
                                bool suppressNavigation = false);

        void ComputeDebugLines(std::vector<RenderDebugLine>& outLines,
                               const std::vector<glm::mat4>& globals,
                               const std::string& selectedBone = {},
                               const std::string& hoveredBone = {}) const;

    private:
        void SyncLighting(Scene& targetScene);
        void EnsureTargets(uint32_t width, uint32_t height);
        bool ComputeFocusBoundsInternal(const std::shared_ptr<const SkeletalMesh>& mesh,
                                        const std::vector<glm::mat4>& globals,
                                        glm::vec3& outMin,
                                        glm::vec3& outMax) const;

    private:
        ImGuiLayer* m_ImGuiLayer = nullptr;
        std::string m_DebugName = "SkeletalPreviewViewport";
        SceneRenderSettings m_HostRenderSettings{};
        bool m_HasHostRenderSettings = false;
        bool m_MatchSceneRenderPolicy = true;

        std::shared_ptr<Scene> m_Scene;
        Entity m_Actor;
        Entity m_KeyLight;
        Entity m_FillLight;
        Entity m_Pedestal;
        Entity m_SocketProp;
        std::unique_ptr<RHIViewportDescriptor> m_RHIViewport;
        std::shared_ptr<RHI::RHIViewTargets> m_HeadlessTargets;

        uint32_t m_Width = 480;
        uint32_t m_Height = 360;
        bool m_SceneDirty = true;
        bool m_CameraReset = true;

        std::shared_ptr<const Skeleton> m_Skeleton;
        std::filesystem::path m_SkeletonPath;
        std::filesystem::path m_MeshPath;

        SkeletalPreviewCameraState m_Camera{};
        glm::vec3 m_FocusCenter{ 0.0f, 0.9f, 0.0f };
        float m_FocusRadius = 1.6f;
        std::function<void(const SkeletalPreviewCameraState&)> m_OnCameraChanged;

        bool m_ShowBones = true;
        SkeletalBoneDisplayStyle m_BoneDisplayStyle = SkeletalBoneDisplayStyle::Octahedral;
        bool m_ShowPedestal = true;
        bool m_Wireframe = false;
        bool m_ShowInfluenceAABBs = false;
        bool m_SourceTint = false;

        std::unordered_map<std::string, float> m_MorphWeights;
        SkeletalSocketPreviewDesc m_Socket{};

        std::unordered_map<std::string, FKBoneOverride> m_FKBoneOverrides;
        bool m_FKGizmoEnabled = false;
        int m_FKGizmoOperation = 1; // 0=Translate, 1=Rotate (default Rotate for intuitive posing)
        bool m_FKGizmoDragging = false;
        std::string m_FKGizmoDragBone;
        BoneTransform m_FKGizmoLastLocal{};
        std::function<void(const std::string&, const BoneTransform&)> m_OnFKPoseCommitted;
        std::function<void(std::vector<RenderDebugLine>&)> m_DebugLineProvider;

        bool m_CameraNavigating = false;
        bool m_ClickDown = false;
        bool m_ClickMoved = false;
        ImVec2 m_ClickStartPos{ 0.0f, 0.0f };

        RenderResult m_LastRenderResult{};
        std::string m_Diagnostic;
        uint64_t m_RenderCount = 0;
    };

} // namespace Kite
