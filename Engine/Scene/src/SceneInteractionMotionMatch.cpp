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

#include <Kite/AnimationComponents.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/Components.hpp>
#include <Kite/Entity.hpp>
#include <Kite/PoseSearchInteraction.hpp>
#include <Kite/PropertyReflection.hpp>
#include <Kite/ReflectedComponentCodec.hpp>

#include <algorithm>
#include <cmath>

namespace Kite::SceneAnimationDetail {
namespace {

    glm::vec2 NormalizeXZSafe(const glm::vec2& v, const glm::vec2& fallback = glm::vec2(0.0f, 1.0f)) noexcept {
        const float lenSq = glm::dot(v, v);
        if (lenSq < 1e-8f || !std::isfinite(lenSq)) {
            return fallback;
        }
        return v / std::sqrt(lenSq);
    }

    // Matches PoseSearchInteraction::RotateXZ: +Z = forward, +X = right = (fwd.y, -fwd.x).
    glm::vec2 WorldXZToLocalXZ(const glm::vec2& worldVecXZ, const glm::vec2& frameFwdXZ) noexcept {
        const glm::vec2 right(frameFwdXZ.y, -frameFwdXZ.x);
        return glm::vec2(glm::dot(worldVecXZ, right), glm::dot(worldVecXZ, frameFwdXZ));
    }

    glm::vec3 WorldVecToLocalVec(const glm::vec3& worldVec, const glm::vec2& frameFwdXZ) noexcept {
        const glm::vec2 localXZ = WorldXZToLocalXZ(glm::vec2(worldVec.x, worldVec.z), frameFwdXZ);
        return glm::vec3(localXZ.x, worldVec.y, localXZ.y);
    }

    glm::vec3 LocalPosToWorldPos(const glm::vec3& origin, const glm::vec3& localPos, const glm::vec2& frameFwdXZ) noexcept {
        const glm::vec2 right(frameFwdXZ.y, -frameFwdXZ.x);
        const glm::vec2 worldXZ = right * localPos.x + frameFwdXZ * localPos.z;
        return glm::vec3(origin.x + worldXZ.x, origin.y + localPos.y, origin.z + worldXZ.y);
    }

    glm::quat ExtractYawQuatFromFwdXZ(const glm::vec2& fwdXZ) noexcept {
        const float yaw = std::atan2(fwdXZ.x, fwdXZ.y);
        return glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f));
    }

} // namespace

    void RegisterInteractionMotionMatchCodec(ComponentCodecRegistry& codecs) {
        TypeDescriptor desc;
        desc.TypeName = "InteractionMotionMatchComponent";
        desc.DisplayName = "Interaction Motion Match";
        desc.Category = "Animation";
        desc.Tier = ReflectionTier::HookedReflected;
        desc.Properties = {
            MakeProperty<InteractionMotionMatchComponent, &InteractionMotionMatchComponent::Enabled>(
                "Enabled", PropertyType::Bool),
            MakeProperty<InteractionMotionMatchComponent, &InteractionMotionMatchComponent::IsInitiator>(
                "IsInitiator", PropertyType::Bool),
            MakeProperty<InteractionMotionMatchComponent, &InteractionMotionMatchComponent::InteractionDatabasePath>(
                "InteractionDatabasePath", PropertyType::String),
            MakeProperty<InteractionMotionMatchComponent, &InteractionMotionMatchComponent::PartnerEntityUUID>(
                "PartnerEntityUUID", PropertyType::EntityUUID, kDefaultPropertyFlags | PropertyFlags::EntityRef),
            MakeProperty<InteractionMotionMatchComponent, &InteractionMotionMatchComponent::TriggerDistance>(
                "TriggerDistance", PropertyType::Float),
            MakeProperty<InteractionMotionMatchComponent, &InteractionMotionMatchComponent::TriggerIntervalSeconds>(
                "TriggerIntervalSeconds", PropertyType::Float),
            MakeProperty<InteractionMotionMatchComponent, &InteractionMotionMatchComponent::BlendSeconds>(
                "BlendSeconds", PropertyType::Float),
            MakeProperty<InteractionMotionMatchComponent, &InteractionMotionMatchComponent::UpdateWarpTargets>(
                "UpdateWarpTargets", PropertyType::Bool),
            MakeProperty<InteractionMotionMatchComponent, &InteractionMotionMatchComponent::WarpTargetName>(
                "WarpTargetName", PropertyType::String),
            MakeProperty<InteractionMotionMatchComponent, &InteractionMotionMatchComponent::LoopClip>(
                "LoopClip", PropertyType::Bool),
            MakeProperty<InteractionMotionMatchComponent, &InteractionMotionMatchComponent::ContinuingBias>(
                "ContinuingBias", PropertyType::Float),
        };
        desc.PostCopyFn = [](const ComponentCopyContext&, void* dstComponent) {
            static_cast<InteractionMotionMatchComponent*>(dstComponent)->Reset();
        };
        RegisterReflectedCodec<InteractionMotionMatchComponent>(codecs, std::move(desc));
    }

    void UpdateInteractionMotionMatching(SceneData& scene, float dt) {
        auto& registry = scene.GetRegistry();
        const bool isRuntime = scene.IsRuntimeSimulationActive();
        const float clampedDt = (std::isfinite(dt) && dt > 0.0f) ? dt : 0.0f;

        auto view = registry.view<InteractionMotionMatchComponent, TransformComponent>();
        for (auto entityA : view) {
            auto& compA = view.get<InteractionMotionMatchComponent>(entityA);
            if (!compA.Enabled || !compA.IsInitiator || !IsEntityActive(registry, entityA, isRuntime)) {
                continue;
            }
            if (static_cast<uint64_t>(compA.PartnerEntityUUID) == 0u || compA.InteractionDatabasePath.empty()) {
                continue;
            }

            Entity partnerEnt = scene.GetEntityByUUID(compA.PartnerEntityUUID);
            if (!partnerEnt || partnerEnt.GetSceneData() != &scene) {
                continue;
            }
            const entt::entity entityB = static_cast<entt::entity>(partnerEnt);
            if (!registry.valid(entityB) || !registry.all_of<TransformComponent>(entityB)) {
                continue;
            }

            // Lazy-load and cache database only when path changes (zero steady-state allocations).
            if (compA.CachedDatabasePath != compA.InteractionDatabasePath) {
                compA.CachedDatabasePath = compA.InteractionDatabasePath;
                compA.CachedDatabase.reset();
                compA.Diagnostic.clear();
                compA.CachedDatabase = LoadPoseSearchInteractionDatabaseResource(
                    compA.InteractionDatabasePath, "", &compA.Diagnostic);
            }
            const PoseSearchInteractionDatabase* db = compA.CachedDatabase.get();
            if (!db || db->GetSampleCount() == 0u) {
                continue;
            }

            const auto& tcA = view.get<TransformComponent>(entityA);
            const auto& tcB = registry.get<TransformComponent>(entityB);
            const glm::vec3 deltaWorld = tcB.Translation - tcA.Translation;
            const float dist = glm::length(deltaWorld);

            if (compA.Active) {
                compA.SharedTime += clampedDt;
            }
            compA.QueryAccumSeconds += clampedDt;

            const bool shouldQuery =
                (!compA.Active && dist <= std::max(0.0f, compA.TriggerDistance)) ||
                (compA.Active && compA.TriggerIntervalSeconds > 0.0f &&
                 compA.QueryAccumSeconds >= compA.TriggerIntervalSeconds);

            auto* compB = registry.try_get<InteractionMotionMatchComponent>(entityB);
            if (!shouldQuery) {
                if (compB && compA.Active) {
                    compB->Active = true;
                    compB->ActivePairIndex = compA.ActivePairIndex;
                    compB->SharedTime = compA.SharedTime;
                }
                continue;
            }
            compA.QueryAccumSeconds = 0.0f;

            const glm::vec3 fwdA3 = tcA.Rotation * glm::vec3(0.0f, 0.0f, 1.0f);
            const glm::vec2 fwdAXZ = NormalizeXZSafe(glm::vec2(fwdA3.x, fwdA3.z), glm::vec2(0.0f, 1.0f));
            const glm::vec3 fwdB3 = tcB.Rotation * glm::vec3(0.0f, 0.0f, 1.0f);
            const glm::vec2 fwdBXZ = NormalizeXZSafe(glm::vec2(fwdB3.x, fwdB3.z), glm::vec2(0.0f, -1.0f));

            PoseSearchInteractionQuery query{};
            query.ActorBRelativePos = WorldVecToLocalVec(deltaWorld, fwdAXZ);
            query.ActorBRelativeHeadingXZ = NormalizeXZSafe(WorldXZToLocalXZ(fwdBXZ, fwdAXZ), glm::vec2(0.0f, -1.0f));
            if (const auto* trajA = registry.try_get<MotionTrajectoryComponent>(entityA)) {
                query.ActorAVelocityLocal = WorldVecToLocalVec(trajA->CurrentHorizontalVelocity, fwdAXZ);
            }
            if (const auto* trajB = registry.try_get<MotionTrajectoryComponent>(entityB)) {
                query.ActorBVelocityLocal = WorldVecToLocalVec(trajB->CurrentHorizontalVelocity, fwdAXZ);
            }

            const PoseSearchInteractionResult res = db->QuerySynchronized(
                query,
                compA.Active ? compA.ActivePairIndex : UINT32_MAX,
                compA.SharedTime,
                compA.ContinuingBias);
            if (!res.Valid) {
                continue;
            }

            const bool needsSync =
                !compA.Active ||
                (res.PairIndex != compA.ActivePairIndex) ||
                (std::abs(res.SharedTime - compA.SharedTime) > 0.05f);

            compA.Active = true;
            compA.ActivePairIndex = res.PairIndex;
            compA.SharedTime = res.SharedTime;
            compA.LastMatchCost = res.Cost;

            if (compB) {
                compB->Active = true;
                compB->ActivePairIndex = res.PairIndex;
                compB->SharedTime = res.SharedTime;
                compB->LastMatchCost = res.Cost;
            }

            if (needsSync) {
                bool syncedAny = false;
                if (auto* acA = registry.try_get<AnimatorComponent>(entityA);
                    acA && acA->AnimatorInstance && acA->AnimatorInstance->GetStateMachine()) {
                    auto& instA = acA->AnimatorInstance->GetStateMachine()->GetMutableInstanceState();
                    syncedAny = instA.PushSynchronizedInteractionClip(
                        res.ActorAClipRef, res.SharedTime, compA.BlendSeconds, compA.LoopClip) || syncedAny;
                }
                if (auto* acB = registry.try_get<AnimatorComponent>(entityB);
                    acB && acB->AnimatorInstance && acB->AnimatorInstance->GetStateMachine()) {
                    auto& instB = acB->AnimatorInstance->GetStateMachine()->GetMutableInstanceState();
                    syncedAny = instB.PushSynchronizedInteractionClip(
                        res.ActorBClipRef, res.SharedTime, compA.BlendSeconds, compA.LoopClip) || syncedAny;
                }
                if (syncedAny) {
                    ++compA.SyncCount;
                    if (compB) ++compB->SyncCount;
                }
            }

            if (compA.UpdateWarpTargets && !compA.WarpTargetName.empty()) {
                const glm::vec3 targetBWorld = LocalPosToWorldPos(tcA.Translation, res.SampledActorBRelPos, fwdAXZ);
                const float yawA = std::atan2(fwdAXZ.x, fwdAXZ.y);
                const glm::quat targetBRot = glm::angleAxis(yawA + res.SampledActorBYawOffsetRad, glm::vec3(0.0f, 1.0f, 0.0f));

                if (auto* warpB = registry.try_get<MotionWarpTargetComponent>(entityB)) {
                    warpB->SetTarget(compA.WarpTargetName, glm::dvec3(targetBWorld), targetBRot, true, true);
                }
                if (auto* warpA = registry.try_get<MotionWarpTargetComponent>(entityA)) {
                    warpA->SetTarget(compA.WarpTargetName, glm::dvec3(tcA.Translation), ExtractYawQuatFromFwdXZ(fwdAXZ), true, true);
                }
            }
        }
    }

} // namespace Kite::SceneAnimationDetail
