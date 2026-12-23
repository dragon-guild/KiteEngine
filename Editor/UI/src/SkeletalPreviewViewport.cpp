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

#include "AnimationStudioInternal.hpp"
#include <Kite/SkeletalPreviewViewport.hpp>

#include <algorithm>
#include <cmath>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

    SkeletalPreviewViewport::SkeletalPreviewViewport() = default;

    SkeletalPreviewViewport::~SkeletalPreviewViewport() {
        Shutdown();
    }

    void SkeletalPreviewViewport::InitRHI(ImGuiLayer* imguiLayer, const char* debugName) {
        m_ImGuiLayer = imguiLayer;
        if (debugName && *debugName) {
            m_DebugName = debugName;
        }
        if (m_ImGuiLayer && RHI::RHIDevice::Get().IsNativeReady()) {
            if (!m_RHIViewport) {
                m_RHIViewport = std::make_unique<RHIViewportDescriptor>();
            }
            RHIViewportDesc desc;
            desc.Width = std::max(1u, m_Width);
            desc.Height = std::max(1u, m_Height);
            desc.ColorFormat = RHI::RHITextureFormat::RGBA8_UNORM;
            desc.EnableDepth = true;
            desc.DepthFormat = RHI::RHITextureFormat::D32_FLOAT;
            desc.DebugName = m_DebugName.c_str();
            m_RHIViewport->Init(m_ImGuiLayer, desc);
        }
        m_SceneDirty = true;
    }

    void SkeletalPreviewViewport::ReleaseResources() {
        m_Actor = {};
        m_KeyLight = {};
        m_FillLight = {};
        m_Pedestal = {};
        m_SocketProp = {};
        if (m_Scene) {
            m_Scene->Clear();
            m_Scene.reset();
        }
        if (m_RHIViewport) {
            m_RHIViewport->Shutdown();
            m_RHIViewport.reset();
        }
        m_HeadlessTargets.reset();
        m_SceneDirty = true;
    }

    void SkeletalPreviewViewport::Shutdown() {
        ReleaseResources();
        m_ImGuiLayer = nullptr;
    }

    bool SkeletalPreviewViewport::IsAllocated() const noexcept {
        return m_Scene != nullptr || m_RHIViewport != nullptr || m_HeadlessTargets != nullptr;
    }

    void SkeletalPreviewViewport::SetSceneRenderSettings(const SceneRenderSettings& settings) {
        m_HostRenderSettings = settings;
        m_HasHostRenderSettings = true;
    }

    void SkeletalPreviewViewport::SetSize(uint32_t width, uint32_t height) {
        m_Width = std::max(32u, width);
        m_Height = std::max(32u, height);
    }

    void SkeletalPreviewViewport::SetSkeleton(std::shared_ptr<const Skeleton> skeleton,
                                              const std::filesystem::path& skelPath) {
        m_Skeleton = std::move(skeleton);
        m_SkeletonPath = skelPath;
        m_SceneDirty = true;
        m_CameraReset = true;
    }

    void SkeletalPreviewViewport::SetMeshPath(const std::filesystem::path& meshPath) {
        m_MeshPath = meshPath;
        m_SceneDirty = true;
        m_CameraReset = true;
    }

    void SkeletalPreviewViewport::SetShowPedestal(bool show) {
        if (m_ShowPedestal == show) return;
        m_ShowPedestal = show;
        m_SceneDirty = true;
    }

    void SkeletalPreviewViewport::SetCameraState(const SkeletalPreviewCameraState& state) {
        m_Camera.YawDeg = state.YawDeg;
        m_Camera.PitchDeg = std::clamp(state.PitchDeg, -85.0f, 85.0f);
        m_Camera.Zoom = std::clamp(state.Zoom, 0.25f, 4.0f);
        m_Camera.PanOffset = state.PanOffset;
        m_CameraReset = false;
    }

    void SkeletalPreviewViewport::ResetCamera() {
        m_Camera.YawDeg = 35.0f;
        m_Camera.PitchDeg = 18.0f;
        m_Camera.Zoom = 1.0f;
        m_Camera.PanOffset = glm::vec3(0.0f);
        m_CameraReset = true;
    }

    PerspectiveCamera SkeletalPreviewViewport::BuildOrbitCamera(float aspect,
                                                                const glm::vec3& center,
                                                                float radius,
                                                                const SkeletalPreviewCameraState& camState) const {
        const float safeAspect = std::max(0.15f, aspect);
        const float tanHalfV = std::tan(glm::radians(22.5f));
        const float tanHalfH = tanHalfV * safeAspect;
        const float minTan = std::min(tanHalfV, tanHalfH * 1.35f);
        const float fitDist = std::max(radius * 2.65f, (radius / std::max(0.08f, minTan)) * 1.10f);
        const float distance = std::max(0.6f, fitDist) * camState.Zoom;
        const float radYaw = glm::radians(camState.YawDeg);
        const float radPitch = glm::radians(camState.PitchDeg);
        const glm::vec3 target = center + camState.PanOffset;

        glm::vec3 eye;
        eye.x = target.x + distance * std::cos(radPitch) * std::sin(radYaw);
        eye.y = target.y + distance * std::sin(radPitch);
        eye.z = target.z + distance * std::cos(radPitch) * std::cos(radYaw);

        const float nearClip = std::clamp(distance * 0.005f, 0.01f, 0.5f);
        const float farClip = std::max(200.0f, distance * 10.0f + radius * 4.0f);
        PerspectiveCamera cam(45.0f, std::max(0.05f, aspect), nearClip, farClip);
        cam.SetViewMatrix(glm::lookAt(eye, target, glm::vec3(0.0f, 1.0f, 0.0f)), eye);
        return cam;
    }

    PerspectiveCamera SkeletalPreviewViewport::BuildCamera(float aspect) const {
        return BuildOrbitCamera(aspect, m_FocusCenter, m_FocusRadius, m_Camera);
    }

    bool SkeletalPreviewViewport::ComputeFocusBoundsInternal(const std::shared_ptr<const SkeletalMesh>& mesh,
                                                             const std::vector<glm::mat4>& globals,
                                                             glm::vec3& outMin,
                                                             glm::vec3& outMax) const {
        const std::shared_ptr<const Skeleton> skel = (mesh && mesh->GetSkeleton())
            ? mesh->GetSkeleton()
            : m_Skeleton;
        std::vector<glm::mat4> activeGlobals = globals;
        if (skel && activeGlobals.size() < skel->GetBoneCount()) {
            skel->ComputeBindPoseGlobalTransforms(activeGlobals);
        }
        if (mesh && skel && !mesh->GetJointBounds().empty() && !activeGlobals.empty()) {
            if (AnimationPose::ComputeDeformedBounds(*skel, mesh->GetJointBounds(), activeGlobals, outMin, outMax)) {
                return true;
            }
        }
        if (skel && !activeGlobals.empty()) {
            bool hasJoint = false;
            glm::vec3 jMin(0.0f), jMax(0.0f);
            for (const glm::mat4& m : activeGlobals) {
                const glm::vec3 p(m[3]);
                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) continue;
                if (!hasJoint) {
                    jMin = p;
                    jMax = p;
                    hasJoint = true;
                } else {
                    jMin = glm::min(jMin, p);
                    jMax = glm::max(jMax, p);
                }
            }
            if (hasJoint && glm::length(jMax - jMin) > 1e-4f) {
                outMin = jMin;
                outMax = jMax;
                return true;
            }
        }
        if (mesh) {
            outMin = mesh->GetBoundsMin();
            outMax = mesh->GetBoundsMax();
            return true;
        }
        return false;
    }

    void SkeletalPreviewViewport::FocusBounds(const std::vector<glm::mat4>& globals) {
        std::shared_ptr<const SkeletalMesh> previewMesh;
        if (m_Actor && m_Actor.HasComponent<SkeletalMeshComponent>()) {
            previewMesh = m_Actor.GetComponent<SkeletalMeshComponent>().Mesh;
        }
        glm::vec3 bMin(0.0f), bMax(0.0f);
        if (ComputeFocusBoundsInternal(previewMesh, globals, bMin, bMax)) {
            m_FocusCenter = 0.5f * (bMin + bMax);
            m_FocusRadius = std::max(0.5f, glm::length(bMax - bMin) * 0.5f);
        } else {
            m_FocusCenter = glm::vec3(0.0f, 0.9f, 0.0f);
            m_FocusRadius = 1.6f;
        }
        m_Camera.PanOffset = glm::vec3(0.0f);
        m_Camera.Zoom = 1.0f;
    }

    void SkeletalPreviewViewport::SyncLighting(Scene& targetScene) {
        m_FillLight = targetScene.CreateEntity("PreviewFillLight");
        auto& dlc2 = m_FillLight.AddComponent<DirectionalLightComponent>();
        dlc2.Azimuth = 220.0f;
        dlc2.Elevation = 28.0f;
        dlc2.Color = glm::vec3(0.82f, 0.88f, 1.0f);
        dlc2.Intensity = 0.45f;
        dlc2.AmbientIntensity = 0.06f;
        dlc2.CastShadows = false;

        m_KeyLight = targetScene.CreateEntity("PreviewKeyLight");
        auto& dlc1 = m_KeyLight.AddComponent<DirectionalLightComponent>();
        dlc1.Azimuth = 42.0f;
        dlc1.Elevation = 48.0f;
        dlc1.Color = glm::vec3(1.0f, 0.98f, 0.95f);
        dlc1.Intensity = 1.15f;
        dlc1.AmbientIntensity = 0.28f;
        dlc1.CastShadows = false;
    }

    void SkeletalPreviewViewport::RebuildScene() {
        m_Actor = {};
        m_KeyLight = {};
        m_FillLight = {};
        m_Pedestal = {};
        m_SocketProp = {};

        m_Scene = std::make_shared<Scene>();
        SyncLighting(*m_Scene);

        if (m_ShowPedestal) {
            m_Pedestal = m_Scene->CreateEntity("PreviewPedestal");
            auto& tc = m_Pedestal.GetComponent<TransformComponent>();
            tc.Translation = glm::vec3(0.0f, -0.01f, 0.0f);
            tc.Scale = glm::vec3(6.0f, 1.0f, 6.0f);
            auto& mc = m_Pedestal.AddComponent<MeshInstance3D>();
            mc.AssetPath = "builtin://plane";
            mc.PatternMode = 1;
            mc.TileScale = 5.0f;
            mc.Color1 = glm::vec4(0.145f, 0.148f, 0.155f, 1.0f);
            mc.Color2 = glm::vec4(0.115f, 0.118f, 0.124f, 1.0f);
            auto& mat = m_Pedestal.AddComponent<MaterialComponent>();
            mat.AlbedoColor = mc.Color1;
            mat.Roughness = 0.92f;
            mat.Metallic = 0.0f;
            mat.EnableSpecularHighlights = false;
            mat.EnableEnvironmentReflections = false;
        }

        m_Actor = m_Scene->CreateEntity("PreviewCharacter");
        auto& skm = m_Actor.AddComponent<SkeletalMeshComponent>();
        if (!m_MeshPath.empty()) {
            std::string ref;
            if (!FileSystem::MakeAssetReference(m_MeshPath, ref)) {
                ref = PathToUtf8(m_MeshPath);
            }
            skm.AssetPath = ref;
        }
        if (!m_SkeletonPath.empty()) {
            std::string skelRef;
            if (!FileSystem::MakeAssetReference(m_SkeletonPath, skelRef)) {
                skelRef = PathToUtf8(m_SkeletonPath);
            }
            skm.SkeletonPath = skelRef;
        }

        auto& ac = m_Actor.AddComponent<AnimatorComponent>();
        ac.Playing = false;
        ac.ApplyRootMotion = false;
        ac.AllowSceneEventDispatch = false;

        ResolveAnimationBinding(
            &skm, &ac,
            !m_MeshPath.empty() ? PathToUtf8(m_MeshPath) : PathToUtf8(m_SkeletonPath));

        m_Scene->UpdateWorldTransforms();
        ApplyMorphWeightsToActor();
        const auto globals = GetCurrentGlobalMatrices();
        SyncSocketProp(globals);
        if (m_CameraReset) {
            FocusBounds(globals);
            m_CameraReset = false;
        }
        m_SceneDirty = false;
    }

    std::vector<glm::mat4> SkeletalPreviewViewport::GetCurrentGlobalMatrices() const {
        std::vector<glm::mat4> globals;
        std::shared_ptr<const Skeleton> skel = m_Skeleton;
        if (m_Scene && m_Actor && m_Actor.HasComponent<AnimatorComponent>()) {
            const auto& ac = m_Actor.GetComponent<AnimatorComponent>();
            if (ac.AnimatorInstance) {
                if (!skel) skel = ac.AnimatorInstance->GetSkeleton();
                globals = ac.AnimatorInstance->GetGlobalMatrices();
            }
        }
        if (skel && globals.size() != skel->GetBoneCount()) {
            skel->ComputeBindPoseGlobalTransforms(globals);
        }
        return globals;
    }

    void SkeletalPreviewViewport::SetMorphWeight(const std::string& targetName, float weight) {
        if (targetName.empty()) return;
        const float clamped = std::clamp(weight, 0.0f, 1.0f);
        if (clamped <= 1e-5f) {
            m_MorphWeights.erase(targetName);
        } else {
            m_MorphWeights[targetName] = clamped;
        }
        ApplyMorphWeightsToActor();
    }

    void SkeletalPreviewViewport::ClearMorphWeights() {
        m_MorphWeights.clear();
        ApplyMorphWeightsToActor();
    }

    void SkeletalPreviewViewport::ApplyMorphWeightsToActor() {
        if (!m_Scene || !m_Actor || !m_Actor.HasComponent<SkeletalMeshComponent>()) return;
        auto& skm = m_Actor.GetComponent<SkeletalMeshComponent>();
        skm.MorphWeightOverrides = m_MorphWeights;
    }

    void SkeletalPreviewViewport::SetSocketPreview(const SkeletalSocketPreviewDesc& desc) {
        m_Socket = desc;
        if (m_SceneDirty || !m_Scene) {
            RebuildScene();
        } else {
            SyncSocketProp(GetCurrentGlobalMatrices());
        }
    }

    bool SkeletalPreviewViewport::GetSocketWorldTransform(glm::mat4& outTransform,
                                                          const std::vector<glm::mat4>& globals) const {
        if (!m_Skeleton || m_Socket.BoneName.empty()) return false;
        const int boneIdx = m_Skeleton->FindBoneIndex(m_Socket.BoneName);
        if (boneIdx < 0 || static_cast<size_t>(boneIdx) >= globals.size()) return false;
        const glm::mat4 worldMat = (m_Scene && m_Actor) ? m_Scene->GetWorldTransform(m_Actor) : glm::mat4(1.0f);
        const glm::mat4 rotMat = glm::mat4_cast(glm::quat(glm::radians(m_Socket.LocalRotEulerDeg)));
        const glm::mat4 localOffset = glm::translate(glm::mat4(1.0f), m_Socket.LocalPos) *
                                      rotMat *
                                      glm::scale(glm::mat4(1.0f), m_Socket.LocalScale);
        outTransform = worldMat * globals[static_cast<size_t>(boneIdx)] * localOffset;
        return true;
    }

    void SkeletalPreviewViewport::SyncSocketProp(const std::vector<glm::mat4>& globals) {
        if (!m_Scene) return;
        glm::mat4 socketWorld(1.0f);
        if (!m_Socket.Enabled || !GetSocketWorldTransform(socketWorld, globals)) {
            if (m_SocketProp) {
                m_Scene->DestroyEntity(m_SocketProp);
                m_SocketProp = {};
            }
            return;
        }
        if (!m_SocketProp) {
            m_SocketProp = m_Scene->CreateEntity("PreviewSocketProp");
            auto& mc = m_SocketProp.AddComponent<MeshInstance3D>();
            mc.AssetPath = "builtin://cube";
            auto& mat = m_SocketProp.AddComponent<MaterialComponent>();
            mat.AlbedoColor = glm::vec4(0.95f, 0.55f, 0.15f, 1.0f);
            mat.Roughness = 0.35f;
            mat.Metallic = 0.2f;
        }
        auto& tc = m_SocketProp.GetComponent<TransformComponent>();
        tc.Translation = glm::vec3(socketWorld[3]);
        const glm::vec3 sx(glm::length(glm::vec3(socketWorld[0])),
                           glm::length(glm::vec3(socketWorld[1])),
                           glm::length(glm::vec3(socketWorld[2])));
        glm::mat3 rotM(1.0f);
        if (sx.x > 1e-6f) rotM[0] = glm::vec3(socketWorld[0]) / sx.x;
        if (sx.y > 1e-6f) rotM[1] = glm::vec3(socketWorld[1]) / sx.y;
        if (sx.z > 1e-6f) rotM[2] = glm::vec3(socketWorld[2]) / sx.z;
        tc.Rotation = glm::degrees(glm::eulerAngles(glm::quat_cast(rotM)));
        tc.Scale = sx;
        m_Scene->UpdateWorldTransforms();
    }

    void SkeletalPreviewViewport::EnsureTargets(uint32_t width, uint32_t height) {
        m_Width = std::max(32u, width);
        m_Height = std::max(32u, height);
        if (!RHI::RHIDevice::Get().IsNativeReady()) return;

        if (m_ImGuiLayer) {
            if (!m_RHIViewport) {
                InitRHI(m_ImGuiLayer, m_DebugName.c_str());
            } else if (m_RHIViewport->GetWidth() != m_Width || m_RHIViewport->GetHeight() != m_Height) {
                m_RHIViewport->Resize(m_Width, m_Height);
            }
        } else {
            const auto settings = BuildStudioPreviewSettings(
                m_HostRenderSettings, m_HasHostRenderSettings, m_MatchSceneRenderPolicy, m_Wireframe);
            const auto authoredFog = m_Scene ? ExtractVolumetricFog(*m_Scene) : std::nullopt;
            const auto authoredDDGI = m_Scene ? ExtractDDGIProbeGrid(*m_Scene) : std::nullopt;
            ImGuiLayer::ExecuteOnActiveOwnerThread([&] {
                ConfigureHeadlessPreviewTargets(
                    m_HeadlessTargets, m_Width, m_Height, settings,
                    authoredFog ? &*authoredFog : nullptr,
                    authoredDDGI ? &*authoredDDGI : nullptr);
            });
        }
    }

    bool SkeletalPreviewViewport::RenderToTarget(const std::vector<glm::mat4>& globals,
                                                 const std::vector<RenderDebugLine>& extraDebugLines,
                                                 const std::string& selectedBone,
                                                 const std::string& hoveredBone,
                                                 float deltaTime) {
        if (m_SceneDirty || !m_Scene) {
            RebuildScene();
        }
        if (!m_Scene) {
            m_Diagnostic = "Preview scene unavailable";
            return false;
        }

        const float aspect = (m_Height > 0) ? (static_cast<float>(m_Width) / static_cast<float>(m_Height)) : 1.0f;
        const PerspectiveCamera camera = BuildCamera(aspect);
        const SceneRenderSettings settings = BuildStudioPreviewSettings(
            m_HostRenderSettings, m_HasHostRenderSettings, m_MatchSceneRenderPolicy, m_Wireframe);

        EnsureTargets(m_Width, m_Height);

        ViewRequest request;
        request.Kind = RenderViewKind::AssetPreview;
        request.Width = m_Width;
        request.Height = m_Height;
        request.Camera = camera;
        request.CameraCut = true;
        request.DeltaTime = deltaTime > 0.0f ? deltaTime : (1.0f / 60.0f);
        request.Settings = settings;
        request.Name = m_DebugName.c_str();
        ComputeDebugLines(request.ExtraDebugLines, globals, selectedBone, hoveredBone);
        if (!extraDebugLines.empty()) {
            request.ExtraDebugLines.insert(
                request.ExtraDebugLines.end(), extraDebugLines.begin(), extraDebugLines.end());
        }
        if (m_DebugLineProvider) {
            m_DebugLineProvider(request.ExtraDebugLines);
        }

        if (!RHI::RHIDevice::Get().IsNativeReady()) {
            m_Diagnostic = "No GPU rendering context available";
            return false;
        }
        if (m_RHIViewport && m_RHIViewport->IsValid()) {
            if (!m_RHIViewport->SetRenderOptions(settings, nullptr, nullptr, false)) {
                m_Diagnostic = "Preview viewport target configuration failed";
                return false;
            }
            request.ColorTarget = m_RHIViewport->GetColorTexture();
            request.DepthTarget = m_RHIViewport->GetDepthTexture();
            request.ViewTargets = m_RHIViewport->GetTargets();
        } else if (m_HeadlessTargets && m_HeadlessTargets->IsValid()) {
            request.ColorTarget = m_HeadlessTargets->Get(RHI::RHIViewTarget::Color);
            request.DepthTarget = m_HeadlessTargets->Get(RHI::RHIViewTarget::Depth);
            request.ViewTargets = m_HeadlessTargets;
        } else {
            m_Diagnostic = "Preview RHI target unavailable";
            return false;
        }

        RenderWorld world;
        RenderService::ExtractViewWorld(*m_Scene, request, world);

        m_LastRenderResult = {};
        auto renderFn = [&] { m_LastRenderResult = RenderService::Get().RenderView(std::move(world), request); };
        if (m_ImGuiLayer) {
            if (!m_ImGuiLayer->ExecuteOnOwnerThread(renderFn)) {
                m_Diagnostic = "Preview owner-thread marshal failed";
                return false;
            }
        } else {
            ImGuiLayer::ExecuteOnActiveOwnerThread(renderFn);
        }
        m_Diagnostic = m_LastRenderResult.ErrorMessage;
        if (m_LastRenderResult.Success) {
            ++m_RenderCount;
        }
        return m_LastRenderResult.Success;
    }

    RHI::RHITexture* SkeletalPreviewViewport::GetColorTexture() const {
        if (m_RHIViewport && m_RHIViewport->IsValid()) {
            return m_RHIViewport->GetColorTexture();
        }
        if (m_HeadlessTargets && m_HeadlessTargets->IsValid()) {
            return m_HeadlessTargets->Get(RHI::RHIViewTarget::Color);
        }
        return nullptr;
    }

} // namespace Kite
