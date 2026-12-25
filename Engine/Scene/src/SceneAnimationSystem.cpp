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

#include <Kite/SceneAnimationSystem.hpp>
#include "SceneAnimationInternal.hpp"
#include <Kite/SceneVFXSystem.hpp>
#include <Kite/SkeletalMeshLOD.hpp>
#include <Kite/SceneData.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneSignificance.hpp>
#include <Kite/Entity.hpp>
#include <Kite/Components.hpp>
#include <Kite/PhysicsComponents.hpp>
#include <Kite/AnimationComponents.hpp>
#include <Kite/VFXComponents.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/PhysicsJoltInterop.hpp>
#include <Kite/ScenePhysicsQueries.hpp>
#include <Kite/SceneRagdollBridge.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/MotionWarping.hpp>
#include <Kite/AnimationIK.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Kite {
namespace {

    using SceneAnimationDetail::IsFiniteVec3;
    using SceneAnimationDetail::IsFiniteMatrix;
    using SceneAnimationDetail::DecomposeTRS;
    using SceneAnimationDetail::InterpolateMatrixTRS;
    using SceneAnimationDetail::StripMatrixScale;
    using SceneAnimationDetail::ResolveSocketTargetEntityConst;


    std::atomic<bool> s_ForceSerialFootIKForTests{ false };

    struct FootIKWorkItem {
        FootIKComponent* IK = nullptr;
        AnimatorComponent* AC = nullptr;
        glm::mat4 EntityWorld{ 1.0f };
        std::vector<PhysicsBodyHandle> IgnoredBodies;
        bool Applied = false;
        std::string Diag;
    };


    std::vector<PoseEvalScratch>& WorkerScratchStorage() {
        static std::vector<PoseEvalScratch> s_WorkerScratches;
        return s_WorkerScratches;
    }

    std::vector<PoseEvalScratch>& AcquireWorkerScratches(uint32_t& outThreadCount) {
        auto& scratches = WorkerScratchStorage();
        const uint32_t totalThreads = JobSystem::IsInitialized()
            ? std::max<uint32_t>(1u, JobSystem::GetSchedulerThreadCapacity())
            : 1u;
        if (scratches.size() < totalThreads) {
            scratches.resize(totalThreads);
        }
        outThreadCount = totalThreads;
        return scratches;
    }

    template<typename Func>
    void RunParallelOrSerialActors(uint32_t count, Func&& func) {
        if (count == 0) return;
        uint32_t threadCount = 1;
        auto& scratches = AcquireWorkerScratches(threadCount);
        if (count > 1 && JobSystem::IsInitialized() && JobSystem::IsValidSchedulerContext() && threadCount > 1) {
            JobSystem::ParallelFor(count, [&](uint32_t index, uint32_t threadNum) {
                const uint32_t slot = (threadNum < scratches.size()) ? threadNum : 0u;
                func(index, scratches[slot]);
            }, 1);
        } else {
            for (uint32_t i = 0; i < count; ++i) {
                func(i, scratches[0]);
            }
        }
    }

} // namespace

    void SceneAnimationSystem::PreparePrePhysicsTargetPoses(SceneData& scene, Timestep fixedDt) {
        auto& registry = scene.GetRegistry();
        const bool isRuntime = scene.IsRuntimeSimulationActive();
        const float dt = fixedDt.GetSeconds();

        thread_local std::vector<entt::entity> optedIn;
        optedIn.clear();
        for (auto entityID : registry.view<AnimatorComponent>()) {
            auto& ac = registry.get<AnimatorComponent>(entityID);
            ac.PrePhysicsPoseEvaluated = false;
            if (!ac.RequiresPrePhysicsPose) continue;
            if (!IsEntityActive(registry, entityID, isRuntime)) continue;
            if (dt <= 1e-6f || !ac.Playing || !ac.AnimatorInstance) continue;
            optedIn.push_back(entityID);
        }
        if (optedIn.empty()) return;

        std::sort(optedIn.begin(), optedIn.end(), [](entt::entity a, entt::entity b) {
            return static_cast<uint32_t>(a) < static_cast<uint32_t>(b);
        });

        const Scene* runtimeScene = scene.GetRuntimeScene();
        const uint64_t tickIndex = runtimeScene ? runtimeScene->GetFixedTickIndex() : 0;

        const entt::entity* optedInData = optedIn.data();
        RunParallelOrSerialActors(static_cast<uint32_t>(optedIn.size()), [&, optedInData](uint32_t idx, PoseEvalScratch& scratch) {
            const entt::entity e = optedInData[idx];
            auto& ac = registry.get<AnimatorComponent>(e);
            if (ac.AnimatorInstance->GetCompiledProgram() != nullptr) {
                ac.AnimatorInstance->UpdateAndPrune(0.0f, scratch, ac.CurrentLOD);
                ac.AnimatorInstance->ExecuteActiveOps(scratch, ac.ActiveBoneCount);
            } else {
                ac.AnimatorInstance->Update(0.0f);
            }
            ac.PrePhysicsPoseEvaluated = true;
            ac.PrePhysicsTickIndex = tickIndex;
        });
    }


    void SceneAnimationSystem::ExecuteAnimationVFXPhase(SceneData& scene, Timestep fixedDt, PhysicsScene* physicsScene) {
        auto& registry = scene.GetRegistry();
        const bool isRuntime = scene.IsRuntimeSimulationActive();
        const float dt = fixedDt.GetSeconds();
        const bool liveStep = dt > 1e-6f;
        Scene* runtimeScene = scene.GetRuntimeScene();
        const auto* activeTick = runtimeScene ? runtimeScene->GetActiveFixedTickContext() : nullptr;
        const uint64_t tickIndex = activeTick ? activeTick->TickIndex :
            (runtimeScene ? runtimeScene->GetLastCommittedTickId() : 0);

        // 0. Clear per-tick animation event buffers cleanly at the start of AnimationVFX phase
        for (auto entityID : registry.view<AnimationEventBufferComponent>()) {
            registry.get<AnimationEventBufferComponent>(entityID).Clear();
        }

        // Pre-collect active BoneSocketComponent targets and required socket bone names.
        thread_local std::unordered_set<entt::entity> protectedSocketTargets;
        thread_local std::unordered_map<entt::entity, std::vector<std::string>> socketBonesByTarget;
        protectedSocketTargets.clear();
        socketBonesByTarget.clear();
        for (auto socketEntity : registry.view<BoneSocketComponent>()) {
            const auto& socket = registry.get<BoneSocketComponent>(socketEntity);
            if (!socket.Enabled) continue;
            const entt::entity target = ResolveSocketTargetEntityConst(scene, socketEntity, socket);
            if (target != entt::null) {
                protectedSocketTargets.insert(target);
                if (!socket.BoneName.empty()) {
                    socketBonesByTarget[target].push_back(socket.BoneName);
                }
            }
        }

        // Gather eligible animator entities sorted deterministically by entity ID.
        thread_local std::vector<entt::entity> allAnimators;
        allAnimators.clear();
        for (auto entityID : registry.view<AnimatorComponent>()) {
            if (!IsEntityActive(registry, entityID, isRuntime)) {
                if (auto* ccc = registry.try_get<CharacterControllerComponent>(entityID)) {
                    ccc->PurgePendingRootMotion();
                }
                continue;
            }
            auto& ac = registry.get<AnimatorComponent>(entityID);
            if (!liveStep || !ac.Playing || !ac.AnimatorInstance) {
                if (auto* ccc = registry.try_get<CharacterControllerComponent>(entityID)) {
                    ccc->PurgePendingRootMotion();
                }
                continue;
            }
            if (runtimeScene && runtimeScene->IsSimulationDormant(entityID) && ac.HasPresentationHistory) {
                const auto* footIK = registry.try_get<FootIKComponent>(entityID);
                const bool hasFootIK = footIK && footIK->Enabled && footIK->Config.Enabled;
                const bool protectedDormant = ac.ApplyRootMotion || ac.RequiresPrePhysicsPose ||
                    hasFootIK || protectedSocketTargets.contains(entityID);
                if (!protectedDormant) {
                    if (auto* ccc = registry.try_get<CharacterControllerComponent>(entityID)) {
                        ccc->PurgePendingRootMotion();
                    }
                    ++ac.SkippedPoseEvalCount;
                    continue;
                }
            }
            allAnimators.push_back(entityID);
        }
        std::sort(allAnimators.begin(), allAnimators.end(), [](entt::entity a, entt::entity b) {
            return static_cast<uint32_t>(a) < static_cast<uint32_t>(b);
        });

        auto hashMix = [](uint64_t& h, uint64_t v) {
            h ^= v;
            h *= 1099511628211ull;
        };
        auto hashStr = [&](uint64_t& h, const std::string& s) {
            hashMix(h, static_cast<uint64_t>(s.size()));
            for (unsigned char c : s) hashMix(h, c);
        };

        const AnimationPresentationCameraHint camHint = runtimeScene
            ? runtimeScene->GetAnimationPresentationCameraHint()
            : AnimationPresentationCameraHint{};
        const AnimationPresentationQualitySettings camSettings = runtimeScene
            ? runtimeScene->GetAnimationPresentationQualitySettings()
            : AnimationPresentationQualitySettings{};

        thread_local std::vector<entt::entity> playableActors;
        thread_local std::vector<uint8_t> playableEvalPose;
        playableActors.clear();
        playableEvalPose.clear();
        playableActors.reserve(allAnimators.size());
        playableEvalPose.reserve(allAnimators.size());
        for (entt::entity entityID : allAnimators) {
            auto& ac = registry.get<AnimatorComponent>(entityID);
            const auto* policy = registry.try_get<SimulationPolicyComponent>(entityID);
            const auto skel = ac.AnimatorInstance->GetSkeleton();
            const bool camQualityEligible = camHint.Valid && (ac.UseCameraPresentationLOD ||
                (policy && policy->OptIn && policy->AllowThrottle && !policy->PinnedFullRate));

            uint32_t camInterval = 1u;
            float camBoneFrac = 1.0f;
            float projectedScreenFrac = 1.0f;
            if (camQualityEligible) {
                const glm::mat4 worldM = scene.GetWorldTransform(entityID);
                const glm::vec3 actorPos(worldM[3]);
                const float maxScale = std::max({
                    glm::length(glm::vec3(worldM[0])),
                    glm::length(glm::vec3(worldM[1])),
                    glm::length(glm::vec3(worldM[2])),
                    0.01f
                });
                float rigRadius = camSettings.DefaultRigRadiusMeters * maxScale;
                if (const auto* skm = registry.try_get<SkeletalMeshComponent>(entityID); skm && skm->Mesh) {
                    const float meshExtent = glm::length(skm->Mesh->GetBoundsMax() - skm->Mesh->GetBoundsMin());
                    if (std::isfinite(meshExtent) && meshExtent > 0.05f) {
                        rigRadius = 0.5f * meshExtent * maxScale;
                    }
                }
                const glm::vec3 toActor = actorPos - camHint.Position;
                const float dist = glm::length(toActor);
                const float forwardDist = glm::dot(toActor, camHint.Forward);
                const bool behindCamera = (dist > rigRadius * 1.5f) && (forwardDist < -rigRadius);
                const float halfFovRad = glm::radians(std::clamp(camHint.VerticalFovDegrees, 5.0f, 165.0f) * 0.5f);
                const float tanHalfFov = std::max(0.05f, std::tan(halfFovRad));
                projectedScreenFrac = behindCamera
                    ? 0.0f
                    : std::clamp(rigRadius / (std::max(dist, 0.25f) * tanHalfFov), 0.0f, 1.0f);

                if (behindCamera || projectedScreenFrac < camSettings.FarScreenFraction) {
                    camInterval = std::max(1u, camSettings.OffscreenPoseIntervalTicks);
                    camBoneFrac = camSettings.MinBoneFractionVeryFar;
                } else if (projectedScreenFrac < camSettings.MidScreenFraction) {
                    camInterval = 4u;
                    camBoneFrac = camSettings.MinBoneFractionFar;
                } else if (projectedScreenFrac < camSettings.NearScreenFraction) {
                    camInterval = 2u;
                    camBoneFrac = camSettings.MinBoneFractionMid;
                }
            }

            uint32_t effectiveActiveBoneCount = ac.ActiveBoneCount;
            if (effectiveActiveBoneCount == 0 && skel && skel->GetBoneCount() > 0) {
                if (const auto* skm = registry.try_get<SkeletalMeshComponent>(entityID); skm && skm->Mesh) {
                    const uint32_t reqLod = (skm->ForcedLOD >= 0)
                        ? static_cast<uint32_t>(skm->ForcedLOD)
                        : static_cast<uint32_t>(ac.CurrentLOD);
                    const auto resolvedLod = skm->Mesh->ResolveLODLevel(reqLod);
                    if (resolvedLod.CompactPrefixPalette &&
                        resolvedLod.ActiveBoneCount > 0 &&
                        resolvedLod.ActiveBoneCount < skel->GetBoneCount()) {
                        effectiveActiveBoneCount = resolvedLod.ActiveBoneCount;
                    }
                }
            }
            if (effectiveActiveBoneCount == 0 && camQualityEligible && skel && skel->GetBoneCount() > 0 && camBoneFrac < 0.999f) {
                const size_t boneCount = skel->GetBoneCount();
                const uint32_t target = std::max(
                    camSettings.MinActiveBones,
                    static_cast<uint32_t>(std::ceil(static_cast<float>(boneCount) * camBoneFrac)));
                if (target < boneCount) {
                    const auto& bones = skel->GetBones();
                    auto computeDepth = [&](size_t idx) -> uint32_t {
                        uint32_t depth = 0u;
                        int cur = bones[idx].ParentID;
                        size_t guard = 0u;
                        while (cur >= 0 && static_cast<size_t>(cur) < boneCount && guard < boneCount) {
                            ++depth;
                            cur = bones[static_cast<size_t>(cur)].ParentID;
                            ++guard;
                        }
                        return depth;
                    };
                    uint32_t maxRetainedDepth = 0u;
                    for (size_t b = 0; b < target; ++b) {
                        maxRetainedDepth = std::max(maxRetainedDepth, computeDepth(b));
                    }
                    bool depthMonotonic = true;
                    for (size_t b = target; b < boneCount; ++b) {
                        if (computeDepth(b) < maxRetainedDepth) {
                            depthMonotonic = false;
                            break;
                        }
                    }
                    effectiveActiveBoneCount = depthMonotonic ? target : 0u;
                } else {
                    effectiveActiveBoneCount = 0u;
                }
            }
            ac.ResolvedActiveBoneCount = effectiveActiveBoneCount;
            ac.LastProjectedScreenFraction = projectedScreenFrac;

            if (skel && skel->GetBoneCount() > 0) {
                const auto* footIK = registry.try_get<FootIKComponent>(entityID);
                const bool hasFootIK = footIK && footIK->Enabled && footIK->Config.Enabled;
                const auto sockIt = socketBonesByTarget.find(entityID);

                uint64_t inputHash = 14695981039346656037ull;
                hashMix(inputHash, reinterpret_cast<uint64_t>(skel.get()));
                hashMix(inputHash, static_cast<uint64_t>(skel->GetBoneCount()));
                hashMix(inputHash, static_cast<uint64_t>(effectiveActiveBoneCount));
                hashMix(inputHash, ac.ApplyRootMotion ? 1ull : 0ull);
                hashMix(inputHash, hasFootIK ? 1ull : 0ull);
                if (hasFootIK) {
                    hashStr(inputHash, footIK->Config.PelvisBoneName);
                    for (const auto& chain : footIK->Config.Feet) {
                        hashStr(inputHash, chain.HipBoneName);
                        hashStr(inputHash, chain.KneeBoneName);
                        hashStr(inputHash, chain.AnkleBoneName);
                    }
                }
                if (sockIt != socketBonesByTarget.end()) {
                    for (const auto& bn : sockIt->second) hashStr(inputHash, bn);
                }
                for (const auto& bn : ac.RequiredBoneNames) hashStr(inputHash, bn);
                if (inputHash == 0) inputHash = 1ull;

                if (ac.CachedLODInputHash != inputHash || !ac.ActiveLODPlan.IsValidFor(skel->GetBoneCount())) {
                    std::vector<uint32_t> requiredBones;
                    auto addBoneName = [&](const std::string& name) {
                        if (name.empty()) return;
                        const int idx = skel->FindBoneIndex(name);
                        if (idx >= 0) requiredBones.push_back(static_cast<uint32_t>(idx));
                    };
                    if (hasFootIK) {
                        addBoneName(footIK->Config.PelvisBoneName);
                        for (const auto& chain : footIK->Config.Feet) {
                            addBoneName(chain.HipBoneName);
                            addBoneName(chain.KneeBoneName);
                            addBoneName(chain.AnkleBoneName);
                        }
                    }
                    if (sockIt != socketBonesByTarget.end()) {
                        for (const auto& bn : sockIt->second) addBoneName(bn);
                    }
                    for (const auto& bn : ac.RequiredBoneNames) addBoneName(bn);
                    if (ac.ApplyRootMotion && ac.AnimatorInstance->GetCompiledProgram()) {
                        for (const auto& clipEntry : ac.AnimatorInstance->GetCompiledProgram()->Clips) {
                            if (clipEntry.LocomotionBoneIndex >= 0) {
                                requiredBones.push_back(static_cast<uint32_t>(clipEntry.LocomotionBoneIndex));
                            }
                        }
                    }
                    skel->BuildPrefixBoneLODPlan(effectiveActiveBoneCount, requiredBones, ac.ActiveLODPlan);
                    ac.CachedLODInputHash = inputHash;
                }
            }

            uint32_t poseInterval = ac.PresentationPoseIntervalTicks;
            if (poseInterval == 0) {
                uint32_t policyInterval = 1u;
                if (runtimeScene && policy && policy->OptIn && policy->AllowThrottle && !policy->PinnedFullRate) {
                    policyInterval = std::max(1u, runtimeScene->GetSimulationDecision(entityID).IntervalTicks);
                }
                poseInterval = std::max(policyInterval, camInterval);
            }
            ac.ResolvedPoseIntervalTicks = std::max(1u, poseInterval);
            const bool hasFootIK = registry.all_of<FootIKComponent>(entityID) &&
                registry.get<FootIKComponent>(entityID).Enabled &&
                registry.get<FootIKComponent>(entityID).Config.Enabled;
            const bool protectedActor = !ac.AnimatorInstance->GetCompiledProgram() ||
                ac.RequiresPrePhysicsPose || hasFootIK ||
                protectedSocketTargets.contains(entityID) ||
                !ac.HasPresentationHistory || ac.LastPoseEvalTick == 0 ||
                ac.PoseGeneration != ac.AnimatorInstance->GetInstanceGeneration();
            const bool evalPose = protectedActor || poseInterval <= 1 || tickIndex <= ac.LastPoseEvalTick ||
                (tickIndex - ac.LastPoseEvalTick) >= static_cast<uint64_t>(poseInterval);

            // Preserve prior committed pose before advancing to new pose eval tick.
            if (evalPose && ac.HasPresentationHistory && ac.CurrTickPose.GetBoneCount() > 0) {
                ac.PrevTickPose = ac.CurrTickPose;
                ac.PrevTickCurves = ac.CurrTickCurves;
                ac.PrevTickWorldTransform = ac.CurrTickWorldTransform;
                ac.PrevTickIndex = ac.CurrTickIndex;
                ac.PrevLODLayoutHash = ac.CurrLODLayoutHash;
            }
            if (auto sm = ac.AnimatorInstance->GetStateMachine()) {
                const glm::mat4 worldM = scene.GetWorldTransform(Entity{ entityID, &scene });
                const glm::vec3 actorPos(worldM[3]);
                const glm::vec3 worldFwd(worldM * glm::vec4(0.0f, 0.0f, 1.0f, 0.0f));
                glm::vec2 fwdXZ(worldFwd.x, worldFwd.z);
                const float fwdLen = glm::length(fwdXZ);
                fwdXZ = (fwdLen > 1e-4f) ? (fwdXZ / fwdLen) : glm::vec2(0.0f, 1.0f);
                sm->GetMutableInstanceState().SetActorWorldTransform(actorPos, fwdXZ);
            }
            playableActors.push_back(entityID);
            playableEvalPose.push_back(evalPose ? 1u : 0u);
        }

        // 1A. Pre-collect pure-CPU PoseEvalContext only for actors with inline procedural PoseVM ops,
        //     then evaluate Pose Graph VM in parallel on enkiTS worker threads.
        thread_local std::vector<SceneAnimationDetail::InlinePoseContextBundle> inlinePoseBundles;
        SceneAnimationDetail::PrepareInlinePoseEvalBundles(
            scene, physicsScene, dt, isRuntime, playableActors, inlinePoseBundles);

        const entt::entity* playableData = playableActors.data();
        const uint8_t* evalPoseData = playableEvalPose.data();
        const SceneAnimationDetail::InlinePoseContextBundle* inlineBundleData =
            inlinePoseBundles.empty() ? nullptr : inlinePoseBundles.data();
        RunParallelOrSerialActors(static_cast<uint32_t>(playableActors.size()), [&, playableData, evalPoseData, inlineBundleData](uint32_t idx, PoseEvalScratch& scratch) {
            const entt::entity entityID = playableData[idx];
            auto& ac = registry.get<AnimatorComponent>(entityID);
            if (ac.AnimatorInstance->GetCompiledProgram() != nullptr) {
                ac.AnimatorInstance->UpdateAndPrune(dt * ac.PlaybackSpeed, scratch, ac.CurrentLOD);
                if (evalPoseData[idx]) {
                    const BoneLODPlan* plan = ac.ActiveLODPlan.TotalBoneCount > 0 ? &ac.ActiveLODPlan : nullptr;
                    const PoseEvalContext* evalCtx = (inlineBundleData && inlineBundleData[idx].Active)
                        ? &inlineBundleData[idx].Context
                        : nullptr;
                    ac.AnimatorInstance->ExecuteActiveOps(scratch, ac.ResolvedActiveBoneCount, plan, evalCtx);
                    ++ac.ExecutedPoseEvalCount;
                } else {
                    ac.AnimatorInstance->SampleActiveCurvesOnly(scratch);
                    ++ac.SkippedPoseEvalCount;
                }
            } else {
                ac.AnimatorInstance->Update(dt * ac.PlaybackSpeed);
                ++ac.ExecutedPoseEvalCount;
            }
            ac.LastTickIndex = tickIndex;
        });

        // 1B. Sequential root-motion queue handoff on Scene thread (with optional Motion Warping)
        thread_local std::vector<MotionWarpTarget> resolvedWarpTargets;
        for (entt::entity entityID : playableActors) {
            auto& ac = registry.get<AnimatorComponent>(entityID);
            const RootMotionDelta rawRM = ac.AnimatorInstance->ConsumeRootMotionDelta();
            const RootMotionStepInfo stepInfo = ac.AnimatorInstance->GetLastRootMotionStepInfo();
            auto* warpComp = registry.try_get<MotionWarpTargetComponent>(entityID);
            if (warpComp) {
                warpComp->LastStepWarped = false;
                warpComp->LastActiveWindowName.clear();
                warpComp->LastWarpedRootMotionDelta = {};
                warpComp->Diagnostic.clear();
            }

            auto* ccc = registry.try_get<CharacterControllerComponent>(entityID);
            if (!ac.ApplyRootMotion || SceneRagdollBridge::IsEntityDrivenByFullRagdoll(scene, entityID)) {
                if (ccc) ccc->PurgePendingRootMotion();
                continue;
            }

            if (!ccc) {
                if (ac.BindingDiagnostic.empty() || ac.BindingDiagnostic.rfind("ApplyRootMotion", 0) == 0) {
                    ac.BindingDiagnostic = "ApplyRootMotion enabled, but CharacterControllerComponent is missing on entity.";
                }
                continue;
            }

            if (ac.BindingDiagnostic.rfind("ApplyRootMotion", 0) == 0) {
                ac.BindingDiagnostic.clear();
            }

            RootMotionDelta effectiveRM = rawRM;
            if (ccc->RuntimeController && ccc->ConsumeRootMotion && activeTick &&
                warpComp && warpComp->Enabled && !warpComp->Targets.empty() && stepInfo.Valid) {
                resolvedWarpTargets.clear();
                for (const auto& entry : warpComp->Targets) {
                    if (!entry.Active || entry.Name.empty()) {
                        continue;
                    }
                    MotionWarpTarget mt;
                    mt.Name = entry.Name;
                    mt.WorldPositionD = entry.TargetWorldPositionD;
                    mt.WorldRotation = entry.TargetWorldRotation;
                    mt.Active = true;
                    mt.WarpTranslation = entry.WarpTranslation;
                    mt.WarpRotation = entry.WarpRotation;

                    if (static_cast<uint64_t>(entry.PairedTargetEntityUUID) != 0u) {
                        Entity pairedEnt = scene.GetEntityByUUID(entry.PairedTargetEntityUUID);
                        if (!pairedEnt) {
                            warpComp->Diagnostic = "Paired motion-warp target entity could not be resolved.";
                            continue;
                        }
                        const entt::entity pairedHandle = static_cast<entt::entity>(pairedEnt);
                        const glm::mat4 pairedWorldM = scene.RecomputeWorldTransform(pairedHandle);
                        glm::dvec3 pairedPosD(pairedWorldM[3]);
                        if (const auto* pairedTC = registry.try_get<TransformComponent>(pairedHandle)) {
                            pairedPosD = pairedTC->GetWorldTranslationD();
                        }
                        glm::quat pairedRot(1.0f, 0.0f, 0.0f, 0.0f);
                        const glm::mat4 pairedNoScale = StripMatrixScale(pairedWorldM);
                        pairedRot = glm::normalize(glm::quat_cast(pairedNoScale));

                        if (!entry.PairedTargetBoneName.empty()) {
                            if (const auto* pairedAC = registry.try_get<AnimatorComponent>(pairedHandle);
                                pairedAC && pairedAC->AnimatorInstance && pairedAC->AnimatorInstance->GetSkeleton()) {
                                const auto pairedSkel = pairedAC->AnimatorInstance->GetSkeleton();
                                const int boneIdx = pairedSkel->FindBoneIndex(entry.PairedTargetBoneName);
                                const auto& pairedGlobals = pairedAC->AnimatorInstance->GetGlobalMatrices();
                                if (boneIdx >= 0 && static_cast<size_t>(boneIdx) < pairedGlobals.size()) {
                                    const glm::mat4& boneM = pairedGlobals[static_cast<size_t>(boneIdx)];
                                    pairedPosD += glm::dvec3(glm::mat3(pairedWorldM) * glm::vec3(boneM[3]));
                                    pairedRot = glm::normalize(glm::quat_cast(StripMatrixScale(pairedWorldM * boneM)));
                                }
                            }
                        }

                        mt.WorldPositionD = pairedPosD + glm::dvec3(pairedRot * entry.LocalOffsetFromPaired);
                        mt.WorldRotation = glm::normalize(
                            pairedRot * glm::angleAxis(entry.YawOffsetFromPairedRadians, glm::vec3(0.0f, 1.0f, 0.0f)));
                    }

                    resolvedWarpTargets.push_back(std::move(mt));
                }

                if (!resolvedWarpTargets.empty() && stepInfo.Valid) {
                    const AnimationClip* warpClip = nullptr;
                    int32_t locCh = -1;
                    BoneTransform locBind{};
                    RootMotionConfig rmCfg{};
                    if (const CompiledClipEntry* clipEntry = ac.AnimatorInstance->GetClipEntry(stepInfo.ClipIndex);
                        clipEntry && clipEntry->Clip) {
                        warpClip = clipEntry->Clip.get();
                        locBind = clipEntry->LocomotionBindTransform;
                        rmCfg = clipEntry->Clip->GetRootMotion();
                        locCh = (clipEntry->LocomotionBoneIndex >= 0 &&
                                 static_cast<size_t>(clipEntry->LocomotionBoneIndex) < clipEntry->BoneToChannel.size())
                            ? clipEntry->BoneToChannel[static_cast<size_t>(clipEntry->LocomotionBoneIndex)]
                            : -1;
                    } else if (ac.AnimatorInstance->GetLastRootMotionClip(warpClip, locCh, locBind) && warpClip) {
                        rmCfg = warpClip->GetRootMotion();
                    }

                    if (warpClip) {
                        const glm::mat4 actorWorldM = scene.RecomputeWorldTransform(entityID);
                        glm::dvec3 actorPosD(actorWorldM[3]);
                        if (const auto* actorTC = registry.try_get<TransformComponent>(entityID)) {
                            actorPosD = actorTC->GetWorldTranslationD();
                        }
                        const glm::quat actorRot = glm::normalize(glm::quat_cast(StripMatrixScale(actorWorldM)));

                        MotionWarpStepInput warpInput;
                        warpInput.Clip = warpClip;
                        warpInput.LocomotionChannelIndex = locCh;
                        warpInput.LocomotionBindTransform = locBind;
                        warpInput.RootMotion = rmCfg;
                        warpInput.StartTime = stepInfo.StartTime;
                        warpInput.AdvanceTime = stepInfo.AdvanceTime;
                        warpInput.FixedDt = dt;
                        warpInput.Loop = stepInfo.Loop;
                        warpInput.ActorWorldPosD = actorPosD;
                        warpInput.ActorWorldRotation = actorRot;
                        warpInput.Targets = resolvedWarpTargets;

                        const MotionWarpStepResult warpRes = MotionWarpSolver::SolveStep(rawRM, warpInput);
                        if (warpRes.Applied) {
                            effectiveRM = warpRes.WarpedDelta;
                            warpComp->LastStepWarped = true;
                            warpComp->LastActiveWindowName = warpRes.ActiveWindowName;
                            warpComp->LastWarpedRootMotionDelta = warpRes.WarpedDelta;
                        }
                    }
                }
            }

            if (!ccc->RuntimeController) {
                ccc->PurgePendingRootMotion();
                ccc->RootMotionDiagnostic = "ApplyRootMotion enabled, but CharacterController RuntimeController is unavailable.";
            } else if (!ccc->ConsumeRootMotion) {
                ccc->PurgePendingRootMotion();
                ccc->RootMotionDiagnostic = "ApplyRootMotion queued delta ignored because ConsumeRootMotion is disabled.";
            } else if (effectiveRM.HasMotion && activeTick) {
                ccc->RootMotionDiagnostic.clear();
                ccc->PendingRootMotion.Valid = true;
                ccc->PendingRootMotion.LocalTranslation = effectiveRM.LocalTranslation;
                ccc->PendingRootMotion.YawDeltaRadians = effectiveRM.YawRadians;
                ccc->PendingRootMotion.PredictedRemainingYawRadians =
                    (ccc->UsePredictiveRootMotionSteering && ccc->RootMotionYawLookAheadSeconds > 1e-4f)
                        ? ac.AnimatorInstance->ComputePredictedRootMotionYaw(ccc->RootMotionYawLookAheadSeconds)
                        : 0.0f;
                ccc->PendingRootMotion.SourceDt = dt;
                ccc->PendingRootMotion.SourceTick = tickIndex;
                ccc->PendingRootMotion.AnimatorGeneration = ac.AnimatorInstance->GetInstanceGeneration();
            } else {
                ccc->PurgePendingRootMotion();
                ccc->RootMotionDiagnostic.clear();
            }
        }

        // 1B. Locomotion Warping (Stride & Orientation Warping + LWC Foot Locking) before Foot IK
        SceneAnimationDetail::ExecuteWave2LocomotionWarping(
            scene, dt, isRuntime, s_ForceSerialFootIKForTests.load(std::memory_order_acquire));

        // 2. Two-Bone Foot IK & Bounded Pelvis Offset using 3-phase parallel PhysicsScene queries
        thread_local std::vector<entt::entity> ikEntities;
        thread_local std::vector<FootIKWorkItem> ikWorkItems;
        ikEntities.clear();
        for (auto entityID : registry.view<FootIKComponent, AnimatorComponent>()) {
            ikEntities.push_back(entityID);
        }
        if (!ikEntities.empty()) {
            std::sort(ikEntities.begin(), ikEntities.end(), [](entt::entity a, entt::entity b) {
                return static_cast<uint32_t>(a) < static_cast<uint32_t>(b);
            });
            scene.UpdateWorldTransformsParallel(64);
            ikWorkItems.clear();
            ikWorkItems.reserve(ikEntities.size());

            // Phase 1 (Main thread): validate eligibility and pre-collect hierarchy ignored bodies.
            for (entt::entity entityID : ikEntities) {
                auto& ik = registry.get<FootIKComponent>(entityID);
                auto& ac = registry.get<AnimatorComponent>(entityID);

                const auto prog = ac.AnimatorInstance ? ac.AnimatorInstance->GetCompiledProgram() : nullptr;
                if (prog && prog->HasInlineProceduralStage(InlineProc_FootIK)) {
                    continue;
                }

                if (!IsEntityActive(registry, entityID, isRuntime) || !ik.Enabled || !ik.Config.Enabled ||
                    SceneRagdollBridge::IsEntityDrivenByFullRagdoll(scene, entityID)) {
                    ik.RuntimeState.Reset();
                    ik.Diagnostic.clear();
                    continue;
                }
                if (!ac.AnimatorInstance || !ac.AnimatorInstance->GetSkeleton()) {
                    ik.Diagnostic = "FootIK requires AnimatorComponent with a valid Skeleton.";
                    continue;
                }
                if (!physicsScene) {
                    ik.RuntimeState.Reset();
                    ik.Diagnostic = "FootIK fallback: PhysicsScene is unavailable; retaining animated pose.";
                    continue;
                }

                FootIKWorkItem item;
                item.IK = &ik;
                item.AC = &ac;
                item.EntityWorld = scene.GetWorldTransform(entityID);
                ScenePhysicsQueries::CollectHierarchyBodies(scene, entityID, item.IgnoredBodies, false, true);
                for (BodyID extra : ik.AdditionalIgnoredBodies) {
                    if (!extra.IsInvalid()) {
                        const PhysicsBodyHandle h = FromJoltBodyID(extra);
                        if (std::find(item.IgnoredBodies.begin(), item.IgnoredBodies.end(), h) == item.IgnoredBodies.end()) {
                            item.IgnoredBodies.push_back(h);
                        }
                    }
                }
                ikWorkItems.push_back(std::move(item));
            }

            // Phase 2 (Parallel via enkiTS when > 1 item): pure read-only PhysicsScene traces + SolveFootIK.
            if (!ikWorkItems.empty()) {
                auto runFootIKItem = [&](FootIKWorkItem& item) {
                    const auto traceFn = SceneAnimationDetail::MakeFootContactTraceFn(physicsScene, &item.IgnoredBodies);

                    item.Applied = item.AC->AnimatorInstance->ApplyPostEvaluationModifier(
                        [&](AnimationPose& ioPose, const Skeleton& skeleton, const std::vector<size_t>& evalOrder) -> bool {
                            return AnimationIKSolver::SolveFootIK(
                                ioPose,
                                skeleton,
                                evalOrder,
                                item.EntityWorld,
                                traceFn,
                                item.IK->Config,
                                dt,
                                item.IK->RuntimeState,
                                &item.Diag);
                        });
                };

                const bool runParallel = !s_ForceSerialFootIKForTests.load(std::memory_order_acquire) &&
                                         ikWorkItems.size() > 1 &&
                                         JobSystem::IsInitialized() &&
                                         JobSystem::IsValidSchedulerContext() &&
                                         JobSystem::GetTotalThreadCount() > 1;
                if (runParallel) {
                    FootIKWorkItem* itemsData = ikWorkItems.data();
                    JobSystem::ParallelFor(static_cast<uint32_t>(ikWorkItems.size()),
                        [&, itemsData](uint32_t index, uint32_t) {
                            runFootIKItem(itemsData[index]);
                        }, 1);
                } else {
                    for (auto& item : ikWorkItems) {
                        runFootIKItem(item);
                    }
                }

                // Phase 3 (Main thread): deterministic sorted diagnostic commit.
                for (auto& item : ikWorkItems) {
                    if (!item.Applied || !item.Diag.empty()) {
                        item.IK->Diagnostic = item.Diag.empty()
                            ? "FootIK post-evaluation modifier could not be applied."
                            : std::move(item.Diag);
                    } else {
                        item.IK->Diagnostic.clear();
                    }
                }
            }
        }

        // Post-eval Wave 1 procedural IK (LookAt -> Hand -> Chain) & CPU SpringBones before ragdoll overrides.
        SceneAnimationDetail::ExecuteWave1ProceduralIKAndSprings(
            scene, dt, isRuntime, s_ForceSerialFootIKForTests.load(std::memory_order_acquire));

        // Apply FullRagdoll/ActiveRagdoll pose overrides before committing presentation double-buffers and bone sockets.
        SceneRagdollBridge::ApplyPostAnimationOverrides(scene);

        // 2B. Commit finalized CurrTickPose / Curves / WorldTransform double-buffer for presentation interpolation
        scene.UpdateWorldTransformsParallel(64);
        for (size_t i = 0; i < playableActors.size(); ++i) {
            const entt::entity entityID = playableActors[i];
            auto& ac = registry.get<AnimatorComponent>(entityID);
            if (!ac.AnimatorInstance) continue;

            ac.CurrTickCurves = ac.AnimatorInstance->GetCurveValues();
            ac.CurrTickWorldTransform = scene.GetWorldTransform(entityID);
            if (!playableEvalPose[i]) continue;

            ac.CurrTickPose = ac.AnimatorInstance->GetCurrentPose();
            if (ac.AnimatorInstance->GetSkeleton()) {
                ac.CurrTickPose.BindSkeleton(*ac.AnimatorInstance->GetSkeleton());
            }
            ac.CurrTickIndex = tickIndex;
            ac.LastPoseEvalTick = tickIndex;
            ac.CurrLODLayoutHash = ac.ActiveLODPlan.LayoutHash;

            const uint32_t instGen = ac.AnimatorInstance->GetInstanceGeneration();
            const bool genChanged = (ac.PoseGeneration != instGen);
            const bool rigChanged = (ac.PrevTickPose.GetBoneCount() != ac.CurrTickPose.GetBoneCount()) ||
                                    (ac.PrevTickPose.GetSkeletonBinding() != ac.CurrTickPose.GetSkeletonBinding());
            if (!ac.HasPresentationHistory || genChanged || rigChanged) {
                if (genChanged || rigChanged) {
                    ++ac.ContinuityEpoch;
                }
                ac.PrevTickPose = ac.CurrTickPose;
                ac.PrevTickCurves = ac.CurrTickCurves;
                ac.PrevTickWorldTransform = ac.CurrTickWorldTransform;
                ac.PrevTickIndex = ac.CurrTickIndex;
                ac.PrevLODLayoutHash = ac.CurrLODLayoutHash;
                ac.PoseGeneration = instGen;
                ac.HasPresentationHistory = true;
            }
        }

        // 3. Post-pose topological BoneSocket resolution + child hierarchy propagation
        ResolveBoneSockets(scene);
        InvalidatePresentationPoseCache(scene);

        // 4. Populate AnimationEventBufferComponent & publish to SceneEventBus in ascending entity order
        if (liveStep) {
            for (entt::entity entityID : playableActors) {
                auto& ac = registry.get<AnimatorComponent>(entityID);
                const auto& events = ac.AnimatorInstance->GetCommittedEvents();
                const auto& notifyStates = ac.AnimatorInstance->GetCommittedNotifyStateEvents();
                const bool hasListeners = registry.all_of<AnimationEventBufferComponent>(entityID) &&
                    !registry.get<AnimationEventBufferComponent>(entityID).NotifyStateListeners.empty();
                if (events.empty() && notifyStates.empty() && !hasListeners) continue;

                auto& buffer = registry.get_or_emplace<AnimationEventBufferComponent>(entityID);
                buffer.Events = events;
                buffer.NotifyStateEvents = notifyStates;
                buffer.TickIndex = tickIndex;
                buffer.Overflowed = ac.AnimatorInstance->DidEventsOverflow();

                if (!buffer.NotifyStateEvents.empty() && !buffer.NotifyStateListeners.empty()) {
                    // Snapshot listener callbacks by index so callbacks may safely unregister without invalidating iteration
                    const size_t listenerCount = buffer.NotifyStateListeners.size();
                    for (const auto& nsEvt : buffer.NotifyStateEvents) {
                        for (size_t li = 0; li < listenerCount && li < buffer.NotifyStateListeners.size(); ++li) {
                            if (buffer.NotifyStateListeners[li].Callback) {
                                buffer.NotifyStateListeners[li].Callback(nsEvt);
                            }
                        }
                    }
                }

                if (ac.AllowSceneEventDispatch && runtimeScene && !runtimeScene->IsPreviewScene()) {
                    const UUID senderUUID = registry.all_of<IDComponent>(entityID)
                        ? registry.get<IDComponent>(entityID).ID
                        : UUID{ 0 };
                    for (const auto& evt : buffer.Events) {
                        if (evt.EventName.empty()) continue;
                        SceneEvent se;
                        se.Name = evt.EventName;
                        se.SenderUUID = senderUUID;
                        se.TargetUUID = senderUUID;
                        if (!evt.StringParam.empty()) {
                            se.Payload = evt.StringParam;
                        } else if (evt.IntParam != 0) {
                            se.Payload = static_cast<i64>(evt.IntParam);
                        } else if (evt.FloatParam != 0.0f) {
                            se.Payload = static_cast<double>(evt.FloatParam);
                        }
                        runtimeScene->GetEventBus().Publish(std::move(se));
                    }
                    for (const auto& nsEvt : buffer.NotifyStateEvents) {
                        if (nsEvt.NotifyName.empty()) continue;
                        SceneEvent se;
                        const char* prefix = "AnimNotifyBegin:";
                        if (nsEvt.Phase == AnimationNotifyStatePhase::Tick) prefix = "AnimNotifyTick:";
                        else if (nsEvt.Phase == AnimationNotifyStatePhase::End) prefix = "AnimNotifyEnd:";
                        se.Name = std::string(prefix) + nsEvt.NotifyName;
                        se.SenderUUID = senderUUID;
                        se.TargetUUID = senderUUID;
                        if (!nsEvt.StringParam.empty()) {
                            se.Payload = nsEvt.StringParam;
                        } else if (nsEvt.IntParam != 0) {
                            se.Payload = static_cast<i64>(nsEvt.IntParam);
                        } else if (nsEvt.FloatParam != 0.0f) {
                            se.Payload = static_cast<double>(nsEvt.FloatParam);
                        }
                        runtimeScene->GetEventBus().Publish(std::move(se));
                    }
                }
            }
            if (runtimeScene && !runtimeScene->IsPreviewScene()) {
                runtimeScene->GetEventBus().Drain(4);
            }
        }

        // 5 & 6. Character VFX Drivers & VFXComponent Instances (observes resolved BoneSocket world transforms in same fixed tick)
        if (liveStep && runtimeScene) {
            runtimeScene->GetVFXSystem().TickFixed(scene, fixedDt, physicsScene);
        }
    }


    WorkerPoseScratchStats SceneAnimationSystem::GetWorkerScratchStats() {
        WorkerPoseScratchStats stats{};
        const auto& scratches = WorkerScratchStorage();
        stats.ThreadSlotCount = static_cast<uint32_t>(scratches.size());
        for (const auto& scratch : scratches) {
            stats.TotalRegisterCount += scratch.Registers.size();
            for (const auto& reg : scratch.Registers) {
                const size_t regBones = reg.Pose.Transforms.capacity();
                stats.TotalBoneCapacity += regBones;
                stats.EstimatedBytes += regBones * sizeof(BoneTransform) + reg.Curves.capacity() * sizeof(float);
            }
            for (const auto& bp : scratch.BlendPoses) {
                const size_t bpBones = bp.Transforms.capacity();
                stats.TotalBoneCapacity += bpBones;
                stats.EstimatedBytes += bpBones * sizeof(BoneTransform);
            }
            for (const auto& bc : scratch.BlendCurves) {
                stats.EstimatedBytes += bc.capacity() * sizeof(float);
            }
            stats.EstimatedBytes += scratch.ScratchGlobals.capacity() * sizeof(glm::mat4);
            stats.EstimatedBytes += scratch.ActiveOps.capacity() * sizeof(uint8_t);
        }
        return stats;
    }

    void SceneAnimationSystem::SetForceSerialFootIKForTests(bool forceSerial) {
        s_ForceSerialFootIKForTests.store(forceSerial, std::memory_order_release);
    }

    bool SceneAnimationSystem::IsForceSerialFootIKForTests() {
        return s_ForceSerialFootIKForTests.load(std::memory_order_acquire);
    }

}
