#include "AnimationStudioInternal.hpp"

namespace Kite {
using namespace Kite::AnimationStudioInternal;

    void AnimationStudioPanel::SetPlaybackSpeed(float speed) {
        m_PlaybackSpeed = std::clamp(speed, 0.0f, 8.0f);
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

        if (m_Mode == AnimationStudioMode::Retarget) {
            const AnimationClipDefinition* baked = m_RetargetDoc.GetLastReadyBakedClip();
            const float tgtDur = baked ? baked->Duration : m_SourceClipDef.Duration;
            m_PreviewTimeSeconds = wrapOrClamp(timeSeconds, tgtDur);
            if (m_RetargetSyncPlayback) {
                const float srcDur = m_SourceClipRuntime ? m_SourceClipDef.Duration : tgtDur;
                m_SourcePreviewTimeSeconds = wrapOrClamp(timeSeconds, srcDur);
            }
            UpdateRetargetPreviewPoses(m_PreviewTimeSeconds, m_SourcePreviewTimeSeconds);
            return;
        }

        if (m_Mode == AnimationStudioMode::RigGraph) {
            const float rigDur = std::max(0.01f, m_RigSequence.Duration);
            m_PreviewTimeSeconds = wrapOrClamp(timeSeconds, rigDur);
            if (m_CompiledPreviewRigGraph && !m_RigSequence.Tracks.empty()) {
                m_RigSequence.SampleAtTime(m_PreviewTimeSeconds, *m_CompiledPreviewRigGraph, m_PreviewRigControlState);
                UpdateRigGraphPreviewPose();
            }
            return;
        }

        const float duration = std::max(0.001f, m_ClipDoc.GetDefinition().Duration);
        m_PreviewTimeSeconds = wrapOrClamp(timeSeconds, duration);
        if (m_Mode == AnimationStudioMode::Clip) {
            UpdateClipPreviewPose(m_PreviewTimeSeconds);
        }
    }

    void AnimationStudioPanel::SetSourcePreviewTimeSeconds(float timeSeconds) {
        const float srcDur = std::max(0.001f, m_SourceClipRuntime ? m_SourceClipDef.Duration : 1.0f);
        if (m_Looping) {
            float wrapped = std::fmod(timeSeconds, srcDur);
            if (wrapped < 0.0f) wrapped += srcDur;
            m_SourcePreviewTimeSeconds = wrapped;
        } else {
            m_SourcePreviewTimeSeconds = std::clamp(timeSeconds, 0.0f, srcDur);
        }
        if (m_Mode == AnimationStudioMode::Retarget && m_RetargetSyncPlayback) {
            const AnimationClipDefinition* baked = m_RetargetDoc.GetLastReadyBakedClip();
            const float tgtDur = std::max(0.001f, baked ? baked->Duration : srcDur);
            if (m_Looping) {
                float wrapped = std::fmod(timeSeconds, tgtDur);
                if (wrapped < 0.0f) wrapped += tgtDur;
                m_PreviewTimeSeconds = wrapped;
            } else {
                m_PreviewTimeSeconds = std::clamp(timeSeconds, 0.0f, tgtDur);
            }
        }
        if (m_Mode == AnimationStudioMode::Retarget) {
            UpdateRetargetPreviewPoses(m_PreviewTimeSeconds, m_SourcePreviewTimeSeconds);
        }
    }

    void AnimationStudioPanel::StepFrame(int deltaFrames) {
        const float fps = (m_Mode == AnimationStudioMode::Retarget)
            ? (m_SourceClipDef.FrameRate > 0.0f ? m_SourceClipDef.FrameRate
               : (m_RetargetDoc.GetDefinition().SampleRate > 0 ? static_cast<float>(m_RetargetDoc.GetDefinition().SampleRate) : 30.0f))
            : (m_ClipDoc.GetDefinition().FrameRate > 0.0f ? m_ClipDoc.GetDefinition().FrameRate : 30.0f);
        const float dt = static_cast<float>(deltaFrames) / fps;
        if (m_Mode == AnimationStudioMode::Controller) {
            m_Playing = false;
            StepControllerPreview(std::max(0.0f, dt));
        } else {
            m_Playing = false;
            SetPreviewTimeSeconds(m_PreviewTimeSeconds + dt);
        }
    }

    void AnimationStudioPanel::ResetPreviewPose() {
        m_PreviewTimeSeconds = 0.0f;
        m_SourcePreviewTimeSeconds = 0.0f;
        m_Playing = false;
        m_PreviewRecentEvents.clear();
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
        } else if (m_Mode == AnimationStudioMode::Retarget) {
            UpdateRetargetPreviewPoses(0.0f, 0.0f);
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

    void AnimationStudioPanel::SetPreviewSize(uint32_t width, uint32_t height) {
        m_PreviewWidth = std::max(32u, width);
        m_PreviewHeight = std::max(32u, height);
    }

    void AnimationStudioPanel::SetSourcePreviewSize(uint32_t width, uint32_t height) {
        m_SourcePreviewWidth = std::max(32u, width);
        m_SourcePreviewHeight = std::max(32u, height);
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

    void AnimationStudioPanel::RebuildSourcePreviewScene() {
        m_SourcePreviewActor = {};
        m_SourcePreviewScene = std::make_shared<Scene>();
        SyncPreviewLighting(*m_SourcePreviewScene);

        if (m_ShowPedestal) {
            Entity pedestal = m_SourcePreviewScene->CreateEntity("StudioSourcePedestal");
            auto& tc = pedestal.GetComponent<TransformComponent>();
            tc.Translation = glm::vec3(0.0f, -0.01f, 0.0f);
            tc.Scale = glm::vec3(6.0f, 1.0f, 6.0f);
            auto& mc = pedestal.AddComponent<MeshInstance3D>();
            mc.AssetPath = "builtin://plane";
            mc.PatternMode = 1;
            mc.TileScale = 5.0f;
            mc.Color1 = glm::vec4(0.145f, 0.148f, 0.155f, 1.0f);
            mc.Color2 = glm::vec4(0.115f, 0.118f, 0.124f, 1.0f);
            auto& mat = pedestal.AddComponent<MaterialComponent>();
            mat.AlbedoColor = mc.Color1;
            mat.Roughness = 0.92f;
            mat.Metallic = 0.0f;
            mat.EnableSpecularHighlights = false;
            mat.EnableEnvironmentReflections = false;
        }

        m_SourcePreviewActor = m_SourcePreviewScene->CreateEntity("SourceRetargetCharacter");
        auto& skm = m_SourcePreviewActor.AddComponent<SkeletalMeshComponent>();
        if (!m_SourceMeshPath.empty()) {
            std::string ref;
            if (!FileSystem::MakeAssetReference(m_SourceMeshPath, ref)) {
                ref = PathToUtf8(m_SourceMeshPath);
            }
            skm.AssetPath = ref;
        }
        if (!m_SourceSkeletonPath.empty()) {
            std::string skelRef;
            if (!FileSystem::MakeAssetReference(m_SourceSkeletonPath, skelRef)) {
                skelRef = PathToUtf8(m_SourceSkeletonPath);
            }
            skm.SkeletonPath = skelRef;
        }

        auto& ac = m_SourcePreviewActor.AddComponent<AnimatorComponent>();
        ac.Playing = false;
        ac.ApplyRootMotion = false;
        ac.AllowSceneEventDispatch = false;

        ResolveAnimationBinding(
            &skm, &ac,
            !m_SourceMeshPath.empty() ? PathToUtf8(m_SourceMeshPath) : PathToUtf8(m_SourceSkeletonPath));

        m_SourcePreviewScene->UpdateWorldTransforms();

        m_SourceFocusCenter = glm::vec3(0.0f, 0.9f, 0.0f);
        m_SourceFocusRadius = 1.6f;
        glm::vec3 bMin(0.0f), bMax(0.0f);
        if (ComputePreviewFocusBounds(skm.Mesh, m_SourceSkeleton, GetCurrentSourcePreviewGlobalMatrices(), bMin, bMax)) {
            m_SourceFocusCenter = 0.5f * (bMin + bMax);
            m_SourceFocusRadius = std::max(0.5f, glm::length(bMax - bMin) * 0.5f);
        }
        m_SourcePreviewSceneDirty = false;
    }

    std::vector<glm::mat4> AnimationStudioPanel::GetCurrentSourcePreviewGlobalMatrices() const {
        std::vector<glm::mat4> globals;
        std::shared_ptr<const Skeleton> skel = m_SourceSkeleton;
        if (m_SourcePreviewScene && m_SourcePreviewActor && m_SourcePreviewActor.HasComponent<AnimatorComponent>()) {
            const auto& ac = m_SourcePreviewActor.GetComponent<AnimatorComponent>();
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

    bool AnimationStudioPanel::GetSourcePreviewPose(AnimationPose& outPose) const {
        if (m_SourcePreviewScene && m_SourcePreviewActor && m_SourcePreviewActor.HasComponent<AnimatorComponent>()) {
            const auto& ac = m_SourcePreviewActor.GetComponent<AnimatorComponent>();
            if (ac.AnimatorInstance) {
                outPose = ac.AnimatorInstance->GetCurrentPose();
                return true;
            }
        }
        return false;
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
        if (m_Mode == AnimationStudioMode::RigGraph && m_HasRigGraphEvaluatedPose && m_Skeleton &&
            m_RigGraphEvaluatedGlobals.size() == m_Skeleton->GetBoneCount()) {
            return m_RigGraphEvaluatedGlobals;
        }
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

    void AnimationStudioPanel::UpdateRetargetPreviewPoses(float targetTimeSeconds, float sourceTimeSeconds) {
        if (m_SourceSkeleton) {
            if (!m_SourcePreviewScene || m_SourcePreviewSceneDirty) {
                RebuildSourcePreviewScene();
            }
            if (m_SourcePreviewScene && m_SourcePreviewActor && m_SourcePreviewActor.HasComponent<AnimatorComponent>()) {
                if (m_SourceClipRuntime) {
                    if (!m_SourcePreviewAnimator || m_SourcePreviewAnimator->GetSkeleton() != m_SourceSkeleton) {
                        BuildSingleClipPreviewProgramAndAnimator(
                            m_SourceClipDef, m_SourceSkeleton, m_SourceSkeletonDef, m_SourceSkeletonPath,
                            m_SourceClipRuntime, m_Looping, m_SourcePreviewProgram, m_SourcePreviewAnimator);
                    }
                    if (m_SourcePreviewAnimator) {
                        m_SourcePreviewAnimator->Reset();
                        m_SourcePreviewAnimator->Update(std::max(0.0f, sourceTimeSeconds));
                    }
                }
                auto& srcAc = m_SourcePreviewActor.GetComponent<AnimatorComponent>();
                srcAc.AllowSceneEventDispatch = false;
                srcAc.ApplyRootMotion = false;
                srcAc.HasPresentationHistory = false;
                if (m_SourcePreviewAnimator) {
                    srcAc.AnimatorInstance = m_SourcePreviewAnimator;
                } else if (srcAc.AnimatorInstance) {
                    srcAc.AnimatorInstance->Reset();
                    srcAc.AnimatorInstance->Update(0.0f);
                }
                ++srcAc.ExecutedPoseEvalCount;
            }
        }

        if (m_Skeleton) {
            if (!m_PreviewScene || m_PreviewSceneDirty) {
                RebuildPreviewScene();
            }
            if (m_PreviewScene && m_PreviewActor && m_PreviewActor.HasComponent<AnimatorComponent>()) {
                const AnimationClipDefinition* baked = m_RetargetDoc.GetLastReadyBakedClip();
                if (m_RetargetLiveRuntimePreview) {
                    if (m_RuntimeRetargetRev != m_RetargetDoc.GetCurrentRevision() || !m_RuntimeRetargetTable ||
                        !m_RetargetTargetAnimator || m_RetargetTargetAnimator->GetSkeleton() != m_Skeleton) {
                        EvaluateLiveRuntimeRetargetPreview();
                    }
                } else if (baked && (!m_RetargetBakedPreviewClip || !m_RetargetTargetAnimator ||
                                     m_RetargetTargetAnimator->GetSkeleton() != m_Skeleton)) {
                    m_RetargetBakedPreviewClip = BuildRuntimeClipFromDef(*baked, m_Skeleton);
                    BuildSingleClipPreviewProgramAndAnimator(
                        *baked, m_Skeleton, m_SkeletonDef, m_SkeletonPath,
                        m_RetargetBakedPreviewClip, m_Looping, m_RetargetTargetProgram, m_RetargetTargetAnimator);
                }
                auto& tgtAc = m_PreviewActor.GetComponent<AnimatorComponent>();
                tgtAc.AllowSceneEventDispatch = false;
                tgtAc.ApplyRootMotion = false;
                tgtAc.HasPresentationHistory = false;
                if (m_RetargetTargetAnimator) {
                    m_RetargetTargetAnimator->Reset();
                    m_RetargetTargetAnimator->Update(std::max(0.0f, targetTimeSeconds));
                    tgtAc.AnimatorInstance = m_RetargetTargetAnimator;
                } else if (tgtAc.AnimatorInstance) {
                    tgtAc.AnimatorInstance->Reset();
                    tgtAc.AnimatorInstance->Update(0.0f);
                }
                ++tgtAc.ExecutedPoseEvalCount;
                SyncPreviewSocketProp();
            }
        }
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
            m_LastValidProgram->SemanticRevision == semHash) {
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

        std::string compileDiag;
        const std::string ownerPath = !m_ControllerDoc.GetFilePath().empty()
            ? m_ControllerDoc.GetFilePath()
            : PathToUtf8(m_SkeletonPath);
        auto sm = AnimationAssetCodec::CompileStateMachineFromDefinition(def, m_Skeleton, ownerPath, &compileDiag);
        if (!sm || !sm->GetCompiledProgram()) {
            const std::string errStr = compileDiag.empty() ? "Controller compilation failed" : compileDiag;
            flagErrorStatesFromDiag(errStr);
            m_ControllerErrors.push_back(errStr);
            return; // Retain last valid CompiledControllerProgram.
        }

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

    void AnimationStudioPanel::RefreshControllerAfterUndoRedo() {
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

        if (m_Mode == AnimationStudioMode::Clip) {
            if (m_Playing && dt > 0.0f) {
                SetPreviewTimeSeconds(m_PreviewTimeSeconds + dt * m_PlaybackSpeed);
            } else {
                UpdateClipPreviewPose(m_PreviewTimeSeconds);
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
        } else if (m_Mode == AnimationStudioMode::Retarget) {
            if (m_RetargetEvaluatedRev != m_RetargetDoc.GetCurrentRevision()) {
                EvaluateRetargetPreview();
            }
            if (m_Playing && dt > 0.0f) {
                SetPreviewTimeSeconds(m_PreviewTimeSeconds + dt * m_PlaybackSpeed);
            } else {
                UpdateRetargetPreviewPoses(m_PreviewTimeSeconds, m_SourcePreviewTimeSeconds);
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

    void AnimationStudioPanel::EnsureSourcePreviewTargets(uint32_t width, uint32_t height) {
        m_SourcePreviewWidth = std::max(32u, width);
        m_SourcePreviewHeight = std::max(32u, height);
        if (RHI::RHIDevice::Get().IsNativeReady()) {
            if (m_ImGuiLayer) {
                if (!m_SourcePreviewRHIViewport) {
                    m_SourcePreviewRHIViewport = std::make_unique<RHIViewportDescriptor>();
                    RHIViewportDesc desc;
                    desc.Width = m_SourcePreviewWidth;
                    desc.Height = m_SourcePreviewHeight;
                    desc.ColorFormat = RHI::RHITextureFormat::RGBA8_UNORM;
                    desc.EnableDepth = true;
                    desc.DepthFormat = RHI::RHITextureFormat::D32_FLOAT;
                    desc.DebugName = "AnimationStudioSourcePreview";
                    m_SourcePreviewRHIViewport->Init(m_ImGuiLayer, desc);
                } else if (m_SourcePreviewRHIViewport->GetWidth() != m_SourcePreviewWidth ||
                           m_SourcePreviewRHIViewport->GetHeight() != m_SourcePreviewHeight) {
                    m_SourcePreviewRHIViewport->Resize(m_SourcePreviewWidth, m_SourcePreviewHeight);
                }
            } else {
                const auto settings = BuildStudioPreviewSettings(m_HostRenderSettings, m_HasHostRenderSettings, m_MatchSceneRenderPolicy, m_Wireframe);
                ImGuiLayer::ExecuteOnActiveOwnerThread([&] {
                    ConfigureHeadlessPreviewTargets(
                        m_SourceHeadlessPreviewTargets, m_SourcePreviewWidth, m_SourcePreviewHeight, settings, nullptr, nullptr);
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
        const float distance = std::max(0.6f, fitDist) * zoom;
        const float radYaw = glm::radians(yawDeg);
        const float radPitch = glm::radians(pitchDeg);
        const glm::vec3 target = center + panOffset;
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

    PerspectiveCamera AnimationStudioPanel::BuildPreviewCamera(float aspect,
                                                                   const glm::vec3& center,
                                                                   float radius) const {
        return BuildOrbitCamera(aspect, center, radius, m_CameraYaw, m_CameraPitch, m_CameraZoom, m_CameraPanOffset);
    }

    namespace {
        std::string ToLowerAscii(std::string_view s) {
            std::string out(s);
            std::transform(out.begin(), out.end(), out.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return out;
        }

        bool IsRootContainerBone(const std::string& nameLower) {
            return nameLower == "root" ||
                   nameLower == "armature" ||
                   nameLower.rfind("fbx_node", 0) == 0 ||
                   nameLower.rfind("skm_", 0) == 0;
        }

        bool IsVirtualOrIKBone(const std::string& nameLower) {
            return nameLower.rfind("ik_", 0) == 0 ||
                   nameLower.rfind("vb_", 0) == 0 ||
                   nameLower.find("_ik") != std::string::npos ||
                   nameLower == "interaction" ||
                   nameLower == "center_of_mass";
        }

        bool IsHelperOrTwistBone(const std::string& nameLower) {
            return nameLower.find("twist") != std::string::npos ||
                   nameLower.find("corrective") != std::string::npos ||
                   nameLower.find("helper") != std::string::npos ||
                   nameLower.find("_bicep") != std::string::npos ||
                   nameLower.find("_tricep") != std::string::npos ||
                   nameLower.find("_pec") != std::string::npos ||
                   nameLower.find("_lat") != std::string::npos ||
                   nameLower.find("_out") != std::string::npos;
        }

        enum class BoneSide : uint8_t { Center = 0, Left = 1, Right = 2 };

        BoneSide GetBoneSide(const std::string& nameLower) {
            auto endsWith = [&](std::string_view suffix) {
                return nameLower.size() >= suffix.size() &&
                       nameLower.compare(nameLower.size() - suffix.size(), suffix.size(), suffix) == 0;
            };
            if (endsWith("_l") || endsWith(".l") || endsWith("_left") ||
                nameLower.find("_l_") != std::string::npos ||
                nameLower.find(".l.") != std::string::npos ||
                nameLower.find("left") != std::string::npos) {
                return BoneSide::Left;
            }
            if (endsWith("_r") || endsWith(".r") || endsWith("_right") ||
                nameLower.find("_r_") != std::string::npos ||
                nameLower.find(".r.") != std::string::npos ||
                nameLower.find("right") != std::string::npos) {
                return BoneSide::Right;
            }
            return BoneSide::Center;
        }

        glm::vec3 GetBoneBaseColor(const std::string& nameLower, bool isSourceViewport) {
            switch (GetBoneSide(nameLower)) {
                case BoneSide::Left:  return glm::vec3(0.32f, 0.76f, 0.96f);
                case BoneSide::Right: return glm::vec3(0.96f, 0.54f, 0.38f);
                case BoneSide::Center:
                default:
                    return isSourceViewport
                        ? glm::vec3(0.94f, 0.78f, 0.52f)
                        : glm::vec3(0.84f, 0.88f, 0.93f);
            }
        }

        ImU32 ToImU32(const glm::vec3& rgb, float alpha) {
            return IM_COL32(
                static_cast<int>(std::clamp(rgb.r, 0.0f, 1.0f) * 255.0f + 0.5f),
                static_cast<int>(std::clamp(rgb.g, 0.0f, 1.0f) * 255.0f + 0.5f),
                static_cast<int>(std::clamp(rgb.b, 0.0f, 1.0f) * 255.0f + 0.5f),
                static_cast<int>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f));
        }

        struct OctahedronVerts {
            glm::vec3 V[6]; // 0=Head, 1=Tail, 2..5=Ring
            float HalfWidth = 0.0f;
            float Length = 0.0f;
        };

        bool BuildOctahedron(const glm::vec3& head,
                             const glm::vec3& tail,
                             float focusRadius,
                             bool isHelper,
                             bool highlighted,
                             OctahedronVerts& out) {
            const glm::vec3 delta = tail - head;
            const float len = glm::length(delta);
            if (!std::isfinite(len) || len <= 1e-4f) return false;
            const glm::vec3 dir = delta / len;
            const glm::vec3 refUp = (std::abs(glm::dot(dir, glm::vec3(0.0f, 1.0f, 0.0f))) > 0.92f)
                ? glm::vec3(0.0f, 0.0f, 1.0f)
                : glm::vec3(0.0f, 1.0f, 0.0f);
            const glm::vec3 right = glm::normalize(glm::cross(refUp, dir));
            const glm::vec3 up = glm::normalize(glm::cross(dir, right));

            float hw = std::clamp(len * 0.115f, focusRadius * 0.004f, focusRadius * 0.032f);
            if (isHelper) hw *= 0.55f;
            if (highlighted) hw *= 1.22f;

            const glm::vec3 ringCenter = head + dir * (len * 0.16f);
            out.V[0] = head;
            out.V[1] = tail;
            out.V[2] = ringCenter + right * hw;
            out.V[3] = ringCenter + up * hw;
            out.V[4] = ringCenter - right * hw;
            out.V[5] = ringCenter - up * hw;
            out.HalfWidth = hw;
            out.Length = len;
            return true;
        }

        // 12 edges of an octahedron (4 head->ring, 4 ring->tail, 4 ring loop)
        constexpr int kOctaEdges[12][2] = {
            {0, 2}, {0, 3}, {0, 4}, {0, 5},
            {2, 1}, {3, 1}, {4, 1}, {5, 1},
            {2, 3}, {3, 4}, {4, 5}, {5, 2}
        };

        // 8 outward-oriented faces of the octahedron (CCW when viewed from outside)
        constexpr int kOctaFaces[8][3] = {
            {0, 3, 2}, {0, 4, 3}, {0, 5, 4}, {0, 2, 5},
            {1, 2, 3}, {1, 3, 4}, {1, 4, 5}, {1, 5, 2}
        };

        void AppendOctahedronWireLines(std::vector<RenderDebugLine>& outLines,
                                       const glm::vec3& head,
                                       const glm::vec3& tail,
                                       float focusRadius,
                                       bool isHelper,
                                       bool highlighted,
                                       const glm::vec4& col) {
            OctahedronVerts oct;
            if (!BuildOctahedron(head, tail, focusRadius, isHelper, highlighted, oct)) return;
            for (const auto& e : kOctaEdges) {
                outLines.push_back({ nullptr, oct.V[e[0]], oct.V[e[1]], col });
            }
        }

        void AppendStudioFloorGrid(std::vector<RenderDebugLine>& outLines) {
            constexpr float kHalf = 2.5f;
            constexpr float kStep = 0.5f;
            constexpr float kY = 0.001f;
            const glm::vec4 majorCol(0.040f, 0.044f, 0.052f, 0.58f);
            const glm::vec4 minorCol(0.060f, 0.064f, 0.072f, 0.35f);
            const glm::vec4 axisXCol(0.550f, 0.140f, 0.130f, 0.68f);
            const glm::vec4 axisZCol(0.130f, 0.280f, 0.550f, 0.68f);

            for (int i = -5; i <= 5; ++i) {
                const float p = static_cast<float>(i) * kStep;
                const bool isAxis = (i == 0);
                const bool isMajor = ((i % 2) == 0);
                const glm::vec4 lineCol = isMajor ? majorCol : minorCol;

                // Line parallel to X (constant Z = p)
                outLines.push_back({ nullptr, glm::vec3(-kHalf, kY, p), glm::vec3(kHalf, kY, p), isAxis ? axisXCol : lineCol });
                // Line parallel to Z (constant X = p)
                outLines.push_back({ nullptr, glm::vec3(p, kY, -kHalf), glm::vec3(p, kY, kHalf), isAxis ? axisZCol : lineCol });
            }
        }

        void AppendSkeletonDebugLines(std::vector<RenderDebugLine>& outLines,
                                      const Skeleton* skel,
                                      const Scene* scene,
                                      Entity actor,
                                      const std::vector<glm::mat4>& globals,
                                      float focusRadius,
                                      bool showBones,
                                      bool showAABBs,
                                      const std::string& selectedBone,
                                      const std::string& hoveredBone,
                                      const glm::vec4& defaultColor) {
            if (!skel) return;
            const glm::mat4 worldMat = (scene && actor) ? scene->GetWorldTransform(actor) : glm::mat4(1.0f);
            const auto& bones = skel->GetBones();

            if (showBones) {
                const size_t count = std::min(bones.size(), globals.size());
                std::vector<std::string> lowerNames(count);
                std::vector<bool> isContainer(count, false);
                std::vector<bool> isVirtualIK(count, false);
                std::vector<bool> isHelper(count, false);
                std::vector<bool> hasNonHelperChild(count, false);
                std::vector<glm::vec3> positions(count, glm::vec3(0.0f));
                for (size_t i = 0; i < count; ++i) {
                    lowerNames[i] = ToLowerAscii(bones[i].Name);
                    isContainer[i] = IsRootContainerBone(lowerNames[i]);
                    isVirtualIK[i] = IsVirtualOrIKBone(lowerNames[i]);
                    isHelper[i] = IsHelperOrTwistBone(lowerNames[i]);
                    positions[i] = glm::vec3(worldMat * globals[i][3]);
                }
                for (size_t i = 0; i < count; ++i) {
                    const int p = bones[i].ParentID;
                    if (p >= 0 && static_cast<size_t>(p) < count && !isHelper[i] && !isContainer[i] && !isVirtualIK[i]) {
                        hasNonHelperChild[static_cast<size_t>(p)] = true;
                    }
                }

                const float markerRadius = std::clamp(focusRadius * 0.02f, 0.012f, 0.045f);
                for (size_t i = 0; i < count; ++i) {
                    const bool selected = (!selectedBone.empty() && bones[i].Name == selectedBone);
                    const bool hovered = (!hoveredBone.empty() && bones[i].Name == hoveredBone);
                    const glm::vec4 col = selected
                        ? glm::vec4(1.0f, 0.70f, 0.14f, 1.0f)
                        : (hovered ? glm::vec4(1.0f, 0.94f, 0.42f, 1.0f)
                                   : glm::vec4(GetBoneBaseColor(lowerNames[i], defaultColor.r > defaultColor.b), isHelper[i] ? 0.55f : 0.95f));
                    const int parentIdx = bones[i].ParentID;
                    if (parentIdx < 0 || static_cast<size_t>(parentIdx) >= count) {
                        if (!isVirtualIK[i] || selected || hovered) {
                            AppendWireCross(outLines, positions[i], markerRadius, col);
                        }
                        continue;
                    }
                    const size_t pIdx = static_cast<size_t>(parentIdx);
                    if (isContainer[i] || isVirtualIK[i] || isVirtualIK[pIdx]) continue;
                    if (isContainer[pIdx]) {
                        AppendWireCross(outLines, positions[pIdx], markerRadius, glm::vec4(0.65f, 0.72f, 0.80f, 0.7f));
                        outLines.push_back({ nullptr, positions[pIdx], positions[i], glm::vec4(0.65f, 0.72f, 0.80f, 0.6f) });
                        continue;
                    }
                    AppendOctahedronWireLines(outLines, positions[pIdx], positions[i], focusRadius,
                                              isHelper[i], selected || hovered, col);
                    if (!isHelper[i] && !hasNonHelperChild[i]) {
                        const glm::vec3 d = positions[i] - positions[pIdx];
                        const float parentLen = glm::length(d);
                        if (parentLen > 1e-4f) {
                            const float tipLen = std::clamp(parentLen * 0.40f, focusRadius * 0.02f, focusRadius * 0.085f);
                            const glm::vec3 tip = positions[i] + (d / parentLen) * tipLen;
                            AppendOctahedronWireLines(outLines, positions[i], tip, focusRadius,
                                                      false, selected || hovered, col);
                        }
                    }
                }
            }
            if (showAABBs && scene && actor && actor.HasComponent<SkeletalMeshComponent>()) {
                const auto& skm = actor.GetComponent<SkeletalMeshComponent>();
                if (skm.Mesh) {
                    const auto bounds = skm.Mesh->GetJointBounds();
                    for (size_t i = 0; i < bounds.size() && i < globals.size() && i < bones.size(); ++i) {
                        if (!bounds[i].Valid) continue;
                        const bool selected = (!selectedBone.empty() && bones[i].Name == selectedBone);
                        const glm::vec4 col = selected ? glm::vec4(1.0f, 0.55f, 0.15f, 1.0f) : glm::vec4(0.45f, 0.70f, 0.35f, 0.7f);
                        AppendWireAABB(outLines, worldMat * globals[i], bounds[i].Min, bounds[i].Max, col);
                    }
                }
            }
        }
    }

    void AnimationStudioPanel::RenderViewportBoneOverlay(ImDrawList* drawList,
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
                                                         bool isSourceViewport) const {
        if (!drawList || !skel) return;
        const float imgW = imgMax.x - imgMin.x;
        const float imgH = imgMax.y - imgMin.y;
        if (imgW <= 1.0f || imgH <= 1.0f) return;

        const auto& bones = skel->GetBones();
        const size_t count = std::min(bones.size(), globals.size());
        if (count == 0) return;

        const glm::mat4 worldMat = (scene && actor) ? scene->GetWorldTransform(actor) : glm::mat4(1.0f);
        const glm::mat4 vp = camera.GetViewProjectionMatrix();
        const glm::vec3 camPos = camera.GetPosition();
        const glm::mat4 invView = glm::inverse(camera.GetViewMatrix());
        const glm::vec3 camRight = glm::normalize(glm::vec3(invView[0]));
        const glm::vec3 camUp = glm::normalize(glm::vec3(invView[1]));

        auto projectPoint = [&](const glm::vec3& wPos, ImVec2& outScreen, float& outDistSq) -> bool {
            const glm::vec4 clip = vp * glm::vec4(wPos, 1.0f);
            if (!std::isfinite(clip.w) || clip.w <= 1e-5f) return false;
            const glm::vec3 ndc = glm::vec3(clip) / clip.w;
            if (!std::isfinite(ndc.x) || !std::isfinite(ndc.y)) return false;
            outScreen = ImVec2(
                imgMin.x + (ndc.x * 0.5f + 0.5f) * imgW,
                imgMin.y + (0.5f - ndc.y * 0.5f) * imgH);
            const glm::vec3 diff = wPos - camPos;
            outDistSq = glm::dot(diff, diff);
            return true;
        };

        std::vector<std::string> lowerNames(count);
        std::vector<bool> isContainer(count, false);
        std::vector<bool> isVirtualIK(count, false);
        std::vector<bool> isHelper(count, false);
        std::vector<bool> hasNonHelperChild(count, false);
        std::vector<glm::vec3> positions(count, glm::vec3(0.0f));
        std::vector<ImVec2> screenPos(count, ImVec2(0.0f, 0.0f));
        std::vector<float> distSq(count, 0.0f);
        std::vector<bool> visible(count, false);

        for (size_t i = 0; i < count; ++i) {
            lowerNames[i] = ToLowerAscii(bones[i].Name);
            isContainer[i] = IsRootContainerBone(lowerNames[i]);
            isVirtualIK[i] = IsVirtualOrIKBone(lowerNames[i]);
            isHelper[i] = IsHelperOrTwistBone(lowerNames[i]);
            positions[i] = glm::vec3(worldMat * globals[i][3]);
            visible[i] = projectPoint(positions[i], screenPos[i], distSq[i]);
        }
        for (size_t i = 0; i < count; ++i) {
            const int p = bones[i].ParentID;
            if (p >= 0 && static_cast<size_t>(p) < count && !isHelper[i] && !isContainer[i] && !isVirtualIK[i]) {
                hasNonHelperChild[static_cast<size_t>(p)] = true;
            }
        }

        struct BoneSegment {
            glm::vec3 Head{ 0.0f };
            glm::vec3 Tail{ 0.0f };
            size_t OwnerIdx = 0;
            bool IsHelper = false;
            bool Selected = false;
            bool Hovered = false;
            glm::vec3 Color{ 0.84f, 0.88f, 0.93f };
            float MidDistSq = 0.0f;
            bool IsRootAnchor = false;
        };

        std::vector<BoneSegment> segments;
        segments.reserve(count + 16);

        for (size_t i = 0; i < count; ++i) {
            const int parentIdx = bones[i].ParentID;
            if (parentIdx < 0 || static_cast<size_t>(parentIdx) >= count) continue;
            const size_t pIdx = static_cast<size_t>(parentIdx);
            if (isContainer[i] || isVirtualIK[i] || isVirtualIK[pIdx]) continue;

            const bool selected = (!selectedBone.empty() && bones[i].Name == selectedBone);
            const bool hovered = (!hoveredBone.empty() && bones[i].Name == hoveredBone);
            const glm::vec3 baseCol = selected
                ? glm::vec3(1.0f, 0.70f, 0.14f)
                : (hovered ? glm::vec3(1.0f, 0.94f, 0.42f) : GetBoneBaseColor(lowerNames[i], isSourceViewport));

            if (isContainer[pIdx]) {
                BoneSegment seg;
                seg.Head = positions[pIdx];
                seg.Tail = positions[i];
                seg.OwnerIdx = i;
                seg.IsHelper = true;
                seg.Selected = selected;
                seg.Hovered = hovered;
                seg.Color = baseCol;
                const glm::vec3 mid = 0.5f * (seg.Head + seg.Tail);
                seg.MidDistSq = glm::dot(mid - camPos, mid - camPos);
                seg.IsRootAnchor = true;
                segments.push_back(seg);
                continue;
            }

            {
                BoneSegment seg;
                seg.Head = positions[pIdx];
                seg.Tail = positions[i];
                seg.OwnerIdx = i;
                seg.IsHelper = isHelper[i];
                seg.Selected = selected;
                seg.Hovered = hovered;
                seg.Color = baseCol;
                const glm::vec3 mid = 0.5f * (seg.Head + seg.Tail);
                seg.MidDistSq = glm::dot(mid - camPos, mid - camPos);
                segments.push_back(seg);
            }

            // Synthesize a short Blender-style tip bone for anatomical leaf joints (e.g. head, ball_l/r, fingers)
            if (!isHelper[i] && !hasNonHelperChild[i]) {
                const glm::vec3 d = positions[i] - positions[pIdx];
                const float parentLen = glm::length(d);
                if (parentLen > 1e-4f) {
                    const float tipLen = std::clamp(parentLen * 0.40f, focusRadius * 0.02f, focusRadius * 0.085f);
                    BoneSegment tipSeg;
                    tipSeg.Head = positions[i];
                    tipSeg.Tail = positions[i] + (d / parentLen) * tipLen;
                    tipSeg.OwnerIdx = i;
                    tipSeg.IsHelper = false;
                    tipSeg.Selected = selected;
                    tipSeg.Hovered = hovered;
                    tipSeg.Color = baseCol;
                    const glm::vec3 mid = 0.5f * (tipSeg.Head + tipSeg.Tail);
                    tipSeg.MidDistSq = glm::dot(mid - camPos, mid - camPos);
                    segments.push_back(tipSeg);
                }
            }
        }

        // Depth-sort back-to-front (largest distance first)
        std::sort(segments.begin(), segments.end(), [](const BoneSegment& a, const BoneSegment& b) {
            if (a.Selected != b.Selected) return !a.Selected; // draw selected last (on top)
            if (a.Hovered != b.Hovered) return !a.Hovered;
            return a.MidDistSq > b.MidDistSq;
        });

        drawList->PushClipRect(imgMin, imgMax, true);

        const ImU32 darkOutline = IM_COL32(12, 16, 22, 230);
        const ImU32 softOutline = IM_COL32(12, 16, 22, 125);
        const ImU32 selectedBorder = IM_COL32(255, 226, 128, 245);
        const ImU32 hoveredBorder = IM_COL32(255, 250, 210, 245);

        // Draw subtle dashed root anchor lines + floor diamond
        for (const auto& seg : segments) {
            if (!seg.IsRootAnchor) continue;
            ImVec2 s0, s1;
            float d0 = 0.0f, d1 = 0.0f;
            if (!projectPoint(seg.Head, s0, d0) || !projectPoint(seg.Tail, s1, d1)) continue;

            // Floor diamond at root joint
            const float r = 5.5f;
            const ImVec2 diamond[4] = {
                ImVec2(s0.x, s0.y - r),
                ImVec2(s0.x + r, s0.y),
                ImVec2(s0.x, s0.y + r),
                ImVec2(s0.x - r, s0.y)
            };
            drawList->AddPolyline(diamond, 4, IM_COL32(18, 22, 28, 190), ImDrawFlags_Closed, 2.4f);
            drawList->AddPolyline(diamond, 4, IM_COL32(170, 195, 220, 190), ImDrawFlags_Closed, 1.2f);

            // Dashed translucent anchor line from root to pelvis
            const float dx = s1.x - s0.x;
            const float dy = s1.y - s0.y;
            const float pxLen = std::sqrt(dx * dx + dy * dy);
            if (pxLen > 2.0f) {
                const int steps = std::clamp(static_cast<int>(pxLen / 10.0f), 2, 24);
                const ImU32 anchorCol = IM_COL32(170, 195, 220, seg.Selected ? 210 : 110);
                for (int k = 0; k < steps; k += 2) {
                    const float t0 = static_cast<float>(k) / static_cast<float>(steps);
                    const float t1 = std::min(1.0f, static_cast<float>(k + 1) / static_cast<float>(steps));
                    drawList->AddLine(
                        ImVec2(s0.x + dx * t0, s0.y + dy * t0),
                        ImVec2(s0.x + dx * t1, s0.y + dy * t1),
                        anchorCol, 1.2f);
                }
            }
        }

        if (m_BoneDisplayStyle == AnimationBoneDisplayStyle::Octahedral) {
            for (const auto& seg : segments) {
                if (seg.IsRootAnchor) continue;
                OctahedronVerts oct;
                if (!BuildOctahedron(seg.Head, seg.Tail, focusRadius, seg.IsHelper, seg.Selected || seg.Hovered, oct)) {
                    continue;
                }
                ImVec2 sp[6];
                float sd[6];
                bool allOk = true;
                for (int v = 0; v < 6; ++v) {
                    if (!projectPoint(oct.V[v], sp[v], sd[v])) {
                        allOk = false;
                        break;
                    }
                }
                if (!allOk) continue;

                const float fillAlpha = seg.Selected ? 0.86f : (seg.Hovered ? 0.78f : (seg.IsHelper ? 0.26f : 0.62f));
                const ImU32 edgeCol = seg.Selected ? selectedBorder
                                    : (seg.Hovered ? hoveredBorder : (seg.IsHelper ? softOutline : darkOutline));
                const float edgeThickness = (seg.Selected || seg.Hovered) ? 2.0f : (seg.IsHelper ? 1.0f : 1.35f);

                struct FaceDraw {
                    int Indices[3];
                    float DistSq;
                    ImU32 Fill;
                };
                FaceDraw faces[8];
                int faceCount = 0;
                for (int f = 0; f < 8; ++f) {
                    const glm::vec3& a = oct.V[kOctaFaces[f][0]];
                    const glm::vec3& b = oct.V[kOctaFaces[f][1]];
                    const glm::vec3& c = oct.V[kOctaFaces[f][2]];
                    const glm::vec3 centroid = (a + b + c) * (1.0f / 3.0f);
                    const glm::vec3 toCam = camPos - centroid;
                    const float dSq = glm::dot(toCam, toCam);
                    if (dSq <= 1e-8f) continue;
                    glm::vec3 n = glm::cross(b - a, c - a);
                    const float nLen = glm::length(n);
                    if (nLen <= 1e-8f) continue;
                    n /= nLen;
                    const glm::vec3 viewDir = toCam * (1.0f / std::sqrt(dSq));
                    if (glm::dot(n, viewDir) <= 0.0f) continue;

                    const glm::vec3 lightDir = glm::normalize(camRight * 0.35f + camUp * 0.55f + viewDir * 0.75f);
                    const float shade = 0.52f + 0.48f * std::clamp(glm::dot(n, lightDir), 0.0f, 1.0f);
                    faces[faceCount++] = {
                        { kOctaFaces[f][0], kOctaFaces[f][1], kOctaFaces[f][2] },
                        dSq,
                        ToImU32(seg.Color * shade, fillAlpha)
                    };
                }
                std::sort(faces, faces + faceCount, [](const FaceDraw& a, const FaceDraw& b) {
                    return a.DistSq > b.DistSq;
                });
                for (int f = 0; f < faceCount; ++f) {
                    drawList->AddTriangleFilled(
                        sp[faces[f].Indices[0]],
                        sp[faces[f].Indices[1]],
                        sp[faces[f].Indices[2]],
                        faces[f].Fill);
                }
                for (const auto& e : kOctaEdges) {
                    drawList->AddLine(sp[e[0]], sp[e[1]], edgeCol, edgeThickness);
                }
            }
        } else if (m_BoneDisplayStyle == AnimationBoneDisplayStyle::Stick) {
            for (const auto& seg : segments) {
                if (seg.IsRootAnchor) continue;
                ImVec2 s0, s1;
                float d0 = 0.0f, d1 = 0.0f;
                if (!projectPoint(seg.Head, s0, d0) || !projectPoint(seg.Tail, s1, d1)) continue;
                const float outerW = seg.Selected ? 5.5f : (seg.Hovered ? 5.0f : (seg.IsHelper ? 2.6f : 4.0f));
                const float innerW = seg.Selected ? 3.2f : (seg.Hovered ? 2.8f : (seg.IsHelper ? 1.2f : 2.1f));
                const float alpha = seg.Selected ? 1.0f : (seg.Hovered ? 0.96f : (seg.IsHelper ? 0.45f : 0.92f));
                drawList->AddLine(s0, s1, seg.IsHelper ? softOutline : darkOutline, outerW);
                drawList->AddLine(s0, s1, ToImU32(seg.Color, alpha), innerW);
            }
        } else { // Wire
            for (const auto& seg : segments) {
                if (seg.IsRootAnchor) continue;
                OctahedronVerts oct;
                if (!BuildOctahedron(seg.Head, seg.Tail, focusRadius, seg.IsHelper, seg.Selected || seg.Hovered, oct)) {
                    continue;
                }
                ImVec2 sp[6];
                float sd[6];
                bool allOk = true;
                for (int v = 0; v < 6; ++v) {
                    if (!projectPoint(oct.V[v], sp[v], sd[v])) {
                        allOk = false;
                        break;
                    }
                }
                if (!allOk) continue;
                const float alpha = seg.Selected ? 1.0f : (seg.Hovered ? 0.95f : (seg.IsHelper ? 0.40f : 0.85f));
                const float outerW = (seg.Selected || seg.Hovered) ? 2.8f : (seg.IsHelper ? 1.6f : 2.2f);
                const float innerW = (seg.Selected || seg.Hovered) ? 1.6f : (seg.IsHelper ? 0.9f : 1.25f);
                const ImU32 innerCol = ToImU32(seg.Color, alpha);
                for (const auto& e : kOctaEdges) {
                    drawList->AddLine(sp[e[0]], sp[e[1]], seg.IsHelper ? softOutline : darkOutline, outerW);
                    drawList->AddLine(sp[e[0]], sp[e[1]], innerCol, innerW);
                }
            }
        }

        // Depth-sorted joint spheres (drawn on top of bone bodies)
        struct JointDraw {
            size_t Index;
            float DistSq;
            bool Selected;
            bool Hovered;
            bool IsHelper;
        };
        std::vector<JointDraw> joints;
        joints.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            if (!visible[i] || isContainer[i]) continue;
            const bool selected = (!selectedBone.empty() && bones[i].Name == selectedBone);
            const bool hovered = (!hoveredBone.empty() && bones[i].Name == hoveredBone);
            if (isVirtualIK[i] && !selected && !hovered) continue;
            joints.push_back({
                i,
                distSq[i],
                selected,
                hovered,
                isHelper[i]
            });
        }
        std::sort(joints.begin(), joints.end(), [](const JointDraw& a, const JointDraw& b) {
            if (a.Selected != b.Selected) return !a.Selected;
            if (a.Hovered != b.Hovered) return !a.Hovered;
            return a.DistSq > b.DistSq;
        });

        for (const auto& j : joints) {
            const float dist = std::sqrt(std::max(j.DistSq, 1e-4f));
            const float approxPx = (focusRadius * 0.018f / dist) * (imgH * 0.9f);
            float radius = std::clamp(approxPx, 2.5f, 6.0f);
            if (j.IsHelper) radius *= 0.72f;
            if (j.Selected) radius = std::max(radius * 1.35f, 4.5f);
            else if (j.Hovered) radius = std::max(radius * 1.25f, 4.0f);

            const glm::vec3 baseCol = j.Selected
                ? glm::vec3(1.0f, 0.70f, 0.14f)
                : (j.Hovered ? glm::vec3(1.0f, 0.94f, 0.42f) : GetBoneBaseColor(lowerNames[j.Index], isSourceViewport));
            const float alpha = j.Selected ? 1.0f : (j.Hovered ? 0.96f : (j.IsHelper ? 0.48f : 0.90f));
            const ImVec2 c = screenPos[j.Index];

            if (m_BoneDisplayStyle == AnimationBoneDisplayStyle::Wire) {
                drawList->AddCircle(c, radius, darkOutline, 12, 2.4f);
                drawList->AddCircle(c, radius, ToImU32(baseCol, alpha), 12, 1.3f);
            } else {
                drawList->AddCircleFilled(c, radius, ToImU32(baseCol * 0.92f, alpha), 12);
                drawList->AddCircle(c, radius, j.Selected ? selectedBorder : (j.Hovered ? hoveredBorder : darkOutline), 12,
                                    (j.Selected || j.Hovered) ? 1.8f : 1.15f);
                if (!j.IsHelper && radius >= 2.8f) {
                    drawList->AddCircleFilled(
                        ImVec2(c.x - radius * 0.30f, c.y - radius * 0.30f),
                        std::max(1.0f, radius * 0.28f),
                        IM_COL32(255, 255, 255, 190), 8);
                }
            }
        }

        // Floating bone name pills for hovered & selected bones
        auto drawBonePill = [&](const std::string& name, bool isSelected) {
            if (name.empty()) return;
            const int idx = skel->FindBoneIndex(name);
            if (idx < 0 || static_cast<size_t>(idx) >= count || !visible[static_cast<size_t>(idx)]) return;
            const ImVec2 anchor = screenPos[static_cast<size_t>(idx)];
            const ImVec2 textSize = ImGui::CalcTextSize(name.c_str());
            const float padX = 6.0f;
            const float padY = 3.0f;
            ImVec2 boxMin(anchor.x + 11.0f, anchor.y - textSize.y * 0.5f - padY);
            ImVec2 boxMax(boxMin.x + textSize.x + padX * 2.0f, boxMin.y + textSize.y + padY * 2.0f);
            if (boxMax.x > imgMax.x - 4.0f) {
                const float w = boxMax.x - boxMin.x;
                boxMin.x = anchor.x - 11.0f - w;
                boxMax.x = boxMin.x + w;
            }
            boxMin.y = std::clamp(boxMin.y, imgMin.y + 4.0f, imgMax.y - (textSize.y + padY * 2.0f) - 4.0f);
            boxMax.y = boxMin.y + textSize.y + padY * 2.0f;

            drawList->AddRectFilled(boxMin, boxMax, IM_COL32(14, 18, 24, 220), 4.0f);
            drawList->AddRect(boxMin, boxMax,
                              isSelected ? IM_COL32(255, 190, 56, 235) : IM_COL32(255, 240, 130, 215),
                              4.0f, 0, 1.2f);
            drawList->AddText(ImVec2(boxMin.x + padX, boxMin.y + padY),
                              isSelected ? IM_COL32(255, 220, 120, 255) : IM_COL32(255, 248, 200, 255),
                              name.c_str());
        };

        if (!hoveredBone.empty() && hoveredBone != selectedBone) {
            drawBonePill(hoveredBone, false);
        }
        if (!selectedBone.empty()) {
            drawBonePill(selectedBone, true);
        }

        drawList->PopClipRect();
    }

    void AnimationStudioPanel::ComputePreviewDebugLines(std::vector<RenderDebugLine>& outLines) const {
        if (m_ShowPedestal) {
            AppendStudioFloorGrid(outLines);
        }
        if (!m_Skeleton) return;
        const std::vector<glm::mat4> globals = GetCurrentPreviewGlobalMatrices();
        const bool emit3DBones = (m_ShowBones && m_ImGuiLayer == nullptr);
        AppendSkeletonDebugLines(
            outLines, m_Skeleton.get(), m_PreviewScene.get(), m_PreviewActor, globals,
            m_PreviewFocusRadius, emit3DBones, m_ShowInfluenceAABBs,
            m_SelectedBoneName, m_HoveredBoneName, glm::vec4(0.25f, 0.85f, 0.95f, 1.0f));

        if (m_TestSocketEnabled) {
            glm::mat4 socketWorld(1.0f);
            if (GetPreviewSocketWorldTransform(socketWorld)) {
                AppendWireTriad(outLines, socketWorld, std::clamp(m_PreviewFocusRadius * 0.12f, 0.08f, 0.25f));
            }
        }
        AppendPreviewIKAndSpringGizmos(outLines);
    }

    void AnimationStudioPanel::ComputeSourcePreviewDebugLines(std::vector<RenderDebugLine>& outLines) const {
        if (m_ShowPedestal) {
            AppendStudioFloorGrid(outLines);
        }
        if (!m_SourceSkeleton) return;
        const std::vector<glm::mat4> globals = GetCurrentSourcePreviewGlobalMatrices();
        const bool emit3DBones = (m_ShowBones && m_ImGuiLayer == nullptr);
        AppendSkeletonDebugLines(
            outLines, m_SourceSkeleton.get(), m_SourcePreviewScene.get(), m_SourcePreviewActor, globals,
            m_SourceFocusRadius, emit3DBones, m_ShowInfluenceAABBs,
            {}, {}, glm::vec4(0.95f, 0.65f, 0.25f, 1.0f));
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

    bool AnimationStudioPanel::RenderSourcePreviewToTarget() {
        if (m_Mode != AnimationStudioMode::Retarget) {
            return false;
        }
        if (m_SourcePreviewSceneDirty || !m_SourcePreviewScene) {
            RebuildSourcePreviewScene();
        }
        if (!m_SourcePreviewScene) {
            m_LastSourcePreviewResult = {};
            m_LastSourcePreviewResult.ErrorMessage = "Source preview scene unavailable";
            return false;
        }

        UpdateRetargetPreviewPoses(m_PreviewTimeSeconds, m_SourcePreviewTimeSeconds);

        EnsureSourcePreviewTargets(m_SourcePreviewWidth, m_SourcePreviewHeight);
        const float aspect = static_cast<float>(m_SourcePreviewWidth) / static_cast<float>(std::max(1u, m_SourcePreviewHeight));
        const SceneRenderSettings settings = BuildStudioPreviewSettings(
            m_HostRenderSettings, m_HasHostRenderSettings, m_MatchSceneRenderPolicy, m_Wireframe);

        ViewRequest request;
        request.Kind = RenderViewKind::AssetPreview;
        request.Width = m_SourcePreviewWidth;
        request.Height = m_SourcePreviewHeight;
        request.Camera = m_RetargetSyncCamera
            ? BuildOrbitCamera(aspect, m_SourceFocusCenter, m_SourceFocusRadius, m_CameraYaw, m_CameraPitch, m_CameraZoom, m_CameraPanOffset)
            : BuildOrbitCamera(aspect, m_SourceFocusCenter, m_SourceFocusRadius, m_SourceCameraYaw, m_SourceCameraPitch, m_SourceCameraZoom, m_SourceCameraPanOffset);
        request.CameraCut = true;
        request.DeltaTime = 1.0f / 60.0f;
        request.Settings = settings;
        request.Name = "AnimationStudioSourcePreview";
        ComputeSourcePreviewDebugLines(request.ExtraDebugLines);

        if (RHI::RHIDevice::Get().IsNativeReady()) {
            if (m_SourcePreviewRHIViewport && m_SourcePreviewRHIViewport->IsValid()) {
                if (!m_SourcePreviewRHIViewport->SetRenderOptions(settings, nullptr, nullptr, false)) return false;
                request.ColorTarget = m_SourcePreviewRHIViewport->GetColorTexture();
                request.DepthTarget = m_SourcePreviewRHIViewport->GetDepthTexture();
                request.ViewTargets = m_SourcePreviewRHIViewport->GetTargets();
            } else if (m_SourceHeadlessPreviewTargets && m_SourceHeadlessPreviewTargets->IsValid()) {
                request.ColorTarget = m_SourceHeadlessPreviewTargets->Get(RHI::RHIViewTarget::Color);
                request.DepthTarget = m_SourceHeadlessPreviewTargets->Get(RHI::RHIViewTarget::Depth);
                request.ViewTargets = m_SourceHeadlessPreviewTargets;
            } else {
                return false;
            }
        } else {
            return false;
        }

        RenderWorld sourcePreviewWorld;
        RenderService::ExtractViewWorld(*m_SourcePreviewScene, request, sourcePreviewWorld);

        m_LastSourcePreviewResult = {};
        auto renderSourceFn = [&] { m_LastSourcePreviewResult = RenderService::Get().RenderView(std::move(sourcePreviewWorld), request); };
        if (m_ImGuiLayer) {
            if (!m_ImGuiLayer->ExecuteOnOwnerThread(renderSourceFn)) return false;
        } else {
            ImGuiLayer::ExecuteOnActiveOwnerThread(renderSourceFn);
        }
        if (m_LastSourcePreviewResult.Success) {
            ++m_SourcePreviewRenderCount;
        }
        return m_LastSourcePreviewResult.Success;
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

    bool AnimationStudioPanel::UpdateRigGraphPreviewPose() {
        if (!m_Skeleton || m_Skeleton->GetBoneCount() == 0) {
            m_HasRigGraphEvaluatedPose = false;
            return false;
        }
        m_RigGraphEvaluatedPose.Transforms.resize(m_Skeleton->GetBoneCount());
        m_RigGraphEvaluatedPose.InitFromSkeletonBindPose(*m_Skeleton);

        if (m_CompiledPreviewRigGraph) {
            if (m_PreviewRigControlState.Values.size() != m_CompiledPreviewRigGraph->Controls.size()) {
                m_PreviewRigControlState.InitializeFromProgram(*m_CompiledPreviewRigGraph);
            }
            RigGraphExecutionContext rgCtx;
            rgCtx.FixedDt = 1.0f / 60.0f;
            rgCtx.ControlState = &m_PreviewRigControlState;
            rgCtx.ReadOnlyControlState = &m_PreviewRigControlState;
            RigGraphVM::Execute(*m_CompiledPreviewRigGraph, *m_Skeleton, m_RigGraphEvaluatedPose,
                                m_PreviewRigGraphScratch, rgCtx, &m_RigGraphCompileError);
        }

        m_RigGraphEvaluatedPose.ComputeGlobalMatrices(*m_Skeleton, m_RigGraphEvaluatedGlobals);
        m_HasRigGraphEvaluatedPose = true;

        if (m_PreviewScene && m_PreviewActor && m_PreviewActor.HasComponent<AnimatorComponent>()) {
            auto& ac = m_PreviewActor.GetComponent<AnimatorComponent>();
            if (ac.AnimatorInstance) {
                const AnimationPose& evaluated = m_RigGraphEvaluatedPose;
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
        SyncPreviewSocketProp();
        return true;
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
