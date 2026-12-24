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

#include <Kite/SceneAudioBridge.hpp>

#include <Kite/AnimationComponents.hpp>
#include <Kite/AudioAcoustics.hpp>
#include <Kite/AudioComponents.hpp>
#include <Kite/AudioEngine.hpp>
#include <Kite/CharacterController.hpp>
#include <Kite/Components.hpp>
#include <Kite/Entity.hpp>
#include <Kite/PhysicsComponents.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/SceneData.hpp>
#include <Kite/ScenePhysicsQueries.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace Kite {
    namespace {

        glm::vec3 ResolveVel(const SceneData& scene, entt::entity startEntity, const PhysicsScene* physicsScene) {
            const auto& registry = scene.GetRegistry();
            entt::entity cur = startEntity;
            for (int depth = 0; depth < 32 && cur != entt::null && registry.valid(cur); ++depth) {
                if (physicsScene && registry.all_of<RigidBody3D>(cur)) {
                    const auto& rb = registry.get<RigidBody3D>(cur);
                    if (!rb.RuntimeBodyID.IsInvalid() && physicsScene->IsBodyValid(rb.RuntimeBodyID)) {
                        return physicsScene->GetLinearVelocity(rb.RuntimeBodyID);
                    }
                }
                if (registry.all_of<CharacterControllerComponent>(cur)) {
                    const auto& ccc = registry.get<CharacterControllerComponent>(cur);
                    if (ccc.RuntimeController) return ccc.RuntimeController->GetLinearVelocity();
                    if (glm::dot(ccc.Velocity, ccc.Velocity) > 1e-8f) return ccc.Velocity;
                }
                const auto* hc = registry.try_get<HierarchyComponent>(cur);
                if (!hc) break;
                cur = hc->Parent;
            }
            return glm::vec3(0.0f);
        }

        float ResolveClipDuration(const AudioSourceComponent& asc) {
            if (asc.Source && asc.Source->GetClip() && asc.Source->GetClip()->GetLengthSeconds() > 1e-4f) {
                return asc.Source->GetClip()->GetLengthSeconds();
            }
            return std::max(0.0f, asc.VirtualDurationFallbackSeconds);
        }

    } // namespace

    BlendedReverbState SceneAudioBridge::EvaluateAndApplyReverbZones(SceneData& scene,
                                                                     const glm::vec3& listenerPos,
                                                                     bool hasListener) {
        if (!hasListener) return {};
        auto& registry = scene.GetRegistry();
        const bool isRuntime = scene.IsRuntimeSimulationActive();

        std::vector<ReverbZoneSampleInput> inputs;
        auto view = registry.view<ReverbZoneComponent, TransformComponent>();
        for (auto entityID : view) {
            if (!IsEntityActive(registry, entityID, isRuntime)) continue;
            const auto& rz = view.get<ReverbZoneComponent>(entityID);
            if (!rz.Enabled) continue;

            const glm::mat4 worldMat = scene.GetWorldTransform(entityID);
            const glm::mat4 invWorld = glm::inverse(worldMat);
            const glm::vec3 localPt = glm::vec3(invWorld * glm::vec4(listenerPos, 1.0f));

            ReverbZoneSampleInput in{};
            in.IsSphere = (rz.Shape == ReverbZoneShape::Sphere);
            in.LocalPoint = localPt;
            in.HalfExtents = rz.HalfExtents;
            in.Radius = rz.Radius;
            in.FadeDistance = rz.FadeDistance;
            in.Priority = rz.Priority;
            in.WetMix = rz.WetMix;
            in.DecaySeconds = rz.DecaySeconds;
            in.HfDamping = rz.HfDamping;
            in.TargetBus = rz.TargetBus.empty() ? std::string("SFX") : rz.TargetBus;
            inputs.push_back(std::move(in));
        }

        BlendedReverbState blended = AudioAcoustics::BlendReverbZones(inputs);
        if (AudioEngine::IsInitialized()) {
            const std::string bus = blended.TargetBus.empty() ? std::string("SFX") : blended.TargetBus;
            if (blended.Active) {
                AudioEngine::GetBusGraph().SetBusReverb(bus, blended.WetMix, blended.DecaySeconds, blended.HfDamping);
            } else {
                AudioEngine::GetBusGraph().SetBusReverb("SFX", 0.0f, 1.2f, 0.5f);
            }
        }
        return blended;
    }

    void SceneAudioBridge::UpdateBudgetedOcclusionAndObstruction(SceneData& scene,
                                                                   PhysicsScene* physicsScene,
                                                                   const glm::vec3& listenerPos,
                                                                   bool hasListener,
                                                                   entt::entity listenerHandle,
                                                                   const std::vector<entt::entity>& candidates,
                                                                   const std::vector<glm::vec3>& candidatePositions,
                                                                   const SceneAudioOcclusionSettings& settings,
                                                                   float dt,
                                                                   size_t& ioCursor,
                                                                   u32& outQueryCount) {
        auto& registry = scene.GetRegistry();
        outQueryCount = 0u;

        if (physicsScene && hasListener && !candidates.empty() && settings.MaxOcclusionQueriesPerTick > 0u) {
            const size_t total = candidates.size();
            std::vector<PhysicsBodyHandle> ignoredBodies;
            if (listenerHandle != entt::null) {
                ScenePhysicsQueries::CollectHierarchyBodies(scene, listenerHandle, ignoredBodies, true, true);
            }
            const size_t baseIgnoredCount = ignoredBodies.size();

            u32 remainingBudget = settings.MaxOcclusionQueriesPerTick;
            size_t processed = 0;
            for (; processed < total && remainingBudget > 0u; ++processed) {
                const size_t idx = (ioCursor + processed) % total;
                const entt::entity srcEntity = candidates[idx];
                auto& asc = registry.get<AudioSourceComponent>(srcEntity);
                const glm::vec3 srcPos = candidatePositions[idx];
                const glm::vec3 delta = srcPos - listenerPos;
                const float dist = glm::length(delta);

                if (dist <= 0.05f || dist > asc.MaxDistance) {
                    asc.IsOccluded = false;
                    asc.OcclusionAmount = 0.0f;
                    continue;
                }

                ignoredBodies.resize(baseIgnoredCount);
                ScenePhysicsQueries::CollectHierarchyBodies(scene, srcEntity, ignoredBodies, true, true);

                SceneQueryFilter occFilter;
                occFilter.LayerMask = asc.OcclusionLayerMask;
                occFilter.TriggerMode = SceneQueryTriggerMode::Ignore;
                occFilter.IgnoreBodies = ignoredBodies;

                const glm::vec3 dir = delta * (1.0f / dist);
                const float traceLen = std::max(0.01f, dist - 0.03f);

                // Primary center ray (direct occlusion)
                const bool centerHit = ScenePhysicsQueries::RaycastAny(scene, physicsScene, listenerPos, dir, traceLen, occFilter);
                --remainingBudget;
                ++outQueryCount;

                int hitCount = centerHit ? 1 : 0;
                int rayCount = 1;

                // Optional lateral offset obstruction rays if budget allows
                if (asc.UseObstructionRays && remainingBudget >= 2u && settings.ObstructionRayOffset > 1e-3f) {
                    const glm::vec3 upRef = (std::fabs(dir.y) < 0.9f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
                    const glm::vec3 side = glm::normalize(glm::cross(dir, upRef)) * settings.ObstructionRayOffset;
                    const bool leftHit = ScenePhysicsQueries::RaycastAny(scene, physicsScene, listenerPos - side, dir, traceLen, occFilter);
                    const bool rightHit = ScenePhysicsQueries::RaycastAny(scene, physicsScene, listenerPos + side, dir, traceLen, occFilter);
                    remainingBudget -= 2u;
                    outQueryCount += 2u;
                    hitCount += (leftHit ? 1 : 0) + (rightHit ? 1 : 0);
                    rayCount += 2;
                }

                asc.OcclusionAmount = static_cast<float>(hitCount) / static_cast<float>(rayCount);
                asc.IsOccluded = centerHit;
            }
            ioCursor = (ioCursor + processed) % total;
        }

        for (entt::entity srcEntity : candidates) {
            auto& asc = registry.get<AudioSourceComponent>(srcEntity);
            AudioAcoustics::SmoothOcclusion(
                asc.OcclusionAmount,
                asc.OcclusionGain,
                asc.OcclusionLpfHz,
                asc.OcclusionSmoothing,
                dt,
                asc.CurrentOcclusionFactor,
                asc.CurrentOcclusionLpfHz);
            if (asc.Source) {
                asc.Source->SetVolume(asc.Volume * asc.CurrentOcclusionFactor * asc.CurrentWindVolumeFactor);
                asc.Source->SetLowPassCutoffHz(asc.CurrentOcclusionLpfHz);
            }
        }
    }

    void SceneAudioBridge::UpdateVirtualizationAndDoppler(SceneData& scene,
                                                          const glm::vec3& listenerPos,
                                                          const glm::vec3& listenerVel,
                                                          bool hasListener,
                                                          PhysicsScene* physicsScene,
                                                          float dt) {
        auto& registry = scene.GetRegistry();
        const bool isRuntime = scene.IsRuntimeSimulationActive();
        const float globalDoppler = AudioEngine::GetGlobalDopplerFactor();

        auto view = registry.view<AudioSourceComponent, TransformComponent>();
        for (auto entityID : view) {
            if (!IsEntityActive(registry, entityID, isRuntime)) continue;
            auto& asc = view.get<AudioSourceComponent>(entityID);
            if (!asc.Spatialized) continue;

            const glm::mat4 worldMat = scene.GetWorldTransform(entityID);
            const glm::vec3 srcPos = glm::vec3(worldMat[3]);
            const glm::vec3 srcVel = ResolveVel(scene, entityID, physicsScene);
            const float dist = hasListener ? glm::length(srcPos - listenerPos) : 0.0f;

            // 1. Velocity-based Doppler pitch shift
            if (hasListener && asc.DopplerFactor > 0.0f && globalDoppler > 0.0f) {
                asc.CurrentDopplerPitch = AudioAcoustics::ComputeDopplerPitch(
                    listenerPos, listenerVel, srcPos, srcVel, asc.DopplerFactor * globalDoppler);
            } else {
                asc.CurrentDopplerPitch = 1.0f;
            }

            // 2. M22 Voice Virtualization with hysteresis & dormancy
            if (asc.VirtualizeWhenOutOfRange) {
                const bool outOfRange = hasListener && (dist > asc.MaxDistance * 1.05f);
                const bool shouldVirtualize = outOfRange || asc.IsDormantAudio;
                const bool canResume = !asc.IsDormantAudio && (!hasListener || dist <= asc.MaxDistance);

                if (shouldVirtualize && !asc.IsVirtualized) {
                    if (asc.Source) {
                        const float cursor = asc.Source->GetCursorSeconds();
                        if (cursor > 0.0f) asc.VirtualPlayheadSeconds = cursor;
                        asc.Source->Stop();
                        asc.Source.reset();
                    }
                    asc.IsVirtualized = true;
                } else if (asc.IsVirtualized && canResume) {
                    asc.IsVirtualized = false;
                    if (!asc.AssetPath.empty() && (asc.PlayOnAwake || asc.VirtualPlayheadSeconds > 0.0f)) {
                        asc.InitSource();
                        if (asc.Source) {
                            asc.Source->SetPosition(srcPos);
                            asc.Source->SetVelocity(srcVel);
                            asc.Source->SetCursorSeconds(asc.VirtualPlayheadSeconds);
                            asc.Source->Play();
                        }
                    }
                }

                if (asc.IsVirtualized) {
                    const float duration = ResolveClipDuration(asc);
                    const bool alive = AudioAcoustics::AdvanceVirtualPlayhead(
                        dt, asc.Pitch, duration, asc.Loop, asc.VirtualPlayheadSeconds);
                    if (!alive) {
                        asc.VirtualPlayheadSeconds = 0.0f;
                    }
                }
            }

            if (asc.Source) {
                asc.Source->SetPitch(asc.Pitch * asc.CurrentWindPitchFactor * asc.CurrentDopplerPitch);
            }
        }
    }

} // namespace Kite
