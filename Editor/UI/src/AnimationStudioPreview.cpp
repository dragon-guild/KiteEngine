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

namespace Kite {
using namespace Kite::AnimationStudioInternal;

    void AnimationStudioPanel::SetPlaybackSpeed(float speed) {
        m_PlaybackSpeed = std::clamp(speed, 0.0f, 8.0f);
    }

    float AnimationStudioPanel::GetActiveTransportDuration() const {
        if (m_Mode == AnimationStudioMode::Montage && m_MontagePreviewClipRuntime) {
            return std::max(0.001f, m_MontagePreviewClipDef.Duration);
        }
        if (m_Mode == AnimationStudioMode::Rig && m_InPlacePreviewAnimator) {
            return std::max(0.001f, m_InPlacePreviewClipDef.Duration);
        }
        return std::max(0.001f, m_ClipDoc.GetDefinition().Duration);
    }

    float AnimationStudioPanel::GetActiveTransportFrameRate() const {
        if (m_Mode == AnimationStudioMode::Montage && m_MontagePreviewClipRuntime) {
            return m_MontagePreviewClipDef.FrameRate > 0.0f ? m_MontagePreviewClipDef.FrameRate : 30.0f;
        }
        if (m_Mode == AnimationStudioMode::Rig && m_InPlacePreviewAnimator) {
            return m_InPlacePreviewClipDef.FrameRate > 0.0f ? m_InPlacePreviewClipDef.FrameRate : 30.0f;
        }
        return m_ClipDoc.GetDefinition().FrameRate > 0.0f ? m_ClipDoc.GetDefinition().FrameRate : 30.0f;
    }

    void AnimationStudioPanel::ClearMontagePreviewCache() {
        m_MontagePreviewClipRef.clear();
        m_MontagePreviewClipDef = {};
        m_MontagePreviewClipRuntime.reset();
        m_MontagePreviewProgram.reset();
        m_MontagePreviewAnimator.reset();
        m_MontagePreviewSkeleton.reset();
    }

    bool AnimationStudioPanel::UpdateMontagePreviewPose(float timeSeconds) {
        if (!m_Skeleton) return false;
        if (m_PreviewSceneDirty || !m_PreviewScene) {
            RebuildPreviewScene();
        }
        if (!m_PreviewScene || !m_PreviewActor || !m_PreviewActor.HasComponent<AnimatorComponent>()) {
            return false;
        }

        auto& ac = m_PreviewActor.GetComponent<AnimatorComponent>();
        if (m_MontageDef.ClipRef.empty()) {
            const bool wasBound = (ac.AnimatorInstance && ac.AnimatorInstance == m_MontagePreviewAnimator);
            ClearMontagePreviewCache();
            if (wasBound) {
                ac.AnimatorInstance.reset();
                ac.HasPresentationHistory = false;
                ++ac.ExecutedPoseEvalCount;
                SyncPreviewSocketProp();
            }
            return false;
        }

        const bool needReload = !m_MontagePreviewAnimator ||
                                m_MontagePreviewClipRef != m_MontageDef.ClipRef ||
                                m_MontagePreviewSkeleton != m_Skeleton ||
                                m_MontagePreviewLooping != m_Looping;
        if (needReload) {
            const std::string ownerPath = !m_MontagePath.empty()
                ? PathToUtf8(m_MontagePath)
                : PathToUtf8(m_SkeletonPath);
            const std::filesystem::path clipPath = ResolveRefToAbsolute(m_MontageDef.ClipRef, ownerPath);
            std::string err;
            auto runtimeClip = LoadAnimationClipResource(PathToUtf8(clipPath), m_Skeleton, ownerPath, &err);
            if (!runtimeClip) {
                ClearMontagePreviewCache();
                if (!err.empty()) {
                    m_StatusBanner = err;
                    m_StatusIsError = true;
                }
                return false;
            }
            AnimationClipDefinition defMeta;
            defMeta.Name = runtimeClip->GetName().empty()
                ? StripAssetExtension(PathToUtf8(clipPath.filename()))
                : runtimeClip->GetName();
            defMeta.Duration = std::max(0.001f, runtimeClip->GetDuration());
            defMeta.FrameRate = runtimeClip->GetTicksPerSecond() > 0.0f ? runtimeClip->GetTicksPerSecond() : 30.0f;
            defMeta.SkeletonRef = m_SkeletonPath.empty() ? std::string{} : ToPreferredAssetRef(m_SkeletonPath);
            defMeta.CompatibilitySignature = m_RigSignature;

            std::shared_ptr<const CompiledControllerProgram> prog;
            std::shared_ptr<Animator> anim;
            BuildSingleClipPreviewProgramAndAnimator(
                defMeta, m_Skeleton, m_SkeletonDef, m_SkeletonPath, runtimeClip, m_Looping, prog, anim);
            if (!anim) {
                ClearMontagePreviewCache();
                return false;
            }
            m_MontagePreviewClipRef = m_MontageDef.ClipRef;
            m_MontagePreviewClipDef = std::move(defMeta);
            m_MontagePreviewClipRuntime = std::move(runtimeClip);
            m_MontagePreviewProgram = std::move(prog);
            m_MontagePreviewAnimator = std::move(anim);
            m_MontagePreviewSkeleton = m_Skeleton;
            m_MontagePreviewLooping = m_Looping;
        }

        if (!m_MontagePreviewAnimator) return false;
        m_MontagePreviewAnimator->Reset();
        m_MontagePreviewAnimator->Update(std::max(0.0f, timeSeconds));
        ac.AllowSceneEventDispatch = false;
        ac.ApplyRootMotion = false;
        ac.HasPresentationHistory = false;
        ac.AnimatorInstance = m_MontagePreviewAnimator;
        ++ac.ExecutedPoseEvalCount;
        SyncPreviewSocketProp();
        return true;
    }

    void AnimationStudioPanel::SetPreviewTimeSeconds(float timeSeconds) {
        auto wrapOrClamp = [&](float t, float duration) {
            const float d = std::max(0.001f, duration);
            if (m_Looping) {
                float wrapped = std::fmod(t, d);
                if (wrapped < 0.0f) wrapped += d;
                return wrapped;
            }
            return std::clamp(t, 0.0f, d);
        };

        const float duration = GetActiveTransportDuration();
        m_PreviewTimeSeconds = wrapOrClamp(timeSeconds, duration);
        if (m_Mode == AnimationStudioMode::Clip) {
            UpdateClipPreviewPose(m_PreviewTimeSeconds);
        } else if (m_Mode == AnimationStudioMode::Montage) {
            UpdateMontagePreviewPose(m_PreviewTimeSeconds);
        } else if (m_Mode == AnimationStudioMode::Rig && m_InPlacePreviewAnimator &&
                   m_PreviewScene && m_PreviewActor && m_PreviewActor.HasComponent<AnimatorComponent>()) {
            auto& ac = m_PreviewActor.GetComponent<AnimatorComponent>();
            ac.AnimatorInstance = m_InPlacePreviewAnimator;
            ac.AnimatorInstance->Reset();
            ac.AnimatorInstance->Update(m_PreviewTimeSeconds);
            ac.HasPresentationHistory = false;
            ++ac.ExecutedPoseEvalCount;
            SyncPreviewSocketProp();
        }
    }

    void AnimationStudioPanel::StepFrame(int deltaFrames) {
        const float fps = GetActiveTransportFrameRate();
        const float dt = static_cast<float>(deltaFrames) / fps;
        if (m_Mode == AnimationStudioMode::Controller) {
            m_Playing = false;
            StepControllerPreview(std::max(0.0f, dt));
        } else {
            m_Playing = false;
            SetPreviewTimeSeconds(m_PreviewTimeSeconds + dt);
        }
    }

    void AnimationStudioPanel::CollectCrossedClipFeedback(float prevTime, float nextTime, bool wrapped) {
        const auto& def = m_ClipDoc.GetDefinition();
        const float dur = std::max(0.001f, def.Duration);
        auto didCross = [&](float t) {
            if (!std::isfinite(t)) return false;
            if (!wrapped) {
                return (t > prevTime && t <= nextTime) ||
                       (prevTime <= 1e-5f && t <= 1e-5f && nextTime > 0.0f);
            }
            return (t > prevTime && t <= dur + 1e-5f) || (t >= 0.0f && t <= nextTime);
        };
        auto pushFeedback = [&](bool isMarker, const std::string& name, float t) {
            m_FiredClipFeedback.push_back({ isMarker, name, t, 1.4f });
            if (m_FiredClipFeedback.size() > 6u) {
                m_FiredClipFeedback.erase(m_FiredClipFeedback.begin());
            }
        };
        for (const auto& ev : def.Events) {
            if (didCross(ev.Time)) pushFeedback(false, ev.Name.empty() ? "Event" : ev.Name, ev.Time);
        }
        for (const auto& mk : def.SyncMarkers) {
            if (didCross(mk.Time)) pushFeedback(true, mk.Name.empty() ? "Marker" : mk.Name, mk.Time);
        }
    }

    void AnimationStudioPanel::ResetPreviewPose() {
        m_PreviewTimeSeconds = 0.0f;
        m_Playing = false;
        m_PreviewRecentEvents.clear();
        ClearFiredClipFeedback();
        if (m_PreviewScene && m_PreviewActor && m_PreviewActor.HasComponent<AnimatorComponent>()) {
            auto& ac = m_PreviewActor.GetComponent<AnimatorComponent>();
            if (m_Mode == AnimationStudioMode::Rig) {
                ac.AnimatorInstance.reset();
            } else if (ac.AnimatorInstance) {
                ac.AnimatorInstance->Reset();
                if (m_Mode == AnimationStudioMode::Controller) {
                    for (const auto& [n, v] : m_PreviewFloatCache) ac.AnimatorInstance->SetFloat(n, v);
                    for (const auto& [n, v] : m_PreviewIntCache) ac.AnimatorInstance->SetInt(n, v);
                    for (const auto& [n, v] : m_PreviewBoolCache) ac.AnimatorInstance->SetBool(n, v);
                }
                ac.AnimatorInstance->Update(0.0f);
                if (ac.AnimatorInstance->GetStateMachine()) {
                    ac.AnimatorInstance->GetStateMachine()->ClearCommittedEvents();
                }
            }
            ac.HasPresentationHistory = false;
            ++ac.ExecutedPoseEvalCount;
        }
        if (m_Mode == AnimationStudioMode::Clip) {
            UpdateClipPreviewPose(0.0f);
        } else if (m_Mode == AnimationStudioMode::Montage) {
            UpdateMontagePreviewPose(0.0f);
        } else {
            SyncPreviewSocketProp();
        }
    }

    void AnimationStudioPanel::ResetPreviewCamera() {
        m_CameraYaw = 35.0f;
        m_CameraPitch = 18.0f;
        m_CameraZoom = 1.0f;
        m_CameraPanOffset = glm::vec3(0.0f);
        m_PreviewCameraReset = true;
    }

    namespace {
        /// Computes posed local bounds for preview framing, preferring deformed joint bounds
        /// over raw unskinned vertex bounds (whose units may be pre-skeleton scale, e.g. cm).
        bool ComputePreviewFocusBounds(const std::shared_ptr<const SkeletalMesh>& mesh,
                                       const std::shared_ptr<const Skeleton>& fallbackSkeleton,
                                       const std::vector<glm::mat4>& globals,
                                       glm::vec3& outMin,
                                       glm::vec3& outMax) {
            const std::shared_ptr<const Skeleton> skel = (mesh && mesh->GetSkeleton())
                ? mesh->GetSkeleton()
                : fallbackSkeleton;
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
                    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                        continue;
                    }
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
    } // namespace

    void AnimationStudioPanel::FocusPreviewBounds() {
        std::shared_ptr<const SkeletalMesh> previewMesh;
        if (m_PreviewActor && m_PreviewActor.HasComponent<SkeletalMeshComponent>()) {
            previewMesh = m_PreviewActor.GetComponent<SkeletalMeshComponent>().Mesh;
        }
        glm::vec3 bMin(0.0f), bMax(0.0f);
        if (ComputePreviewFocusBounds(previewMesh, m_Skeleton, GetCurrentPreviewGlobalMatrices(), bMin, bMax)) {
            m_PreviewFocusCenter = 0.5f * (bMin + bMax);
            m_PreviewFocusRadius = std::max(0.5f, glm::length(bMax - bMin) * 0.5f);
            m_CameraPanOffset = glm::vec3(0.0f);
            m_CameraZoom = 1.0f;
            return;
        }
        m_PreviewFocusCenter = glm::vec3(0.0f, 0.9f, 0.0f);
        m_PreviewFocusRadius = 1.6f;
        m_CameraPanOffset = glm::vec3(0.0f);
        m_CameraZoom = 1.0f;
    }

    bool AnimationStudioPanel::FocusBone(const std::string& boneName) {
        if (!m_Skeleton || boneName.empty()) return false;
        const int boneIdx = m_Skeleton->FindBoneIndex(boneName);
        if (boneIdx < 0) return false;
        const std::vector<glm::mat4> globals = GetCurrentPreviewGlobalMatrices();
        if (static_cast<size_t>(boneIdx) >= globals.size()) return false;

        const glm::mat4 actorWorld = (m_PreviewScene && m_PreviewActor)
            ? m_PreviewScene->GetWorldTransform(m_PreviewActor)
            : glm::mat4(1.0f);
        const glm::vec3 bonePos = glm::vec3(actorWorld * globals[static_cast<size_t>(boneIdx)][3]);
        if (!IsFiniteVec3(bonePos)) return false;

        const auto& bones = m_Skeleton->GetBones();
        float mainChildSpan = 0.0f;
        float anyChildSpan = 0.0f;
        for (size_t i = 0; i < bones.size() && i < globals.size(); ++i) {
            if (bones[i].ParentID != boneIdx) continue;
            const glm::vec3 childPos = glm::vec3(actorWorld * globals[i][3]);
            if (!IsFiniteVec3(childPos)) continue;
            const float d = glm::length(childPos - bonePos);
            if (!std::isfinite(d) || d <= 1e-4f) continue;
            anyChildSpan = std::max(anyChildSpan, d);
            if (IsMainAnatomicalBone(bones[i].Name)) {
                mainChildSpan = std::max(mainChildSpan, d);
            }
        }

        float boneSpan = (mainChildSpan > 1e-4f) ? mainChildSpan : anyChildSpan;
        if (boneSpan <= 1e-4f) {
            const int parentIdx = bones[static_cast<size_t>(boneIdx)].ParentID;
            if (parentIdx >= 0 && static_cast<size_t>(parentIdx) < globals.size()) {
                const glm::vec3 parentPos = glm::vec3(actorWorld * globals[static_cast<size_t>(parentIdx)][3]);
                if (IsFiniteVec3(parentPos)) {
                    boneSpan = glm::length(bonePos - parentPos);
                }
            }
        }
        if (!std::isfinite(boneSpan) || boneSpan <= 1e-4f) {
            boneSpan = m_PreviewFocusRadius * 0.18f;
        }

        const float desiredDist = std::clamp(boneSpan * 4.5f, 0.22f, std::max(0.6f, m_PreviewFocusRadius * 1.4f));
        const float baseDist = std::max(0.6f, m_PreviewFocusRadius * 2.75f);
        m_CameraPanOffset = bonePos - m_PreviewFocusCenter;
        m_CameraZoom = std::clamp(desiredDist / baseDist, 0.08f, 0.85f);
        m_PreviewCameraReset = false;
        return true;
    }

    bool AnimationStudioPanel::FocusSelectedBone() {
        return FocusBone(m_SelectedBoneName);
    }

    void AnimationStudioPanel::SetPreviewSize(uint32_t width, uint32_t height) {
        m_PreviewWidth = std::max(32u, width);
        m_PreviewHeight = std::max(32u, height);
    }

    void AnimationStudioPanel::SyncPreviewLighting(Scene& targetScene) {
        Entity fill = targetScene.CreateEntity("StudioFillLight");
        auto& dlc2 = fill.AddComponent<DirectionalLightComponent>();
        dlc2.Azimuth = 220.0f;
        dlc2.Elevation = 28.0f;
        dlc2.Color = glm::vec3(0.82f, 0.88f, 1.0f);
        dlc2.Intensity = 0.45f;
        dlc2.AmbientIntensity = 0.06f;
        dlc2.CastShadows = false;

        Entity key = targetScene.CreateEntity("StudioKeyLight");
        auto& dlc1 = key.AddComponent<DirectionalLightComponent>();
        dlc1.Azimuth = 42.0f;
        dlc1.Elevation = 48.0f;
        dlc1.Color = glm::vec3(1.0f, 0.98f, 0.95f);
        dlc1.Intensity = 1.15f;
        dlc1.AmbientIntensity = 0.28f;
        dlc1.CastShadows = false;

        if (&targetScene == m_PreviewScene.get()) {
            m_PreviewFillLight = fill;
            m_PreviewKeyLight = key;
        }
    }

    void AnimationStudioPanel::RebuildPreviewScene() {
        m_PreviewActor = {};
        m_PreviewKeyLight = {};
        m_PreviewFillLight = {};
        m_PreviewPedestal = {};
        m_PreviewSocketProp = {};

        m_PreviewScene = std::make_shared<Scene>();
        SyncPreviewLighting(*m_PreviewScene);

        if (m_ShowPedestal) {
            m_PreviewPedestal = m_PreviewScene->CreateEntity("StudioPedestal");
            auto& tc = m_PreviewPedestal.GetComponent<TransformComponent>();
            tc.Translation = glm::vec3(0.0f, -0.01f, 0.0f);
            tc.Scale = glm::vec3(6.0f, 1.0f, 6.0f);
            auto& mc = m_PreviewPedestal.AddComponent<MeshInstance3D>();
            mc.AssetPath = "builtin://plane";
            mc.PatternMode = 1;
            mc.TileScale = 5.0f;
            mc.Color1 = glm::vec4(0.145f, 0.148f, 0.155f, 1.0f);
            mc.Color2 = glm::vec4(0.115f, 0.118f, 0.124f, 1.0f);
            auto& mat = m_PreviewPedestal.AddComponent<MaterialComponent>();
            mat.AlbedoColor = mc.Color1;
            mat.Roughness = 0.92f;
            mat.Metallic = 0.0f;
            mat.EnableSpecularHighlights = false;
            mat.EnableEnvironmentReflections = false;
        }

        m_PreviewActor = m_PreviewScene->CreateEntity("StudioCharacter");
        auto& skm = m_PreviewActor.AddComponent<SkeletalMeshComponent>();
        if (!m_PreviewMeshPath.empty()) {
            std::string ref;
            if (!FileSystem::MakeAssetReference(m_PreviewMeshPath, ref)) {
                ref = PathToUtf8(m_PreviewMeshPath);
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

        auto& ac = m_PreviewActor.AddComponent<AnimatorComponent>();
        ac.Playing = false;
        ac.ApplyRootMotion = false;          // Studio transport never drives root motion into Edit/Play scenes.
        ac.AllowSceneEventDispatch = false;  // Studio transport never dispatches SceneEventBus gameplay events.

        ResolveAnimationBinding(&skm, &ac, !m_PreviewMeshPath.empty() ? PathToUtf8(m_PreviewMeshPath) : PathToUtf8(m_SkeletonPath));

        m_PreviewScene->UpdateWorldTransforms();
        SyncPreviewSocketProp();
        if (m_PreviewCameraReset) {
            FocusPreviewBounds();
            m_PreviewCameraReset = false;
        }
        m_PreviewSceneDirty = false;
    }

    std::vector<glm::mat4> AnimationStudioPanel::GetCurrentPreviewGlobalMatrices() const {
        std::vector<glm::mat4> globals;
        std::shared_ptr<const Skeleton> skel = m_Skeleton;
        if (m_PreviewScene && m_PreviewActor && m_PreviewActor.HasComponent<AnimatorComponent>()) {
            const auto& ac = m_PreviewActor.GetComponent<AnimatorComponent>();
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

    void AnimationStudioPanel::SyncPreviewSocketProp() {
        if (!m_PreviewScene) return;
        glm::mat4 socketWorld(1.0f);
        if (!m_TestSocketEnabled || !GetPreviewSocketWorldTransform(socketWorld)) {
            if (m_PreviewSocketProp) {
                m_PreviewScene->DestroyEntity(m_PreviewSocketProp);
                m_PreviewSocketProp = {};
            }
            return;
        }

        if (!m_PreviewSocketProp) {
            m_PreviewSocketProp = m_PreviewScene->CreateEntity("StudioSocketProp");
            auto& mc = m_PreviewSocketProp.AddComponent<MeshInstance3D>();
            mc.AssetPath = "builtin://cube";
            mc.PatternMode = 0;
            mc.Color1 = glm::vec4(0.95f, 0.72f, 0.20f, 1.0f);
        }

        auto& tc = m_PreviewSocketProp.GetComponent<TransformComponent>();
        tc.Translation = glm::vec3(socketWorld[3]);
        const float sx = glm::length(glm::vec3(socketWorld[0]));
        const float sy = glm::length(glm::vec3(socketWorld[1]));
        const float sz = glm::length(glm::vec3(socketWorld[2]));
        tc.Scale = glm::vec3(sx > 1e-6f ? sx : 1e-6f, sy > 1e-6f ? sy : 1e-6f, sz > 1e-6f ? sz : 1e-6f);
        glm::mat3 rotMat(
            glm::vec3(socketWorld[0]) / tc.Scale.x,
            glm::vec3(socketWorld[1]) / tc.Scale.y,
            glm::vec3(socketWorld[2]) / tc.Scale.z);
        const glm::quat q = glm::normalize(glm::quat_cast(rotMat));
        tc.Rotation = glm::degrees(glm::eulerAngles(q));
        m_PreviewScene->UpdateWorldTransforms();
    }

    void AnimationStudioPanel::UpdateClipPreviewPose(float timeSeconds) {
        if (!m_Skeleton || !m_PreviewScene || !m_PreviewActor) return;
        const AnimationClipDefinition* candidate = m_ClipDoc.IsInTransaction()
            ? m_ClipDoc.GetTransactionCandidate()
            : nullptr;
        const AnimationClipDefinition& def = candidate ? *candidate : m_ClipDoc.GetDefinition();
        const bool inTx = (candidate != nullptr);

        const bool needRecompile = !m_CompiledPreviewClip || !m_ClipPreviewProgram || !m_ClipPreviewAnimator ||
                                   m_ClipPreviewSkeleton != m_Skeleton ||
                                   m_ClipPreviewLooping != m_Looping ||
                                   inTx || m_ClipPreviewWasInTransaction ||
                                   m_ClipPreviewRev != m_ClipDoc.GetCurrentRevision();
        if (needRecompile) {
            m_CompiledPreviewClip = BuildRuntimeClipFromDef(def, m_Skeleton);
            m_ClipPreviewRev = m_ClipDoc.GetCurrentRevision();
            m_ClipPreviewSkeleton = m_Skeleton;
            m_ClipPreviewLooping = m_Looping;
            m_ClipPreviewWasInTransaction = inTx;

            BuildSingleClipPreviewProgramAndAnimator(
                def, m_Skeleton, m_SkeletonDef, m_SkeletonPath, m_CompiledPreviewClip, m_Looping,
                m_ClipPreviewProgram, m_ClipPreviewAnimator);
            if (!m_ClipPreviewAnimator) return;
        }

        if (!m_ClipPreviewAnimator) return;
        m_ClipPreviewAnimator->Reset();
        m_ClipPreviewAnimator->Update(std::max(0.0f, timeSeconds));

        auto& ac = m_PreviewActor.GetComponent<AnimatorComponent>();
        ac.AllowSceneEventDispatch = false;
        ac.ApplyRootMotion = false;
        ac.HasPresentationHistory = false;
        ac.AnimatorInstance = m_ClipPreviewAnimator;
        ++ac.ExecutedPoseEvalCount;
        SyncPreviewSocketProp();
    }

    void AnimationStudioPanel::RecompileControllerForPreview() {
        m_ControllerErrors.clear();
        m_ControllerErrorNodeIds.clear();
        const auto& def = m_ControllerDoc.GetDefinition();
        m_ControllerCompiledRev = m_ControllerDoc.GetCurrentRevision();

        if (!m_Skeleton) {
            if (!def.SkeletonRef.empty()) {
                const std::string ownerPath = !m_ControllerDoc.GetFilePath().empty()
                    ? m_ControllerDoc.GetFilePath()
                    : PathToUtf8(FileSystem::GetAssetDirectory());
                LoadRigFromReference(def.SkeletonRef, ownerPath);
            }
            if (!m_Skeleton) {
                m_ControllerErrors.push_back("No valid Skeleton bound to AnimatorController.");
                return;
            }
        }

        auto flagErrorStatesFromDiag = [&](const std::string& diagMsg) {
            bool matchedSpecific = false;
            for (const auto& st : def.States) {
                const bool hitId = (!st.Id.empty() && diagMsg.find(st.Id) != std::string::npos);
                const bool hitName = (!st.Name.empty() && diagMsg.find(st.Name) != std::string::npos);
                const bool hitClip = (!st.MotionAssetRef.empty() && diagMsg.find(st.MotionAssetRef) != std::string::npos);
                bool hitPoint = false;
                for (const auto& bp : st.BlendPoints) {
                    if (!bp.ClipRef.empty() && diagMsg.find(bp.ClipRef) != std::string::npos) {
                        hitPoint = true;
                        break;
                    }
                }
                if (hitId || hitName || hitClip || hitPoint) {
                    if (std::find(m_ControllerErrorNodeIds.begin(), m_ControllerErrorNodeIds.end(), st.Id) == m_ControllerErrorNodeIds.end()) {
                        m_ControllerErrorNodeIds.push_back(st.Id);
                    }
                    matchedSpecific = true;
                }
            }
            auto flagIfMatch = [&](const AnimationId& id, const std::string& name) {
                const bool hitId = (!id.empty() && diagMsg.find(id) != std::string::npos);
                const bool hitName = (!name.empty() && diagMsg.find(name) != std::string::npos);
                if (hitId || hitName) {
                    if (std::find(m_ControllerErrorNodeIds.begin(), m_ControllerErrorNodeIds.end(), id) == m_ControllerErrorNodeIds.end()) {
                        m_ControllerErrorNodeIds.push_back(id);
                    }
                    matchedSpecific = true;
                }
            };
            for (const auto& a : def.StateAliases) flagIfMatch(a.Id, a.Name);
            for (const auto& c : def.Conduits) flagIfMatch(c.Id, c.Name);
            for (const auto& sub : def.SubStateMachines) flagIfMatch(sub.Id, sub.Name);
            for (const auto& pg : def.PoseGraphNodes) flagIfMatch(pg.Id, pg.Name);
            if (!matchedSpecific && !def.States.empty()) {
                const AnimationId& fallbackId = !def.EntryStateId.empty() ? def.EntryStateId : def.States.front().Id;
                if (std::find(m_ControllerErrorNodeIds.begin(), m_ControllerErrorNodeIds.end(), fallbackId) == m_ControllerErrorNodeIds.end()) {
                    m_ControllerErrorNodeIds.push_back(fallbackId);
                }
            }
        };

        std::vector<std::string> errs;
        if (!def.Validate(&errs)) {
            for (const auto& e : errs) {
                flagErrorStatesFromDiag(e);
            }
            m_ControllerErrors = std::move(errs);
            return; // Keep last valid program active in preview.
        }

        const uint64_t semHash = def.ComputeSemanticHash();
        if (m_LastValidProgram && m_PreviewControllerAnimator &&
            m_LastValidProgram->Rig == m_Skeleton &&
            m_LastValidProgram->SemanticRevision == semHash &&
            m_CompiledSoloStateId == m_SoloPreviewStateId) {
            if (m_PreviewScene && m_PreviewActor && m_PreviewActor.HasComponent<AnimatorComponent>()) {
                auto& ac = m_PreviewActor.GetComponent<AnimatorComponent>();
                if (ac.AnimatorInstance != m_PreviewControllerAnimator) {
                    ac.AllowSceneEventDispatch = false;
                    ac.ApplyRootMotion = false;
                    ac.HasPresentationHistory = false;
                    ac.AnimatorInstance = m_PreviewControllerAnimator;
                    ++ac.ExecutedPoseEvalCount;
                }
            }
            return; // Layout-only edit: preserve live playback, phase, and program instance!
        }

        AnimatorControllerDefinition soloDefStorage;
        const AnimatorControllerDefinition* compileDefPtr = &def;
        AnimationId compiledSolo;
        if (!m_SoloPreviewStateId.empty()) {
            if (def.FindState(m_SoloPreviewStateId) == nullptr) {
                m_SoloPreviewStateId.clear();
            } else {
                soloDefStorage = def;
                soloDefStorage.EntryStateId = m_SoloPreviewStateId;
                soloDefStorage.Transitions.clear();
                compileDefPtr = &soloDefStorage;
                compiledSolo = m_SoloPreviewStateId;
            }
        }

        std::string compileDiag;
        const std::string ownerPath = !m_ControllerDoc.GetFilePath().empty()
            ? m_ControllerDoc.GetFilePath()
            : PathToUtf8(m_SkeletonPath);
        auto sm = AnimationAssetCodec::CompileStateMachineFromDefinition(*compileDefPtr, m_Skeleton, ownerPath, &compileDiag);
        if (!sm || !sm->GetCompiledProgram()) {
            const std::string errStr = compileDiag.empty() ? "Controller compilation failed" : compileDiag;
            flagErrorStatesFromDiag(errStr);
            m_ControllerErrors.push_back(errStr);
            return; // Retain last valid CompiledControllerProgram.
        }

        m_CompiledSoloStateId = compiledSolo;
        m_LastValidProgram = sm->GetCompiledProgram();
        m_PreviewControllerAnimator = std::make_shared<Animator>(m_Skeleton);
        m_PreviewControllerAnimator->SetStateMachine(sm);
        m_PreviewControllerAnimator->Reset();
        for (const auto& p : def.Parameters) {
            if (p.Type == AnimatorParameterType::Float) {
                auto it = m_PreviewFloatCache.find(p.Name);
                if (it != m_PreviewFloatCache.end()) m_PreviewControllerAnimator->SetFloat(p.Name, it->second);
            } else if (p.Type == AnimatorParameterType::Int) {
                auto it = m_PreviewIntCache.find(p.Name);
                if (it != m_PreviewIntCache.end()) m_PreviewControllerAnimator->SetInt(p.Name, it->second);
            } else if (p.Type == AnimatorParameterType::Bool) {
                auto it = m_PreviewBoolCache.find(p.Name);
                if (it != m_PreviewBoolCache.end()) m_PreviewControllerAnimator->SetBool(p.Name, it->second);
            }
        }
        m_PreviewControllerAnimator->Update(0.0f);
        if (!m_PreviewLinkedLayerPaths.empty()) {
            const auto savedLinks = m_PreviewLinkedLayerPaths;
            for (const auto& [slotName, layerPath] : savedLinks) {
                std::string linkErr;
                SetPreviewLinkedLayer(slotName, layerPath, 0.0f, &linkErr);
            }
        }

        if (m_PreviewScene && m_PreviewActor && m_PreviewActor.HasComponent<AnimatorComponent>()) {
            auto& ac = m_PreviewActor.GetComponent<AnimatorComponent>();
            ac.AllowSceneEventDispatch = false;
            ac.ApplyRootMotion = false;
            ac.HasPresentationHistory = false;
            ac.AnimatorInstance = m_PreviewControllerAnimator;
            ++ac.ExecutedPoseEvalCount;
        }
        SyncPreviewSocketProp();
    }

    bool AnimationStudioPanel::SetPreviewLinkedLayer(const std::string& slotName,
                                                     const std::filesystem::path& controllerPath,
                                                     float blendSeconds,
                                                     std::string* outError) {
        if (controllerPath.empty()) {
            return ClearPreviewLinkedLayer(slotName, blendSeconds);
        }
        auto fail = [&](const std::string& msg) {
            m_PreviewLinkedLayerError = msg;
            if (outError) *outError = msg;
            return false;
        };
        if (slotName.empty()) {
            return fail("Linked layer slot name is empty");
        }
        if (!m_PreviewControllerAnimator || !m_Skeleton) {
            return fail("No compiled preview controller is active");
        }

        const std::string key = PathToUtf8(controllerPath.lexically_normal());
        std::shared_ptr<const CompiledControllerProgram> subProg;
        auto cachedIt = m_PreviewLinkedLayerPrograms.find(key);
        if (cachedIt != m_PreviewLinkedLayerPrograms.end() && cachedIt->second &&
            cachedIt->second->Rig == m_Skeleton) {
            subProg = cachedIt->second;
        } else {
            AnimatorControllerDefinition subDef;
            std::string loadErr;
            if (!AnimationAssetCodec::LoadAnimatorController(key, subDef, &loadErr)) {
                return fail(loadErr.empty() ? ("Failed to load linked controller: " + key) : loadErr);
            }
            std::string compileErr;
            auto subSm = AnimationAssetCodec::CompileStateMachineFromDefinition(subDef, m_Skeleton, key, &compileErr);
            if (!subSm || !subSm->GetCompiledProgram()) {
                return fail(compileErr.empty() ? ("Failed to compile linked controller: " + key) : compileErr);
            }
            subProg = subSm->GetCompiledProgram();
            m_PreviewLinkedLayerPrograms[key] = subProg;
        }

        std::string linkDiag;
        if (!m_PreviewControllerAnimator->LinkLayerProgram(slotName, subProg, blendSeconds, &linkDiag)) {
            return fail(linkDiag.empty() ? ("Failed to link layer into slot '" + slotName + "'") : linkDiag);
        }
        m_PreviewLinkedLayerPaths[slotName] = controllerPath;
        m_PreviewLinkedLayerError.clear();
        m_PreviewControllerAnimator->Update(0.0f);
        return true;
    }

    bool AnimationStudioPanel::ClearPreviewLinkedLayer(const std::string& slotName, float blendSeconds) {
        m_PreviewLinkedLayerPaths.erase(slotName);
        m_PreviewLinkedLayerError.clear();
        if (!m_PreviewControllerAnimator) {
            return false;
        }
        const bool ok = m_PreviewControllerAnimator->UnlinkLayerProgram(slotName, blendSeconds);
        m_PreviewControllerAnimator->Update(0.0f);
        return ok;
    }

    std::filesystem::path AnimationStudioPanel::GetPreviewLinkedLayerPath(const std::string& slotName) const {
        auto it = m_PreviewLinkedLayerPaths.find(slotName);
        return (it != m_PreviewLinkedLayerPaths.end()) ? it->second : std::filesystem::path{};
    }

    void AnimationStudioPanel::RefreshControllerAfterUndoRedo() {
        if (!m_ActiveSubMachineId.empty() &&
            !m_ControllerDoc.GetDefinition().FindSubStateMachine(m_ActiveSubMachineId)) {
            m_ActiveSubMachineId.clear();
        }
        m_ControllerCompiledRev = 0;
        if (m_Mode == AnimationStudioMode::Controller) {
            RecompileControllerForPreview();
        }
    }

    void AnimationStudioPanel::AdvancePreviewPose(float dt) {
        if (!m_PreviewScene || !m_PreviewActor) return;
        auto& ac = m_PreviewActor.GetComponent<AnimatorComponent>();
        ac.AllowSceneEventDispatch = false;
        ac.ApplyRootMotion = false;

        if (!m_FiredClipFeedback.empty() && dt > 0.0f) {
            for (auto& fb : m_FiredClipFeedback) {
                fb.RemainingFlashSec -= dt;
            }
            m_FiredClipFeedback.erase(
                std::remove_if(m_FiredClipFeedback.begin(), m_FiredClipFeedback.end(),
                               [](const AnimationFiredFeedback& fb) { return fb.RemainingFlashSec <= 0.0f; }),
                m_FiredClipFeedback.end());
        }

        if (m_Mode == AnimationStudioMode::Clip) {
            if (m_Playing && dt > 0.0f) {
                const float prevT = m_PreviewTimeSeconds;
                const float rawNext = prevT + dt * m_PlaybackSpeed;
                const float dur = GetActiveTransportDuration();
                const bool wrapped = m_Looping && (rawNext >= dur);
                SetPreviewTimeSeconds(rawNext);
                CollectCrossedClipFeedback(prevT, m_PreviewTimeSeconds, wrapped);
            } else {
                UpdateClipPreviewPose(m_PreviewTimeSeconds);
            }
        } else if (m_Mode == AnimationStudioMode::Montage) {
            if (m_Playing && dt > 0.0f) {
                const float playRate = std::max(0.05f, m_MontageDef.PlayRate);
                SetPreviewTimeSeconds(m_PreviewTimeSeconds + dt * m_PlaybackSpeed * playRate);
            } else {
                UpdateMontagePreviewPose(m_PreviewTimeSeconds);
            }
        } else if (m_Mode == AnimationStudioMode::Controller) {
            if (m_ControllerCompiledRev != m_ControllerDoc.GetCurrentRevision()) {
                RecompileControllerForPreview();
            }
            if (m_PreviewControllerAnimator) {
                ac.AnimatorInstance = m_PreviewControllerAnimator;
                if (m_Playing && dt > 0.0f) {
                    StepControllerPreview(dt * m_PlaybackSpeed);
                } else {
                    SyncPreviewSocketProp();
                }
            }
        } else if (m_Mode == AnimationStudioMode::Rig && m_InPlacePreviewAnimator) {
            const float dur = std::max(0.001f, m_InPlacePreviewClipDef.Duration);
            if (m_Playing && dt > 0.0f) {
                const float nextT = m_PreviewTimeSeconds + dt * m_PlaybackSpeed;
                m_PreviewTimeSeconds = m_Looping ? std::fmod(nextT, dur) : std::clamp(nextT, 0.0f, dur);
            }
            ac.AnimatorInstance = m_InPlacePreviewAnimator;
            ac.AnimatorInstance->Reset();
            ac.AnimatorInstance->Update(m_PreviewTimeSeconds);
            ac.HasPresentationHistory = false;
            ++ac.ExecutedPoseEvalCount;
            SyncPreviewSocketProp();
        } else if (m_Mode == AnimationStudioMode::Rig) {
            if (ac.AnimatorInstance) {
                ac.AnimatorInstance.reset();
                ac.HasPresentationHistory = false;
                ++ac.ExecutedPoseEvalCount;
            }
            SyncPreviewSocketProp();
        }
        ApplyStudioFKBoneOverridesToActor();
        ApplyPreviewMorphWeightsToActor();
    }

    void AnimationStudioPanel::EnsurePrimaryPreviewTargets(uint32_t width, uint32_t height) {
        m_PreviewWidth = std::max(32u, width);
        m_PreviewHeight = std::max(32u, height);
        if (RHI::RHIDevice::Get().IsNativeReady()) {
            if (m_ImGuiLayer) {
                if (!m_PreviewRHIViewport) {
                    InitRHI(m_ImGuiLayer);
                } else if (m_PreviewRHIViewport->GetWidth() != m_PreviewWidth ||
                           m_PreviewRHIViewport->GetHeight() != m_PreviewHeight) {
                    m_PreviewRHIViewport->Resize(m_PreviewWidth, m_PreviewHeight);
                }
            } else {
                const auto settings = BuildStudioPreviewSettings(m_HostRenderSettings, m_HasHostRenderSettings, m_MatchSceneRenderPolicy, m_Wireframe);
                const auto authoredFog = m_PreviewScene ? ExtractVolumetricFog(*m_PreviewScene) : std::nullopt;
                const auto authoredDDGI = m_PreviewScene ? ExtractDDGIProbeGrid(*m_PreviewScene) : std::nullopt;
                ImGuiLayer::ExecuteOnActiveOwnerThread([&] {
                    ConfigureHeadlessPreviewTargets(
                        m_HeadlessPreviewTargets, m_PreviewWidth, m_PreviewHeight, settings,
                        authoredFog ? &*authoredFog : nullptr, authoredDDGI ? &*authoredDDGI : nullptr);
                });
            }
        }
    }

    PerspectiveCamera AnimationStudioPanel::BuildOrbitCamera(float aspect,
                                                                 const glm::vec3& center,
                                                                 float radius,
                                                                 float yawDeg,
                                                                 float pitchDeg,
                                                                 float zoom,
                                                                 const glm::vec3& panOffset) const {
        const float safeAspect = std::max(0.15f, aspect);
        const float tanHalfV = std::tan(glm::radians(22.5f));
        const float tanHalfH = tanHalfV * safeAspect;
        const float minTan = std::min(tanHalfV, tanHalfH * 1.35f);
        const float fitDist = std::max(radius * 2.65f, (radius / std::max(0.08f, minTan)) * 1.10f);
        const float distance = std::max(0.08f, std::max(0.6f, fitDist) * zoom);
        const float radYaw = glm::radians(yawDeg);
        const float radPitch = glm::radians(pitchDeg);
        const glm::vec3 target = center + panOffset;
        glm::vec3 eye;
        eye.x = target.x + distance * std::cos(radPitch) * std::sin(radYaw);
        eye.y = target.y + distance * std::sin(radPitch);
        eye.z = target.z + distance * std::cos(radPitch) * std::cos(radYaw);

        const float nearClip = std::clamp(distance * 0.01f, 0.002f, 0.5f);
        const float farClip = std::max(200.0f, distance * 10.0f + radius * 4.0f);
        PerspectiveCamera cam(45.0f, std::max(0.05f, aspect), nearClip, farClip);
        cam.SetViewMatrix(glm::lookAt(eye, target, glm::vec3(0.0f, 1.0f, 0.0f)), eye);
        return cam;
    }

    PerspectiveCamera AnimationStudioPanel::BuildPreviewCamera(float aspect,
                                                                   const glm::vec3& center,
                                                                   float radius) const {
        return BuildOrbitCamera(aspect, center, radius, m_CameraYaw, m_CameraPitch, m_CameraZoom, m_CameraPanOffset);
    }

    bool AnimationStudioPanel::RenderPreviewToTarget() {
        if (m_PreviewSceneDirty || !m_PreviewScene) {
            RebuildPreviewScene();
        }
        if (!m_PreviewScene) {
            m_PreviewDiagnostic = "Preview scene unavailable";
            return false;
        }

        const float dt = ImGui::GetCurrentContext() ? std::clamp(ImGui::GetIO().DeltaTime, 0.0f, 0.1f) : 0.0f;
        AdvancePreviewPose(m_Playing ? dt : 0.0f);

        const float aspect = (m_PreviewHeight > 0)
            ? (static_cast<float>(m_PreviewWidth) / static_cast<float>(m_PreviewHeight))
            : 1.0f;
        const PerspectiveCamera camera = BuildPreviewCamera(aspect, m_PreviewFocusCenter, m_PreviewFocusRadius);
        const SceneRenderSettings settings = BuildStudioPreviewSettings(
            m_HostRenderSettings, m_HasHostRenderSettings, m_MatchSceneRenderPolicy, m_Wireframe);

        EnsurePrimaryPreviewTargets(m_PreviewWidth, m_PreviewHeight);

        ViewRequest request;
        request.Kind = RenderViewKind::AssetPreview;
        request.Width = m_PreviewWidth;
        request.Height = m_PreviewHeight;
        request.Camera = camera;
        request.CameraCut = true;
        request.DeltaTime = dt > 0.0f ? dt : (1.0f / 60.0f);
        request.Settings = settings;
        request.Name = "AnimationStudioPreview";
        ComputePreviewDebugLines(request.ExtraDebugLines);

        if (RHI::RHIDevice::Get().IsNativeReady()) {
            if (m_PreviewRHIViewport && m_PreviewRHIViewport->IsValid()) {
                if (!m_PreviewRHIViewport->SetRenderOptions(settings, nullptr, nullptr, false)) {
                    m_PreviewDiagnostic = "Animation preview viewport target configuration failed";
                    return false;
                }
                request.ColorTarget = m_PreviewRHIViewport->GetColorTexture();
                request.DepthTarget = m_PreviewRHIViewport->GetDepthTexture();
                request.ViewTargets = m_PreviewRHIViewport->GetTargets();
            } else if (m_HeadlessPreviewTargets && m_HeadlessPreviewTargets->IsValid()) {
                request.ColorTarget = m_HeadlessPreviewTargets->Get(RHI::RHIViewTarget::Color);
                request.DepthTarget = m_HeadlessPreviewTargets->Get(RHI::RHIViewTarget::Depth);
                request.ViewTargets = m_HeadlessPreviewTargets;
            } else {
                m_PreviewDiagnostic = "Animation preview RHI target unavailable";
                return false;
            }
        } else {
            m_PreviewDiagnostic = "No GPU rendering context available";
            return false;
        }

        RenderWorld previewWorld;
        RenderService::ExtractViewWorld(*m_PreviewScene, request, previewWorld);

        m_LastPreviewResult = {};
        auto renderFn = [&] { m_LastPreviewResult = RenderService::Get().RenderView(std::move(previewWorld), request); };
        if (m_ImGuiLayer) {
            if (!m_ImGuiLayer->ExecuteOnOwnerThread(renderFn)) {
                m_PreviewDiagnostic = "Animation preview owner-thread marshal failed";
                return false;
            }
        } else {
            ImGuiLayer::ExecuteOnActiveOwnerThread(renderFn);
        }
        m_PreviewDiagnostic = m_LastPreviewResult.ErrorMessage;
        if (m_LastPreviewResult.Success) {
            ++m_PreviewRenderCount;
        }
        return m_LastPreviewResult.Success;
    }

    RHI::RHITexture* AnimationStudioPanel::GetPreviewColorTexture() const {
        if (m_PreviewRHIViewport && m_PreviewRHIViewport->IsValid()) {
            return m_PreviewRHIViewport->GetColorTexture();
        }
        if (m_HeadlessPreviewTargets && m_HeadlessPreviewTargets->IsValid()) {
            return m_HeadlessPreviewTargets->Get(RHI::RHIViewTarget::Color);
        }
        return nullptr;
    }

    std::vector<glm::mat4> AnimationStudioPanel::GetPreviewSkinningMatrices() const {
        if (m_PreviewScene && m_PreviewActor && m_PreviewActor.HasComponent<AnimatorComponent>()) {
            const auto& ac = m_PreviewActor.GetComponent<AnimatorComponent>();
            if (ac.AnimatorInstance) {
                return ac.AnimatorInstance->GetSkinningMatrices();
            }
        }
        return {};
    }

    bool AnimationStudioPanel::GetPreviewPose(AnimationPose& outPose) const {
        if (m_PreviewScene && m_PreviewActor && m_PreviewActor.HasComponent<AnimatorComponent>()) {
            const auto& ac = m_PreviewActor.GetComponent<AnimatorComponent>();
            if (ac.AnimatorInstance) {
                outPose = ac.AnimatorInstance->GetCurrentPose();
                return true;
            }
        }
        return false;
    }

    void AnimationStudioPanel::SetPreviewSocketTest(bool enabled,
                                                    const std::string& boneName,
                                                    const glm::vec3& localPos,
                                                    const glm::vec3& localRotEulerDeg,
                                                    const glm::vec3& localScale) {
        m_TestSocketEnabled = enabled;
        m_TestSocketBoneName = boneName;
        m_TestSocketOffset = localPos;
        m_TestSocketRotEuler = localRotEulerDeg;
        m_TestSocketScale = localScale;
        if (m_PreviewSceneDirty || !m_PreviewScene) {
            RebuildPreviewScene();
        } else {
            SyncPreviewSocketProp();
        }
    }

    bool AnimationStudioPanel::GetPreviewSocketWorldTransform(glm::mat4& outTransform) const {
        if (!m_Skeleton || m_TestSocketBoneName.empty()) return false;
        const int boneIdx = m_Skeleton->FindBoneIndex(m_TestSocketBoneName);
        if (boneIdx < 0) return false;
        const std::vector<glm::mat4> globals = GetCurrentPreviewGlobalMatrices();
        if (static_cast<size_t>(boneIdx) >= globals.size()) return false;
        const glm::mat4 worldMat = (m_PreviewScene && m_PreviewActor)
            ? m_PreviewScene->GetWorldTransform(m_PreviewActor)
            : glm::mat4(1.0f);
        const glm::mat4 rotMat = glm::mat4_cast(glm::quat(glm::radians(m_TestSocketRotEuler)));
        const glm::mat4 localOffset = glm::translate(glm::mat4(1.0f), m_TestSocketOffset) * rotMat * glm::scale(glm::mat4(1.0f), m_TestSocketScale);
        outTransform = worldMat * globals[boneIdx] * localOffset;
        return true;
    }

    bool AnimationStudioPanel::ProjectBoneToNormalized(const std::string& boneName, glm::vec2& outNormXY) const {
        if (!m_Skeleton || boneName.empty()) return false;
        const int boneIdx = m_Skeleton->FindBoneIndex(boneName);
        if (boneIdx < 0) return false;
        const std::vector<glm::mat4> globals = GetCurrentPreviewGlobalMatrices();
        if (static_cast<size_t>(boneIdx) >= globals.size()) return false;

        const glm::mat4 worldMat = (m_PreviewScene && m_PreviewActor)
            ? m_PreviewScene->GetWorldTransform(m_PreviewActor)
            : glm::mat4(1.0f);
        const glm::vec3 wPos = glm::vec3(worldMat * globals[boneIdx][3]);
        const float aspect = (m_PreviewHeight > 0)
            ? (static_cast<float>(m_PreviewWidth) / static_cast<float>(m_PreviewHeight))
            : 1.0f;
        const PerspectiveCamera cam = BuildPreviewCamera(aspect, m_PreviewFocusCenter, m_PreviewFocusRadius);
        const glm::vec4 clip = cam.GetViewProjectionMatrix() * glm::vec4(wPos, 1.0f);
        if (clip.w <= 1e-5f) return false;
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        outNormXY = glm::vec2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
        return true;
    }

    BonePickResult AnimationStudioPanel::PickPreviewBoneAtNormalized(float normX, float normY, float pickRadiusPx) const {
        BonePickResult best;
        if (!m_Skeleton || m_PreviewWidth == 0 || m_PreviewHeight == 0) return best;
        const std::vector<glm::mat4> globals = GetCurrentPreviewGlobalMatrices();
        const auto& bones = m_Skeleton->GetBones();
        if (globals.size() < bones.size()) return best;

        const glm::mat4 worldMat = (m_PreviewScene && m_PreviewActor)
            ? m_PreviewScene->GetWorldTransform(m_PreviewActor)
            : glm::mat4(1.0f);
        const float widthF = static_cast<float>(m_PreviewWidth);
        const float heightF = static_cast<float>(m_PreviewHeight);
        const float aspect = widthF / std::max(1.0f, heightF);
        const PerspectiveCamera cam = BuildPreviewCamera(aspect, m_PreviewFocusCenter, m_PreviewFocusRadius);
        const glm::mat4 vp = cam.GetViewProjectionMatrix();
        const glm::vec2 clickPx(normX * widthF, normY * heightF);

        struct ProjectedJoint {
            bool Visible = false;
            glm::vec2 ScreenPx{ 0.0f };
            float Depth = 1e9f;
        };
        std::vector<ProjectedJoint> proj(bones.size());
        for (size_t i = 0; i < bones.size(); ++i) {
            const glm::vec3 wPos = glm::vec3(worldMat * globals[i][3]);
            const glm::vec4 clip = vp * glm::vec4(wPos, 1.0f);
            if (clip.w <= 1e-5f) continue;
            const glm::vec3 ndc = glm::vec3(clip) / clip.w;
            proj[i].Visible = true;
            proj[i].ScreenPx = glm::vec2((ndc.x * 0.5f + 0.5f) * widthF, (0.5f - ndc.y * 0.5f) * heightF);
            proj[i].Depth = ndc.z;
        }

        float bestScore = pickRadiusPx + 1e3f;
        float bestDepth = 1e9f;
        auto consider = [&](int boneIdx, float distPx, float bias, float depth) {
            if (distPx > pickRadiusPx) return;
            const float score = distPx + bias;
            const bool strictlyBetter = (score + 1e-3f < bestScore);
            const bool tieBreak = (std::abs(score - bestScore) <= 1e-3f &&
                (depth + 1e-4f < bestDepth || (std::abs(depth - bestDepth) <= 1e-4f && boneIdx > best.BoneIndex)));
            if (!best.Hit || strictlyBetter || tieBreak) {
                best.Hit = true;
                best.BoneIndex = boneIdx;
                best.BoneName = bones[boneIdx].Name;
                best.ScreenDistancePx = distPx;
                bestScore = score;
                bestDepth = depth;
            }
        };

        for (size_t i = 0; i < bones.size(); ++i) {
            if (!proj[i].Visible) continue;
            // Exact joint marker test (works for root and zero-length bones without division by zero)
            const float jointDist = glm::length(clickPx - proj[i].ScreenPx);
            consider(static_cast<int>(i), jointDist, 0.0f, proj[i].Depth);

            // Parent -> child segment test (weighted slightly behind exact joint center)
            const int parentIdx = bones[i].ParentID;
            if (parentIdx >= 0 && static_cast<size_t>(parentIdx) < bones.size() && proj[parentIdx].Visible) {
                const SegmentDist2D seg = DistancePointToSegment2D(clickPx, proj[parentIdx].ScreenPx, proj[i].ScreenPx);
                const float interpDepth = glm::mix(proj[parentIdx].Depth, proj[i].Depth, seg.T);
                const int segOwner = (seg.T < 0.25f) ? parentIdx : static_cast<int>(i);
                consider(segOwner, seg.DistancePx, 0.75f, interpDepth);
            }
        }
        return best;
    }

    bool AnimationStudioPanel::PickAndSelectPreviewBoneAtNormalized(float normX, float normY, float pickRadiusPx) {
        const BonePickResult pick = PickPreviewBoneAtNormalized(normX, normY, pickRadiusPx);
        if (!pick.Hit) return false;
        m_SelectedBoneName = pick.BoneName;
        m_RevealedBoneTrack = pick.BoneName;
        m_ScrollToSelectedTrack = true;
        if (m_Mode == AnimationStudioMode::Clip) {
            m_ClipDoc.SelectChannel(pick.BoneName, AnimationChannelType::Rotation);
        }
        return true;
    }


} // namespace Kite
