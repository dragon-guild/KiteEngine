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

#include "SceneAnimationInternal.hpp"

#include <Kite/AnimationIK.hpp>
#include <Kite/SpringBoneSolver.hpp>
#include <Kite/WindField.hpp>
#include <Kite/Components.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/NavigationComponents.hpp>
#include <Kite/PhysicsComponents.hpp>
#include <Kite/PhysicsJoltInterop.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/Scene.hpp>
#include <Kite/ScenePhysicsQueries.hpp>
#include <Kite/SceneRagdollBridge.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace Kite::SceneAnimationDetail {

    namespace {

        glm::quat ExtractUnitRotationOrIdentity(const glm::mat4& mat) noexcept {
            glm::mat3 basis(mat);
            for (int c = 0; c < 3; ++c) {
                const float len = glm::length(basis[c]);
                if (!std::isfinite(len) || len < 1e-6f) {
                    return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
                }
                basis[c] /= len;
            }
            if (glm::determinant(basis) < 0.0f) {
                basis[0] = -basis[0];
            }
            const glm::quat q = glm::normalize(glm::quat_cast(basis));
            if (!std::isfinite(q.x) || !std::isfinite(q.y) || !std::isfinite(q.z) || !std::isfinite(q.w)) {
                return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
            }
            return q;
        }

        glm::dvec3 ReadSyncedEntityWorldTranslationD(SceneData& scene,
                                                     entt::entity entityID,
                                                     glm::mat4& outWorldMatrix) {
            outWorldMatrix = scene.RecomputeWorldTransform(entityID);
            const auto& registry = scene.GetRegistry();
            if (const auto* tc = registry.try_get<TransformComponent>(entityID)) {
                return tc->GetWorldTranslationD();
            }
            return glm::dvec3(outWorldMatrix[3]);
        }

        glm::dmat3 ComputeSafeInverseLinearD(const glm::mat4& entityWorld) noexcept {
            const glm::mat3 linearF(entityWorld);
            const glm::dmat3 linearD{ linearF };
            const double det = glm::determinant(linearD);
            if (!std::isfinite(det) || std::abs(det) < 1e-12) {
                return glm::dmat3(1.0);
            }
            return glm::inverse(linearD);
        }

        glm::vec3 WorldDoubleToActorLocal(const glm::dvec3& targetWorldD,
                                          const glm::dvec3& actorWorldPosD,
                                          const glm::dmat3& invActorLinearD) noexcept {
            const glm::dvec3 deltaWorldD = targetWorldD - actorWorldPosD;
            return glm::vec3(invActorLinearD * deltaWorldD);
        }

        struct ProceduralIKWorkItem {
            AnimatorComponent* AC = nullptr;
            LookAtIKComponent* LookAt = nullptr;
            glm::vec3 LookAtTargetLocal{ 0.0f };
            bool LookAtTargetActive = false;

            HandIKComponent* HandIK = nullptr;
            std::vector<HandIKTargetInput> HandTargets;

            ChainIKComponent* ChainIK = nullptr;
            std::vector<ChainIKTargetInput> ChainTargets;

            SpringBoneComponent* SpringBone = nullptr;
            glm::dvec3 ActorWorldPosD{ 0.0 };
            glm::mat4 ActorWorldMatrix{ 1.0f };
        };

        bool ResolveEntityTargetPose(SceneData& scene,
                                     UUID targetUUID,
                                     glm::dvec3& outWorldPosD,
                                     glm::quat& outWorldRot) {
            if (static_cast<uint64_t>(targetUUID) == 0u) {
                return false;
            }
            Entity targetEnt = scene.GetEntityByUUID(targetUUID);
            if (!targetEnt || targetEnt.GetSceneData() != &scene) {
                return false;
            }
            glm::mat4 targetWorld(1.0f);
            outWorldPosD = ReadSyncedEntityWorldTranslationD(scene, static_cast<entt::entity>(targetEnt), targetWorld);
            outWorldRot = ExtractUnitRotationOrIdentity(targetWorld);
            return true;
        }

        void ResolveHandTargetsForEntity(SceneData& scene,
                                         const HandIKComponent& handIK,
                                         const glm::dvec3& actorWorldPosD,
                                         const glm::dmat3& invActorLinearD,
                                         const glm::quat& invActorWorldRot,
                                         std::vector<HandIKTargetInput>& outTargets) {
            const size_t chainCount = handIK.Chains.size();
            outTargets.resize(chainCount);
            for (size_t i = 0u; i < chainCount; ++i) {
                HandIKTargetInput& dst = outTargets[i];
                const bool explicitActive = (i < handIK.TargetActives.size()) ? (handIK.TargetActives[i] != 0u) : false;

                glm::dvec3 targetWorldD = (i < handIK.TargetWorldPositionsD.size())
                    ? handIK.TargetWorldPositionsD[i]
                    : glm::dvec3(0.0);
                glm::quat targetWorldRot = (i < handIK.TargetWorldRotations.size())
                    ? handIK.TargetWorldRotations[i]
                    : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

                const UUID targetUUID = (i < handIK.TargetEntityUUIDs.size()) ? handIK.TargetEntityUUIDs[i] : UUID{ 0 };
                const bool resolvedTarget = ResolveEntityTargetPose(scene, targetUUID, targetWorldD, targetWorldRot);

                dst.Active = explicitActive || resolvedTarget;
                dst.TargetActorLocalPos = WorldDoubleToActorLocal(targetWorldD, actorWorldPosD, invActorLinearD);
                dst.TargetActorLocalRot = glm::normalize(invActorWorldRot * targetWorldRot);

                const bool explicitPole = (i < handIK.HasPoleWorldPositions.size()) && (handIK.HasPoleWorldPositions[i] != 0u);
                glm::dvec3 poleWorldD = (i < handIK.PoleWorldPositionsD.size())
                    ? handIK.PoleWorldPositionsD[i]
                    : glm::dvec3(0.0);
                glm::quat unusedPoleRot(1.0f, 0.0f, 0.0f, 0.0f);
                const UUID poleUUID = (i < handIK.PoleEntityUUIDs.size()) ? handIK.PoleEntityUUIDs[i] : UUID{ 0 };
                const bool resolvedPole = ResolveEntityTargetPose(scene, poleUUID, poleWorldD, unusedPoleRot);
                dst.HasPoleTarget = explicitPole || resolvedPole;
                if (dst.HasPoleTarget) {
                    dst.PoleActorLocalPos = WorldDoubleToActorLocal(poleWorldD, actorWorldPosD, invActorLinearD);
                }
            }
        }

        void ResolveChainTargetsForEntity(SceneData& scene,
                                          const ChainIKComponent& chainIK,
                                          const glm::dvec3& actorWorldPosD,
                                          const glm::dmat3& invActorLinearD,
                                          std::vector<ChainIKTargetInput>& outTargets) {
            const size_t chainCount = chainIK.Chains.size();
            outTargets.resize(chainCount);
            for (size_t i = 0u; i < chainCount; ++i) {
                ChainIKTargetInput& dst = outTargets[i];
                const bool explicitActive = (i < chainIK.TargetActives.size()) ? (chainIK.TargetActives[i] != 0u) : false;

                glm::dvec3 targetWorldD = (i < chainIK.TargetWorldPositionsD.size())
                    ? chainIK.TargetWorldPositionsD[i]
                    : glm::dvec3(0.0);
                glm::quat unusedTargetRot(1.0f, 0.0f, 0.0f, 0.0f);
                const UUID targetUUID = (i < chainIK.TargetEntityUUIDs.size()) ? chainIK.TargetEntityUUIDs[i] : UUID{ 0 };
                const bool resolvedTarget = ResolveEntityTargetPose(scene, targetUUID, targetWorldD, unusedTargetRot);

                dst.Active = explicitActive || resolvedTarget;
                dst.TargetActorLocalPos = WorldDoubleToActorLocal(targetWorldD, actorWorldPosD, invActorLinearD);

                const bool explicitPole = (i < chainIK.HasPoleWorldPositions.size()) && (chainIK.HasPoleWorldPositions[i] != 0u);
                glm::dvec3 poleWorldD = (i < chainIK.PoleWorldPositionsD.size())
                    ? chainIK.PoleWorldPositionsD[i]
                    : glm::dvec3(0.0);
                glm::quat unusedPoleRot(1.0f, 0.0f, 0.0f, 0.0f);
                const UUID poleUUID = (i < chainIK.PoleEntityUUIDs.size()) ? chainIK.PoleEntityUUIDs[i] : UUID{ 0 };
                const bool resolvedPole = ResolveEntityTargetPose(scene, poleUUID, poleWorldD, unusedPoleRot);
                dst.HasPoleTarget = explicitPole || resolvedPole;
                if (dst.HasPoleTarget) {
                    dst.PoleActorLocalPos = WorldDoubleToActorLocal(poleWorldD, actorWorldPosD, invActorLinearD);
                }
            }
        }

        void ExecuteWorkItem(ProceduralIKWorkItem& item,
                             float dt,
                             const WindField* windField,
                             double windSimTime) {
            if (!item.AC || !item.AC->AnimatorInstance || !item.AC->AnimatorInstance->GetSkeleton()) {
                return;
            }

            item.AC->AnimatorInstance->ApplyPostEvaluationModifier(
                [&](AnimationPose& ioPose, const Skeleton& skeleton, const std::vector<size_t>& evalOrder) -> bool {
                    bool modified = false;

                    if (item.LookAt) {
                        std::string diag;
                        if (AnimationIKSolver::SolveLookAtIK(
                                ioPose, skeleton, evalOrder,
                                item.LookAtTargetLocal, item.LookAtTargetActive,
                                item.LookAt->Config, dt, item.LookAt->RuntimeState, &diag)) {
                            modified = true;
                        }
                        item.LookAt->Diagnostic = std::move(diag);
                    }

                    if (item.HandIK) {
                        std::string diag;
                        if (AnimationIKSolver::SolveHandIK(
                                ioPose, skeleton, evalOrder,
                                item.HandIK->Chains, item.HandTargets,
                                dt, item.HandIK->RuntimeState, &diag)) {
                            modified = true;
                        }
                        item.HandIK->Diagnostic = std::move(diag);
                    }

                    if (item.ChainIK) {
                        std::string diag;
                        if (AnimationIKSolver::SolveChainIK(
                                ioPose, skeleton, evalOrder,
                                item.ChainIK->Chains, item.ChainTargets,
                                dt, item.ChainIK->RuntimeState, &diag)) {
                            modified = true;
                        }
                        item.ChainIK->Diagnostic = std::move(diag);
                    }

                    if (item.SpringBone) {
                        std::string diag;
                        const uint32_t windMask = item.SpringBone->Config.WindLayerMask;
                        SpringBoneSolver::WindSampleFn windFn;
                        if (windField) {
                            windFn = [windField, windSimTime, windMask](const glm::dvec3& worldPosD) -> glm::vec3 {
                                return windField->Sample(glm::vec3(worldPosD), windSimTime, windMask).Velocity;
                            };
                        }
                        if (SpringBoneSolver::Solve(
                                ioPose, skeleton, evalOrder,
                                item.ActorWorldPosD, item.ActorWorldMatrix,
                                item.SpringBone->Config, dt, windFn,
                                item.SpringBone->RuntimeState, &diag)) {
                            modified = true;
                        }
                        item.SpringBone->Diagnostic = std::move(diag);
                    }

                    return modified;
                });
        }

    } // namespace

    void ExecuteWave1ProceduralIKAndSprings(SceneData& scene,
                                            float dt,
                                            bool isRuntime,
                                            bool forceSerial) {
        if (dt <= 1e-6f) {
            return;
        }

        auto& registry = scene.GetRegistry();

        thread_local std::vector<entt::entity> candidates;
        candidates.clear();
        for (auto entityID : registry.view<AnimatorComponent>()) {
            const bool hasLookAt = registry.all_of<LookAtIKComponent>(entityID);
            const bool hasHandIK = registry.all_of<HandIKComponent>(entityID);
            const bool hasChainIK = registry.all_of<ChainIKComponent>(entityID);
            const bool hasSpring = registry.all_of<SpringBoneComponent>(entityID);
            if (!hasLookAt && !hasHandIK && !hasChainIK && !hasSpring) {
                continue;
            }
            candidates.push_back(entityID);
        }
        if (candidates.empty()) {
            return;
        }

        std::sort(candidates.begin(), candidates.end(), [](entt::entity a, entt::entity b) {
            return static_cast<uint32_t>(a) < static_cast<uint32_t>(b);
        });

        thread_local std::vector<ProceduralIKWorkItem> workItems;
        workItems.clear();
        workItems.reserve(candidates.size());

        for (entt::entity entityID : candidates) {
            auto& ac = registry.get<AnimatorComponent>(entityID);
            auto* lookAt = registry.try_get<LookAtIKComponent>(entityID);
            auto* handIK = registry.try_get<HandIKComponent>(entityID);
            auto* chainIK = registry.try_get<ChainIKComponent>(entityID);
            auto* springBone = registry.try_get<SpringBoneComponent>(entityID);

            const bool activeEntity = IsEntityActive(registry, entityID, isRuntime);
            const bool ragdollFull = SceneRagdollBridge::IsEntityDrivenByFullRagdoll(scene, entityID);
            const bool validAnimator = ac.Playing && ac.AnimatorInstance && ac.AnimatorInstance->GetSkeleton();

            if (!activeEntity || ragdollFull || !validAnimator) {
                if (lookAt) {
                    lookAt->RuntimeState.Reset();
                    if (!validAnimator && activeEntity) {
                        lookAt->Diagnostic = "LookAtIK requires AnimatorComponent with a valid Skeleton.";
                    } else {
                        lookAt->Diagnostic.clear();
                    }
                }
                if (handIK) {
                    handIK->RuntimeState.Reset();
                    if (!validAnimator && activeEntity) {
                        handIK->Diagnostic = "HandIK requires AnimatorComponent with a valid Skeleton.";
                    } else {
                        handIK->Diagnostic.clear();
                    }
                }
                if (chainIK) {
                    chainIK->RuntimeState.Reset();
                    if (!validAnimator && activeEntity) {
                        chainIK->Diagnostic = "ChainIK requires AnimatorComponent with a valid Skeleton.";
                    } else {
                        chainIK->Diagnostic.clear();
                    }
                }
                if (springBone) {
                    springBone->RuntimeState.Reset();
                    if (!validAnimator && activeEntity) {
                        springBone->Diagnostic = "SpringBone requires AnimatorComponent with a valid Skeleton.";
                    } else {
                        springBone->Diagnostic.clear();
                    }
                }
                continue;
            }

            const auto prog = ac.AnimatorInstance ? ac.AnimatorInstance->GetCompiledProgram() : nullptr;
            const bool inlineLookAt = prog && prog->HasInlineProceduralStage(InlineProc_LookAtIK);
            const bool inlineHandIK = prog && prog->HasInlineProceduralStage(InlineProc_HandIK);
            const bool inlineChainIK = prog && prog->HasInlineProceduralStage(InlineProc_ChainIK);
            const bool inlineSpring = prog && prog->HasInlineProceduralStage(InlineProc_SpringBones);

            const bool runLookAt = !inlineLookAt && lookAt && lookAt->Enabled && lookAt->Config.Enabled;
            const bool runHandIK = !inlineHandIK && handIK && handIK->Enabled && !handIK->Chains.empty();
            const bool runChainIK = !inlineChainIK && chainIK && chainIK->Enabled && !chainIK->Chains.empty();
            const bool runSpring = !inlineSpring && springBone && springBone->Enabled &&
                                   springBone->Config.Enabled && !springBone->Config.Joints.empty();

            if (lookAt && !inlineLookAt && !runLookAt) {
                lookAt->RuntimeState.Reset();
                lookAt->Diagnostic.clear();
            }
            if (handIK && !inlineHandIK && !runHandIK) {
                handIK->RuntimeState.Reset();
                handIK->Diagnostic.clear();
            }
            if (chainIK && !inlineChainIK && !runChainIK) {
                chainIK->RuntimeState.Reset();
                chainIK->Diagnostic.clear();
            }
            if (springBone && !inlineSpring && !runSpring) {
                springBone->RuntimeState.Reset();
                springBone->Diagnostic.clear();
            }

            if (!runLookAt && !runHandIK && !runChainIK && !runSpring) {
                continue;
            }

            glm::mat4 actorWorld(1.0f);
            const glm::dvec3 actorWorldPosD = ReadSyncedEntityWorldTranslationD(scene, entityID, actorWorld);
            const glm::dmat3 invActorLinearD = ComputeSafeInverseLinearD(actorWorld);
            const glm::quat actorWorldRot = ExtractUnitRotationOrIdentity(actorWorld);
            const glm::quat invActorWorldRot = glm::inverse(actorWorldRot);

            ProceduralIKWorkItem item;
            item.AC = &ac;

            if (runLookAt) {
                item.LookAt = lookAt;
                glm::dvec3 targetWorldD = lookAt->TargetWorldPositionD;
                glm::quat unusedRot(1.0f, 0.0f, 0.0f, 0.0f);
                const bool resolvedEntity = ResolveEntityTargetPose(scene, lookAt->TargetEntityUUID, targetWorldD, unusedRot);
                item.LookAtTargetActive = lookAt->TargetActive || resolvedEntity;
                item.LookAtTargetLocal = WorldDoubleToActorLocal(targetWorldD, actorWorldPosD, invActorLinearD);
            }

            if (runHandIK) {
                item.HandIK = handIK;
                ResolveHandTargetsForEntity(scene, *handIK, actorWorldPosD, invActorLinearD, invActorWorldRot, item.HandTargets);
            }

            if (runChainIK) {
                item.ChainIK = chainIK;
                ResolveChainTargetsForEntity(scene, *chainIK, actorWorldPosD, invActorLinearD, item.ChainTargets);
            }

            if (runSpring) {
                item.SpringBone = springBone;
                item.ActorWorldPosD = actorWorldPosD;
                item.ActorWorldMatrix = actorWorld;
            }

            workItems.push_back(std::move(item));
        }

        const uint32_t itemCount = static_cast<uint32_t>(workItems.size());
        if (itemCount == 0u) {
            return;
        }

        const Scene* runtimeScene = scene.GetRuntimeScene();
        const WindField* windField = runtimeScene ? &runtimeScene->GetWindField() : nullptr;
        const double windSimTime = runtimeScene ? runtimeScene->GetDeterministicSimTimeSeconds() : 0.0;

        if (!forceSerial && itemCount > 1u && JobSystem::IsInitialized() && JobSystem::IsValidSchedulerContext()) {
            ProceduralIKWorkItem* itemsData = workItems.data();
            JobSystem::ParallelFor(itemCount, [itemsData, dt, windField, windSimTime](uint32_t index, uint32_t /*threadNum*/) {
                ExecuteWorkItem(itemsData[index], dt, windField, windSimTime);
            }, 1u);
        } else {
            for (uint32_t i = 0u; i < itemCount; ++i) {
                ExecuteWorkItem(workItems[i], dt, windField, windSimTime);
            }
        }
    }

    AnimationIKSolver::ContactTraceFn MakeFootContactTraceFn(const PhysicsScene* physicsScene,
                                                              const std::vector<PhysicsBodyHandle>* ignoredBodies) {
        if (!physicsScene) {
            return {};
        }
        return [physicsScene, ignoredBodies](const TwoBoneIKChainConfig& chain,
                                             const glm::vec3& rayOriginWorld,
                                             const glm::vec3& rayDirWorld,
                                             float maxDistance,
                                             FootContactSample& outSample) -> bool {
            PhysicsQueryFilter footFilter;
            footFilter.TriggerMode = QueryTriggerMode::Ignore;
            if (ignoredBodies) {
                footFilter.IgnoreBodies = *ignoredBodies;
            }
            RayCastHit hit{};
            const bool hasHit = chain.SphereRadius > 1e-4f
                ? physicsScene->SphereCast(rayOriginWorld, chain.SphereRadius, rayDirWorld, maxDistance, hit, footFilter)
                : physicsScene->CastRay(rayOriginWorld, rayDirWorld, maxDistance, hit, footFilter);
            if (!hasHit) {
                return false;
            }
            outSample.HasHit = true;
            outSample.ContactWorldPoint = hit.Position;
            outSample.ContactWorldNormal = glm::length(hit.Normal) > 1e-5f
                ? glm::normalize(hit.Normal)
                : glm::vec3(0.0f, 1.0f, 0.0f);
            return true;
        };
    }

    void PrepareInlinePoseEvalBundles(SceneData& scene,
                                      const PhysicsScene* physicsScene,
                                      float dt,
                                      bool isRuntime,
                                      const std::vector<entt::entity>& playableActors,
                                      std::vector<InlinePoseContextBundle>& outBundles) {
        outBundles.clear();
        auto& registry = scene.GetRegistry();

        bool anyInline = false;
        for (entt::entity entityID : playableActors) {
            const auto& ac = registry.get<AnimatorComponent>(entityID);
            const auto prog = ac.AnimatorInstance ? ac.AnimatorInstance->GetCompiledProgram() : nullptr;
            if (prog && (prog->HasInlineProceduralOps() || !prog->RigGraphs.empty())) {
                anyInline = true;
                break;
            }
        }
        if (!anyInline) {
            return;
        }

        // Pre-allocate exact capacity up front so span/pointer captures inside each bundle remain stable.
        outBundles.resize(playableActors.size());
        const Scene* runtimeScene = scene.GetRuntimeScene();
        const WindField* windField = runtimeScene ? &runtimeScene->GetWindField() : nullptr;
        const double windSimTime = runtimeScene ? runtimeScene->GetDeterministicSimTimeSeconds() : 0.0;

        for (size_t idx = 0u; idx < playableActors.size(); ++idx) {
            const entt::entity entityID = playableActors[idx];
            auto& ac = registry.get<AnimatorComponent>(entityID);
            const auto prog = ac.AnimatorInstance ? ac.AnimatorInstance->GetCompiledProgram() : nullptr;
            const bool hasRigGraphs = prog && !prog->RigGraphs.empty();
            if (!prog || (!prog->HasInlineProceduralOps() && !hasRigGraphs) ||
                !IsEntityActive(registry, entityID, isRuntime) ||
                SceneRagdollBridge::IsEntityDrivenByFullRagdoll(scene, entityID)) {
                continue;
            }

            InlinePoseContextBundle& bundle = outBundles[idx];
            bundle.Active = true;
            bundle.Context.FixedDt = dt;
            bundle.Context.WorldTimeSeconds = windSimTime;

            glm::mat4 actorWorld(1.0f);
            const glm::dvec3 actorWorldPosD = ReadSyncedEntityWorldTranslationD(scene, entityID, actorWorld);
            const glm::dmat3 invActorLinearD = ComputeSafeInverseLinearD(actorWorld);
            const glm::quat actorWorldRot = ExtractUnitRotationOrIdentity(actorWorld);
            const glm::quat invActorWorldRot = glm::inverse(actorWorldRot);

            bundle.Context.ActorWorldPosD = actorWorldPosD;
            bundle.Context.ActorWorldMatrix = actorWorld;

            if (hasRigGraphs) {
                const auto& primaryRig = prog->RigGraphs.front();
                if (primaryRig) {
                    if (!primaryRig->Controls.empty()) {
                        if (ac.RigControlOverrides.Values.size() != primaryRig->Controls.size()) {
                            ac.RigControlOverrides.InitializeFromProgram(*primaryRig);
                        }
                        if (ac.RigControlStateDirty) {
                            if (ac.PendingRigControlResetAll) {
                                ac.RigControlOverrides.ResetToDefaults(*primaryRig);
                                ac.PendingRigControlResetAll = false;
                            }
                            for (const auto& name : ac.PendingRigControlResets) {
                                ac.RigControlOverrides.ResetControl(*primaryRig, name);
                            }
                            ac.PendingRigControlResets.clear();
                            for (const auto& [name, xf] : ac.PendingRigControlTransforms) {
                                ac.RigControlOverrides.SetTransform(*primaryRig, name, xf, true);
                            }
                            for (const auto& [name, val] : ac.PendingRigControlScalars) {
                                ac.RigControlOverrides.SetScalar(*primaryRig, name, val, true);
                            }
                            for (const auto& [name, bVal] : ac.PendingRigControlBools) {
                                ac.RigControlOverrides.SetBool(*primaryRig, name, bVal);
                            }
                            ac.RigControlStateDirty = false;
                        }
                        bundle.Context.RigControlState = &ac.RigControlOverrides;
                    }

                    // Bind WorldTrace callback for ground/ramp/step adaptation
                    bool needsWorldTrace = false;
                    bool needsSceneLookup = false;
                    for (const auto& rgOp : primaryRig->Ops) {
                        if (rgOp.OpCode == RigGraphOpCode::WorldTrace) needsWorldTrace = true;
                        else if (rgOp.OpCode == RigGraphOpCode::ReadSceneEntity && !rgOp.TargetName.empty()) {
                            needsSceneLookup = true;
                        }
                    }

                    if (needsWorldTrace && physicsScene) {
                        if (bundle.IgnoredBodies.empty()) {
                            ScenePhysicsQueries::CollectHierarchyBodies(scene, entityID, bundle.IgnoredBodies, false, true);
                        }
                        const auto* ignoredPtr = &bundle.IgnoredBodies;
                        bundle.Context.RigWorldTrace = [physicsScene, ignoredPtr](
                                const glm::vec3& startWorld,
                                const glm::vec3& dirWorld,
                                float maxDistance,
                                float sphereRadius,
                                RigWorldTraceHit& outHit) -> bool {
                            PhysicsQueryFilter filter;
                            filter.TriggerMode = QueryTriggerMode::Ignore;
                            if (ignoredPtr) filter.IgnoreBodies = *ignoredPtr;
                            RayCastHit hit{};
                            const bool hasHit = (sphereRadius > 1e-4f)
                                ? physicsScene->SphereCast(startWorld, sphereRadius, dirWorld, maxDistance, hit, filter)
                                : physicsScene->CastRay(startWorld, dirWorld, maxDistance, hit, filter);
                            if (!hasHit) return false;
                            outHit.Hit = true;
                            outHit.PositionWorld = hit.Position;
                            outHit.NormalWorld = (glm::length(hit.Normal) > 1e-5f)
                                ? glm::normalize(hit.Normal)
                                : glm::vec3(0.0f, 1.0f, 0.0f);
                            outHit.Distance = hit.Distance;
                            return true;
                        };
                    }

                    if (needsSceneLookup) {
                        bundle.RigEntityTargets.clear();
                        const glm::mat4 invActorWorld = glm::inverse(actorWorld);
                        auto tagView = registry.view<TagComponent, TransformComponent>();
                        for (const auto& rgOp : primaryRig->Ops) {
                            if (rgOp.OpCode != RigGraphOpCode::ReadSceneEntity || rgOp.TargetName.empty()) continue;
                            bool alreadyAdded = false;
                            for (const auto& [k, _] : bundle.RigEntityTargets) {
                                if (k == rgOp.TargetName) { alreadyAdded = true; break; }
                            }
                            if (alreadyAdded) continue;
                            for (auto candidate : tagView) {
                                if (candidate == entityID) continue;
                                if (tagView.get<TagComponent>(candidate).Tag == rgOp.TargetName) {
                                    glm::mat4 entWorld(1.0f);
                                    ReadSyncedEntityWorldTranslationD(scene, candidate, entWorld);
                                    const glm::mat4 modelMat = invActorWorld * entWorld;
                                    BoneTransform xf = BoneTransform::FromMatrix(modelMat);
                                    bundle.RigEntityTargets.emplace_back(rgOp.TargetName, xf);
                                    break;
                                }
                            }
                        }
                        if (!bundle.RigEntityTargets.empty()) {
                            const auto* targetsPtr = &bundle.RigEntityTargets;
                            bundle.Context.RigSceneEntityLookup = [targetsPtr](
                                    std::string_view tagOrName, BoneTransform& outXf) -> bool {
                                for (const auto& [k, xf] : *targetsPtr) {
                                    if (k == tagOrName) {
                                        outXf = xf;
                                        return true;
                                    }
                                }
                                return false;
                            };
                        }
                    }
                }
            }

            if (prog->HasInlineProceduralStage(InlineProc_LocomotionWarping) ||
                prog->HasInlineProceduralStage(InlineProc_OffsetRootBone)) {
                if (auto* lw = registry.try_get<LocomotionWarpingComponent>(entityID); lw && lw->Enabled) {
                    glm::vec3 velWorld(0.0f);
                    bool isGrounded = true;
                    if (lw->UseExplicitVelocityOverride) {
                        velWorld = lw->ExplicitGroundVelocityWorld;
                    } else if (const auto* cc = registry.try_get<CharacterControllerComponent>(entityID)) {
                        velWorld = cc->Velocity;
                        isGrounded = cc->IsGrounded;
                    } else if (const auto* nav = registry.try_get<NavAgentComponent>(entityID);
                               nav && !nav->DormantDetached && nav->LastState.Active) {
                        velWorld = nav->LastState.Velocity;
                    } else if (lw->RuntimeState.Initialized && dt > 1e-6f) {
                        velWorld = glm::vec3((actorWorldPosD - lw->RuntimeState.PrevActorWorldPosD) / static_cast<double>(dt));
                    } else if (lw->OffsetRootState.Initialized && dt > 1e-6f) {
                        velWorld = glm::vec3((actorWorldPosD - lw->OffsetRootState.PrevActorWorldPosD) / static_cast<double>(dt));
                    }
                    bundle.Context.GroundVelocityWorld = velWorld;
                    bundle.Context.IsGrounded = isGrounded;
                    if (prog->HasInlineProceduralStage(InlineProc_LocomotionWarping) && lw->Config.Enabled) {
                        bundle.Context.LocomotionWarpConfig = &lw->Config;
                        bundle.Context.LocomotionWarpState = &lw->RuntimeState;
                        bundle.Context.LocomotionWarpDiagnostic = &lw->Diagnostic;
                    }
                    if (prog->HasInlineProceduralStage(InlineProc_OffsetRootBone) && lw->OffsetRootConfig.Enabled) {
                        bundle.Context.OffsetRootConfig = &lw->OffsetRootConfig;
                        bundle.Context.OffsetRootState = &lw->OffsetRootState;
                        bundle.Context.OffsetRootDiagnostic = &lw->OffsetRootDiagnostic;
                        if (const auto* cc = registry.try_get<CharacterControllerComponent>(entityID); cc && cc->ConsumeRootMotion) {
                            bundle.Context.HasRootMotionOverride = true;
                            if (cc->LastConsumedRootMotion.Valid) {
                                bundle.Context.RootMotionLocalTranslation = cc->LastConsumedRootMotion.LocalTranslation;
                                bundle.Context.RootMotionYawRadians = cc->LastConsumedRootMotion.YawDeltaRadians;
                            } else {
                                bundle.Context.RootMotionLocalTranslation = glm::vec3(0.0f);
                                bundle.Context.RootMotionYawRadians = 0.0f;
                            }
                        }
                    }
                }
            }

            if (prog->HasInlineProceduralStage(InlineProc_FootIK)) {
                if (auto* ik = registry.try_get<FootIKComponent>(entityID)) {
                    if (ik->Enabled && ik->Config.Enabled && physicsScene) {
                        ScenePhysicsQueries::CollectHierarchyBodies(scene, entityID, bundle.IgnoredBodies, false, true);
                        for (BodyID extra : ik->AdditionalIgnoredBodies) {
                            if (!extra.IsInvalid()) {
                                const PhysicsBodyHandle h = FromJoltBodyID(extra);
                                if (std::find(bundle.IgnoredBodies.begin(), bundle.IgnoredBodies.end(), h) == bundle.IgnoredBodies.end()) {
                                    bundle.IgnoredBodies.push_back(h);
                                }
                            }
                        }
                        bundle.Context.FootIK = &ik->Config;
                        bundle.Context.FootIKState = &ik->RuntimeState;
                        bundle.Context.FootContactTraceFn = MakeFootContactTraceFn(physicsScene, &bundle.IgnoredBodies);
                        bundle.Context.FootIKDiagnostic = &ik->Diagnostic;
                    } else {
                        ik->RuntimeState.Reset();
                        ik->Diagnostic.clear();
                    }
                }
            }

            if (prog->HasInlineProceduralStage(InlineProc_LookAtIK)) {
                if (auto* lookAt = registry.try_get<LookAtIKComponent>(entityID); lookAt && lookAt->Enabled && lookAt->Config.Enabled) {
                    glm::dvec3 targetWorldD = lookAt->TargetWorldPositionD;
                    glm::quat unusedRot(1.0f, 0.0f, 0.0f, 0.0f);
                    const bool resolvedEntity = ResolveEntityTargetPose(scene, lookAt->TargetEntityUUID, targetWorldD, unusedRot);
                    bundle.Context.LookAtTargetActive = lookAt->TargetActive || resolvedEntity;
                    bundle.Context.LookAtTargetLocal = WorldDoubleToActorLocal(targetWorldD, actorWorldPosD, invActorLinearD);
                    bundle.Context.LookAtIK = &lookAt->Config;
                    bundle.Context.LookAtIKState = &lookAt->RuntimeState;
                    bundle.Context.LookAtIKDiagnostic = &lookAt->Diagnostic;
                }
            }

            if (prog->HasInlineProceduralStage(InlineProc_HandIK)) {
                if (auto* handIK = registry.try_get<HandIKComponent>(entityID); handIK && handIK->Enabled && !handIK->Chains.empty()) {
                    ResolveHandTargetsForEntity(scene, *handIK, actorWorldPosD, invActorLinearD, invActorWorldRot, bundle.HandTargets);
                    bundle.Context.HandIKChains = handIK->Chains;
                    bundle.Context.HandIKTargets = bundle.HandTargets;
                    bundle.Context.HandIKState = &handIK->RuntimeState;
                    bundle.Context.HandIKDiagnostic = &handIK->Diagnostic;
                }
            }

            if (prog->HasInlineProceduralStage(InlineProc_ChainIK)) {
                if (auto* chainIK = registry.try_get<ChainIKComponent>(entityID); chainIK && chainIK->Enabled && !chainIK->Chains.empty()) {
                    ResolveChainTargetsForEntity(scene, *chainIK, actorWorldPosD, invActorLinearD, bundle.ChainTargets);
                    bundle.Context.ChainIKChains = chainIK->Chains;
                    bundle.Context.ChainIKTargets = bundle.ChainTargets;
                    bundle.Context.ChainIKState = &chainIK->RuntimeState;
                    bundle.Context.ChainIKDiagnostic = &chainIK->Diagnostic;
                }
            }

            if (prog->HasInlineProceduralStage(InlineProc_SpringBones)) {
                if (auto* spring = registry.try_get<SpringBoneComponent>(entityID);
                    spring && spring->Enabled && spring->Config.Enabled && !spring->Config.Joints.empty()) {
                    bundle.Context.SpringBone = &spring->Config;
                    bundle.Context.SpringBoneState = &spring->RuntimeState;
                    bundle.Context.SpringBoneDiagnostic = &spring->Diagnostic;
                    if (windField) {
                        const uint32_t windMask = spring->Config.WindLayerMask;
                        bundle.Context.WindSampleFn = [windField, windSimTime, windMask](const glm::dvec3& worldPosD) -> glm::vec3 {
                            return windField->Sample(glm::vec3(worldPosD), windSimTime, windMask).Velocity;
                        };
                    }
                }
            }
        }
    }

} // namespace Kite::SceneAnimationDetail
