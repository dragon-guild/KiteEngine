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

#include "PluginServicesInternal.hpp"
#include <glm/glm.hpp>

namespace Kite::PluginServicesDetail {

void InitNavigationServiceExtensions(PluginServiceSession::State& state) {
    state.RegisterOwnerTeardownHook([](PluginServiceSession::State&, std::uint64_t owner) {
        SceneNavigationBridge::UnregisterAllProvidersForOwner(owner);
    });
    state.NavApi.InvalidateWalkableBounds = [](void* user,
                                               std::uint64_t owner,
                                               std::uint64_t sceneId,
                                               const float* boundsMin3,
                                               const float* boundsMax3) -> SDK::NavStatus {
        auto* st = static_cast<PluginServiceSession::State*>(user);
        if (!st) return SDK::NavStatus::InactiveScope;
        if (st->Thread != std::this_thread::get_id() || JobSystem::GetActiveTaskDepth() != 0)
            return SDK::NavStatus::WrongThread;
        if (!st->Access(owner)) return SDK::NavStatus::InactiveScope;
        if (!IsFiniteFloat3(boundsMin3) || !IsFiniteFloat3(boundsMax3))
            return SDK::NavStatus::InvalidArgument;

        SceneData* sd = SceneData::FindInstance(sceneId);
        if (!sd) return SDK::NavStatus::SceneMismatchOrReloaded;
        Scene* targetScene = sd->GetRuntimeScene();
        if (!targetScene) targetScene = dynamic_cast<Scene*>(sd);
        if (!targetScene) return SDK::NavStatus::Unavailable;

        const glm::vec3 bmin{ boundsMin3[0], boundsMin3[1], boundsMin3[2] };
        const glm::vec3 bmax{ boundsMax3[0], boundsMax3[1], boundsMax3[2] };
        SceneNavigationBridge::InvalidateWalkableBounds(*targetScene, bmin, bmax);
        return SDK::NavStatus::Ok;
    };
}


SDK::NavStatus ValidateNavSceneCall(void* user,
                                     std::uint64_t owner,
                                     std::uint64_t sceneId,
                                     SceneData*& outSceneData,
                                     Scene*& outRuntimeScene,
                                     Navigation::NavigationWorld*& outNavWorld) {
    outSceneData = nullptr;
    outRuntimeScene = nullptr;
    outNavWorld = nullptr;
    auto* state = static_cast<PluginServiceSession::State*>(user);
    if (!state) return SDK::NavStatus::InactiveScope;
    if (state->Thread != std::this_thread::get_id() || JobSystem::GetActiveTaskDepth() != 0)
        return SDK::NavStatus::WrongThread;
    if (!state->Alive || !Registry::OwnerIsActive(state->Registrations, owner))
        return SDK::NavStatus::InactiveScope;
    outSceneData = SceneData::FindInstance(sceneId);
    outRuntimeScene = outSceneData ? outSceneData->GetRuntimeScene() : nullptr;
    if (!outSceneData || !outRuntimeScene)
        return SDK::NavStatus::SceneMismatchOrReloaded;
    outNavWorld = outRuntimeScene->GetNavigationWorld();
    if (!outNavWorld)
        return SDK::NavStatus::Unavailable;
    return SDK::NavStatus::Ok;
}

bool ValidateFilterPOD(const SDK::NavQueryFilterPOD* src, Navigation::NavQueryFilter& outFilter) {
    outFilter = {};
    if (!src) return true;
    if ((src->Version != 0 && src->Version != SDK::Version) ||
        (src->StructSize != 0 && src->StructSize < sizeof(SDK::NavQueryFilterPOD))) {
        return false;
    }
    outFilter.IncludeFlags = src->IncludeFlags;
    outFilter.ExcludeFlags = src->ExcludeFlags;
    for (std::size_t i = 0; i < 64; ++i) {
        if (std::isfinite(src->AreaCosts[i]) && src->AreaCosts[i] >= 0.0f) {
            outFilter.AreaCosts[i] = src->AreaCosts[i];
        }
    }
    return true;
}

void FillNavAgentStatePOD(const Navigation::NavCrowdAgentState& src, SDK::NavAgentStatePOD& dst) noexcept {
    dst.StructSize = sizeof(SDK::NavAgentStatePOD);
    dst.Version = SDK::Version;
    dst.Active = src.Active ? 1u : 0u;
    dst.HasTarget = src.HasTarget ? 1u : 0u;
    dst.OnOffMeshLink = src.OnOffMeshLink ? 1u : 0u;
    dst.TargetState = src.TargetState;
    dst.Position[0] = src.Position.x; dst.Position[1] = src.Position.y; dst.Position[2] = src.Position.z;
    dst.Velocity[0] = src.Velocity.x; dst.Velocity[1] = src.Velocity.y; dst.Velocity[2] = src.Velocity.z;
    dst.DesiredVelocity[0] = src.DesiredVelocity.x; dst.DesiredVelocity[1] = src.DesiredVelocity.y; dst.DesiredVelocity[2] = src.DesiredVelocity.z;
    dst.TargetPosition[0] = src.TargetPosition.x; dst.TargetPosition[1] = src.TargetPosition.y; dst.TargetPosition[2] = src.TargetPosition.z;
    dst.DistanceToTarget = src.DistanceToTarget;
}

void InitNavigationBaseService(PluginServiceSession::State& state) {
    state.NavApi = {};
    state.NavApi.StructSize = sizeof(SDK::NavigationService);
    state.NavApi.Version = SDK::Version;
    state.NavApi.SdkFingerprint = KITE_PLUGIN_SDK_FINGERPRINT;
    state.NavApi.User = &state;
    state.NavApi.FindPath = [](void* user, std::uint64_t owner, std::uint64_t sceneId, std::uint32_t agentTypeId,
                                  const float* start3, const float* end3, const SDK::NavQueryFilterPOD* filterPod,
                                  const float* halfExtents3, float* outPointsXYZ, std::uint32_t maxPoints,
                                  std::uint32_t* outPointCount, std::uint32_t* outPathStatus) -> SDK::NavStatus {
        if (!IsFiniteFloat3(start3) || !IsFiniteFloat3(end3) || (maxPoints > 0 && !outPointsXYZ))
            return SDK::NavStatus::InvalidArgument;
        if (halfExtents3 && !IsFiniteFloat3(halfExtents3))
            return SDK::NavStatus::InvalidArgument;
        Navigation::NavQueryFilter filter{};
        if (!ValidateFilterPOD(filterPod, filter))
            return SDK::NavStatus::UnsupportedVersion;
        if (outPointCount) *outPointCount = 0u;
        if (outPathStatus) *outPathStatus = static_cast<std::uint32_t>(Navigation::NavPathStatus::Unavailable);
        SceneData* sceneData = nullptr; Scene* runtimeScene = nullptr; Navigation::NavigationWorld* navWorld = nullptr;
        const auto s = ValidateNavSceneCall(user, owner, sceneId, sceneData, runtimeScene, navWorld);
        if (s != SDK::NavStatus::Ok) return s;
        const glm::vec3 he = halfExtents3 ? glm::vec3(halfExtents3[0], halfExtents3[1], halfExtents3[2]) : glm::vec3(2.0f, 4.0f, 2.0f);
        const auto path = navWorld->FindPath(agentTypeId, { start3[0], start3[1], start3[2] }, { end3[0], end3[1], end3[2] }, filter, he);
        if (outPathStatus) *outPathStatus = static_cast<std::uint32_t>(path.Status);
        if (outPointCount) *outPointCount = static_cast<std::uint32_t>(path.Points.size());
        const std::uint32_t toWrite = std::min<std::uint32_t>(maxPoints, static_cast<std::uint32_t>(path.Points.size()));
        for (std::uint32_t i = 0; i < toWrite; ++i) {
            outPointsXYZ[i * 3 + 0] = path.Points[i].x;
            outPointsXYZ[i * 3 + 1] = path.Points[i].y;
            outPointsXYZ[i * 3 + 2] = path.Points[i].z;
        }
        return SDK::NavStatus::Ok;
    };
    state.NavApi.Raycast = [](void* user, std::uint64_t owner, std::uint64_t sceneId, std::uint32_t agentTypeId,
                                 const float* start3, const float* end3, const SDK::NavQueryFilterPOD* filterPod,
                                 const float* halfExtents3, SDK::NavRaycastHitPOD* outHit) -> SDK::NavStatus {
        if (!IsFiniteFloat3(start3) || !IsFiniteFloat3(end3) || !outHit)
            return SDK::NavStatus::InvalidArgument;
        if (halfExtents3 && !IsFiniteFloat3(halfExtents3))
            return SDK::NavStatus::InvalidArgument;
        if ((outHit->Version != 0 && outHit->Version != SDK::Version) ||
            (outHit->StructSize != 0 && outHit->StructSize < sizeof(SDK::NavRaycastHitPOD)))
            return SDK::NavStatus::UnsupportedVersion;
        Navigation::NavQueryFilter filter{};
        if (!ValidateFilterPOD(filterPod, filter))
            return SDK::NavStatus::UnsupportedVersion;
        *outHit = {};
        outHit->StructSize = sizeof(SDK::NavRaycastHitPOD);
        outHit->Version = SDK::Version;
        outHit->T = 1.0f;
        SceneData* sceneData = nullptr; Scene* runtimeScene = nullptr; Navigation::NavigationWorld* navWorld = nullptr;
        const auto s = ValidateNavSceneCall(user, owner, sceneId, sceneData, runtimeScene, navWorld);
        if (s != SDK::NavStatus::Ok) return s;
        const glm::vec3 he = halfExtents3 ? glm::vec3(halfExtents3[0], halfExtents3[1], halfExtents3[2]) : glm::vec3(2.0f, 4.0f, 2.0f);
        const auto hit = navWorld->RaycastNavMesh(agentTypeId, { start3[0], start3[1], start3[2] }, { end3[0], end3[1], end3[2] }, filter, he);
        outHit->Hit = hit.Hit ? 1u : 0u;
        outHit->T = hit.T;
        outHit->HitPoint[0] = hit.HitPoint.x; outHit->HitPoint[1] = hit.HitPoint.y; outHit->HitPoint[2] = hit.HitPoint.z;
        outHit->HitNormal[0] = hit.HitNormal.x; outHit->HitNormal[1] = hit.HitNormal.y; outHit->HitNormal[2] = hit.HitNormal.z;
        outHit->HitPolyRef = hit.HitPoly;
        return SDK::NavStatus::Ok;
    };
    state.NavApi.FindNearestPoint = [](void* user, std::uint64_t owner, std::uint64_t sceneId, std::uint32_t agentTypeId,
                                          const float* point3, const SDK::NavQueryFilterPOD* filterPod,
                                          const float* halfExtents3, SDK::NavPointSamplePOD* outSample) -> SDK::NavStatus {
        if (!IsFiniteFloat3(point3) || !outSample)
            return SDK::NavStatus::InvalidArgument;
        if (halfExtents3 && !IsFiniteFloat3(halfExtents3))
            return SDK::NavStatus::InvalidArgument;
        if ((outSample->Version != 0 && outSample->Version != SDK::Version) ||
            (outSample->StructSize != 0 && outSample->StructSize < sizeof(SDK::NavPointSamplePOD)))
            return SDK::NavStatus::UnsupportedVersion;
        Navigation::NavQueryFilter filter{};
        if (!ValidateFilterPOD(filterPod, filter))
            return SDK::NavStatus::UnsupportedVersion;
        *outSample = {};
        outSample->StructSize = sizeof(SDK::NavPointSamplePOD);
        outSample->Version = SDK::Version;
        SceneData* sceneData = nullptr; Scene* runtimeScene = nullptr; Navigation::NavigationWorld* navWorld = nullptr;
        const auto s = ValidateNavSceneCall(user, owner, sceneId, sceneData, runtimeScene, navWorld);
        if (s != SDK::NavStatus::Ok) return s;
        const glm::vec3 he = halfExtents3 ? glm::vec3(halfExtents3[0], halfExtents3[1], halfExtents3[2]) : glm::vec3(2.0f, 4.0f, 2.0f);
        const auto sample = navWorld->FindNearestPoint(agentTypeId, { point3[0], point3[1], point3[2] }, filter, he);
        outSample->Valid = sample.Valid ? 1u : 0u;
        outSample->AreaId = static_cast<std::uint8_t>(sample.AreaId);
        outSample->Position[0] = sample.Position.x; outSample->Position[1] = sample.Position.y; outSample->Position[2] = sample.Position.z;
        outSample->PolyRef = sample.PolyRef;
        return SDK::NavStatus::Ok;
    };
    state.NavApi.FindRandomPoint = [](void* user, std::uint64_t owner, std::uint64_t sceneId, std::uint32_t agentTypeId,
                                         const SDK::NavQueryFilterPOD* filterPod, std::uint32_t seed,
                                         SDK::NavPointSamplePOD* outSample) -> SDK::NavStatus {
        if (!outSample)
            return SDK::NavStatus::InvalidArgument;
        if ((outSample->Version != 0 && outSample->Version != SDK::Version) ||
            (outSample->StructSize != 0 && outSample->StructSize < sizeof(SDK::NavPointSamplePOD)))
            return SDK::NavStatus::UnsupportedVersion;
        Navigation::NavQueryFilter filter{};
        if (!ValidateFilterPOD(filterPod, filter))
            return SDK::NavStatus::UnsupportedVersion;
        *outSample = {};
        outSample->StructSize = sizeof(SDK::NavPointSamplePOD);
        outSample->Version = SDK::Version;
        SceneData* sceneData = nullptr; Scene* runtimeScene = nullptr; Navigation::NavigationWorld* navWorld = nullptr;
        const auto s = ValidateNavSceneCall(user, owner, sceneId, sceneData, runtimeScene, navWorld);
        if (s != SDK::NavStatus::Ok) return s;
        const auto sample = navWorld->FindRandomPoint(agentTypeId, filter, seed);
        outSample->Valid = sample.Valid ? 1u : 0u;
        outSample->AreaId = static_cast<std::uint8_t>(sample.AreaId);
        outSample->Position[0] = sample.Position.x; outSample->Position[1] = sample.Position.y; outSample->Position[2] = sample.Position.z;
        outSample->PolyRef = sample.PolyRef;
        return SDK::NavStatus::Ok;
    };
    state.NavApi.SetAgentDestination = [](void* user, std::uint64_t owner, SDK::EntityRef entity, const float* target3) -> SDK::NavStatus {
        if (!IsFiniteFloat3(target3))
            return SDK::NavStatus::InvalidArgument;
        SceneData* sceneData = nullptr; Scene* runtimeScene = nullptr; Navigation::NavigationWorld* navWorld = nullptr;
        const auto s = ValidateNavSceneCall(user, owner, entity.Scene, sceneData, runtimeScene, navWorld);
        if (s != SDK::NavStatus::Ok) return s;
        const entt::entity handle = entity.Entity ? sceneData->FindEntityHandleByUUID(UUID(entity.Entity)) : entt::null;
        if (handle == entt::null || !sceneData->GetRegistry().valid(handle)) return SDK::NavStatus::StaleEntity;
        const auto* pool = std::as_const(sceneData->GetRegistry()).storage<NavAgentComponent>();
        if (!pool || !pool->contains(handle)) return SDK::NavStatus::NoAgent;
        auto& agent = sceneData->GetRegistry().get<NavAgentComponent>(handle);
        agent.Destination = { target3[0], target3[1], target3[2] };
        agent.HasDestination = true;
        agent.HasSubmittedDestination = false;
        agent.PathCompleteEmitted = false;
        agent.PathFailedEmitted = false;
        return SDK::NavStatus::Ok;
    };
    state.NavApi.StopAgent = [](void* user, std::uint64_t owner, SDK::EntityRef entity) -> SDK::NavStatus {
        SceneData* sceneData = nullptr; Scene* runtimeScene = nullptr; Navigation::NavigationWorld* navWorld = nullptr;
        const auto s = ValidateNavSceneCall(user, owner, entity.Scene, sceneData, runtimeScene, navWorld);
        if (s != SDK::NavStatus::Ok) return s;
        const entt::entity handle = entity.Entity ? sceneData->FindEntityHandleByUUID(UUID(entity.Entity)) : entt::null;
        if (handle == entt::null || !sceneData->GetRegistry().valid(handle)) return SDK::NavStatus::StaleEntity;
        const auto* pool = std::as_const(sceneData->GetRegistry()).storage<NavAgentComponent>();
        if (!pool || !pool->contains(handle)) return SDK::NavStatus::NoAgent;
        auto& agent = sceneData->GetRegistry().get<NavAgentComponent>(handle);
        agent.HasDestination = false;
        agent.HasSubmittedDestination = false;
        agent.PathCompleteEmitted = false;
        agent.PathFailedEmitted = false;
        if (agent.CrowdHandle != Navigation::kInvalidCrowdAgentHandle) {
            navWorld->ResetMoveTarget(agent.CrowdHandle);
        }
        return SDK::NavStatus::Ok;
    };
    state.NavApi.GetAgentState = [](void* user, std::uint64_t owner, SDK::EntityRef entity, SDK::NavAgentStatePOD* outState) -> SDK::NavStatus {
        if (!outState) return SDK::NavStatus::InvalidArgument;
        if ((outState->Version != 0 && outState->Version != SDK::Version) ||
            (outState->StructSize != 0 && outState->StructSize < sizeof(SDK::NavAgentStatePOD)))
            return SDK::NavStatus::UnsupportedVersion;
        *outState = {};
        outState->StructSize = sizeof(SDK::NavAgentStatePOD);
        outState->Version = SDK::Version;
        SceneData* sceneData = nullptr; Scene* runtimeScene = nullptr; Navigation::NavigationWorld* navWorld = nullptr;
        const auto s = ValidateNavSceneCall(user, owner, entity.Scene, sceneData, runtimeScene, navWorld);
        if (s != SDK::NavStatus::Ok) return s;
        const entt::entity handle = entity.Entity ? sceneData->FindEntityHandleByUUID(UUID(entity.Entity)) : entt::null;
        if (handle == entt::null || !sceneData->GetRegistry().valid(handle)) return SDK::NavStatus::StaleEntity;
        const auto* pool = std::as_const(sceneData->GetRegistry()).storage<NavAgentComponent>();
        if (!pool || !pool->contains(handle)) return SDK::NavStatus::NoAgent;
        const auto& agent = pool->get(handle);
        Navigation::NavCrowdAgentState stateVal = agent.LastState;
        if (agent.CrowdHandle != Navigation::kInvalidCrowdAgentHandle) {
            Navigation::NavCrowdAgentState liveState{};
            if (navWorld->GetAgentState(agent.CrowdHandle, liveState)) {
                stateVal = liveState;
            }
        }
        FillNavAgentStatePOD(stateVal, *outState);
        return SDK::NavStatus::Ok;
    };
    state.NavApi.BatchSetAgentDestinations = [](void* user, std::uint64_t owner,
                                                   const SDK::EntityRef* entities, const float* targetsXYZ,
                                                   std::uint32_t count) -> std::uint32_t {
        std::uint32_t updated = 0u;
        auto* state = Access(user, owner);
        if (!state || (!entities && count) || (!targetsXYZ && count)) return 0u;
        std::uint64_t cachedSceneId = 0u;
        SceneData* cachedScene = nullptr;
        Scene* cachedRuntime = nullptr;
        decltype(std::as_const(cachedScene->GetRegistry()).storage<NavAgentComponent>()) cachedPool = nullptr;
        for (std::uint32_t i = 0; i < count; ++i) {
            const float tx = targetsXYZ[i * 3 + 0];
            const float ty = targetsXYZ[i * 3 + 1];
            const float tz = targetsXYZ[i * 3 + 2];
            if (!std::isfinite(tx) || !std::isfinite(ty) || !std::isfinite(tz)) continue;
            const SDK::EntityRef& ref = entities[i];
            if (ref.Scene == 0u || ref.Entity == 0u) continue;
            if (ref.Scene != cachedSceneId) {
                cachedSceneId = ref.Scene;
                cachedScene = SceneData::FindInstance(ref.Scene);
                cachedRuntime = cachedScene ? cachedScene->GetRuntimeScene() : nullptr;
                cachedPool = (cachedScene && cachedRuntime)
                    ? std::as_const(cachedScene->GetRegistry()).storage<NavAgentComponent>()
                    : nullptr;
            }
            if (!cachedScene || !cachedPool || !cachedScene->IsOwnerThread()) continue;
            const entt::entity handle = cachedScene->FindEntityHandleByUUID(UUID(ref.Entity));
            if (handle == entt::null || !cachedPool->contains(handle)) continue;
            auto& agent = cachedScene->GetRegistry().get<NavAgentComponent>(handle);
            agent.Destination = { tx, ty, tz };
            agent.HasDestination = true;
            agent.HasSubmittedDestination = false;
            agent.PathCompleteEmitted = false;
            agent.PathFailedEmitted = false;
            ++updated;
        }
        return updated;
    };
    state.NavApi.BatchStopAgents = [](void* user, std::uint64_t owner,
                                         const SDK::EntityRef* entities, std::uint32_t count) -> std::uint32_t {
        std::uint32_t stopped = 0u;
        auto* state = Access(user, owner);
        if (!state || (!entities && count)) return 0u;
        std::uint64_t cachedSceneId = 0u;
        SceneData* cachedScene = nullptr;
        Scene* cachedRuntime = nullptr;
        Navigation::NavigationWorld* cachedNav = nullptr;
        decltype(std::as_const(cachedScene->GetRegistry()).storage<NavAgentComponent>()) cachedPool = nullptr;
        for (std::uint32_t i = 0; i < count; ++i) {
            const SDK::EntityRef& ref = entities[i];
            if (ref.Scene == 0u || ref.Entity == 0u) continue;
            if (ref.Scene != cachedSceneId) {
                cachedSceneId = ref.Scene;
                cachedScene = SceneData::FindInstance(ref.Scene);
                cachedRuntime = cachedScene ? cachedScene->GetRuntimeScene() : nullptr;
                cachedNav = cachedRuntime ? cachedRuntime->GetNavigationWorld() : nullptr;
                cachedPool = (cachedScene && cachedRuntime)
                    ? std::as_const(cachedScene->GetRegistry()).storage<NavAgentComponent>()
                    : nullptr;
            }
            if (!cachedScene || !cachedPool || !cachedScene->IsOwnerThread()) continue;
            const entt::entity handle = cachedScene->FindEntityHandleByUUID(UUID(ref.Entity));
            if (handle == entt::null || !cachedPool->contains(handle)) continue;
            auto& agent = cachedScene->GetRegistry().get<NavAgentComponent>(handle);
            agent.HasDestination = false;
            agent.HasSubmittedDestination = false;
            agent.PathCompleteEmitted = false;
            agent.PathFailedEmitted = false;
            if (cachedNav && agent.CrowdHandle != Navigation::kInvalidCrowdAgentHandle) {
                cachedNav->ResetMoveTarget(agent.CrowdHandle);
            }
            ++stopped;
        }
        return stopped;
    };
    state.NavApi.BatchGetAgentStates = [](void* user, std::uint64_t owner,
                                             const SDK::EntityRef* entities,
                                             SDK::NavAgentStatePOD* outStates,
                                             std::uint32_t count) -> std::uint32_t {
        std::uint32_t readCount = 0u;
        auto* state = Access(user, owner);
        if (!state || (!entities && count) || (!outStates && count)) return 0u;
        std::uint64_t cachedSceneId = 0u;
        SceneData* cachedScene = nullptr;
        Scene* cachedRuntime = nullptr;
        Navigation::NavigationWorld* cachedNav = nullptr;
        decltype(std::as_const(cachedScene->GetRegistry()).storage<NavAgentComponent>()) cachedPool = nullptr;
        for (std::uint32_t i = 0; i < count; ++i) {
            outStates[i] = {};
            outStates[i].StructSize = sizeof(SDK::NavAgentStatePOD);
            outStates[i].Version = SDK::Version;
            const SDK::EntityRef& ref = entities[i];
            if (ref.Scene == 0u || ref.Entity == 0u) continue;
            if (ref.Scene != cachedSceneId) {
                cachedSceneId = ref.Scene;
                cachedScene = SceneData::FindInstance(ref.Scene);
                cachedRuntime = cachedScene ? cachedScene->GetRuntimeScene() : nullptr;
                cachedNav = cachedRuntime ? cachedRuntime->GetNavigationWorld() : nullptr;
                cachedPool = (cachedScene && cachedRuntime)
                    ? std::as_const(cachedScene->GetRegistry()).storage<NavAgentComponent>()
                    : nullptr;
            }
            if (!cachedScene || !cachedPool) continue;
            const entt::entity handle = cachedScene->FindEntityHandleByUUID(UUID(ref.Entity));
            if (handle == entt::null || !cachedPool->contains(handle)) continue;
            const auto& agent = cachedPool->get(handle);
            Navigation::NavCrowdAgentState stateVal = agent.LastState;
            if (cachedNav && agent.CrowdHandle != Navigation::kInvalidCrowdAgentHandle) {
                Navigation::NavCrowdAgentState liveState{};
                if (cachedNav->GetAgentState(agent.CrowdHandle, liveState)) {
                    stateVal = liveState;
                }
            }
            FillNavAgentStatePOD(stateVal, outStates[i]);
            ++readCount;
        }
        return readCount;
    };
    state.NavApi.RegisterWalkableGeometryProvider = [](void* user, std::uint64_t owner, std::uint64_t providerId,
                                                          SDK::NavWalkableProviderFn fn, void* providerUser) -> SDK::NavStatus {
        auto* state = static_cast<PluginServiceSession::State*>(user);
        if (!state) return SDK::NavStatus::InactiveScope;
        if (state->Thread != std::this_thread::get_id() || JobSystem::GetActiveTaskDepth() != 0)
            return SDK::NavStatus::WrongThread;
        if (!state->Access(owner)) return SDK::NavStatus::InactiveScope;
        if (!fn || providerId == 0u) return SDK::NavStatus::InvalidArgument;
        const auto context = state->EnsureOwner(owner);
        if (!context) return SDK::NavStatus::InactiveScope;
        auto bridgeFn = [fn, providerUser](uint64_t sceneId,
                                           const glm::vec3& clipMin,
                                           const glm::vec3& clipMax,
                                           std::vector<NavExternalGeometryChunk>& outChunks) {
            const float cmin[3] = { clipMin.x, clipMin.y, clipMin.z };
            const float cmax[3] = { clipMax.x, clipMax.y, clipMax.z };
            auto emitFn = [](void* emitUser, const SDK::NavTriangleChunkPOD* chunkPod) -> bool {
                auto* dst = static_cast<std::vector<NavExternalGeometryChunk>*>(emitUser);
                if (!dst || !chunkPod) return false;
                if ((chunkPod->Version != 0 && chunkPod->Version != SDK::Version) ||
                    (chunkPod->StructSize != 0 && chunkPod->StructSize < sizeof(SDK::NavTriangleChunkPOD))) {
                    return false;
                }
                NavExternalGeometryChunk chunk;
                if (chunkPod->VertexCount > 0 && chunkPod->IndexCount >= 3 && (chunkPod->IndexCount % 3u) == 0u) {
                    if (!chunkPod->VerticesXYZ || !chunkPod->Indices) return false;
                    chunk.Vertices.resize(chunkPod->VertexCount);
                    for (std::uint32_t v = 0; v < chunkPod->VertexCount; ++v) {
                        const float x = chunkPod->VerticesXYZ[v * 3 + 0];
                        const float y = chunkPod->VerticesXYZ[v * 3 + 1];
                        const float z = chunkPod->VerticesXYZ[v * 3 + 2];
                        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return false;
                        chunk.Vertices[v] = glm::vec3(x, y, z);
                    }
                    chunk.Indices.resize(chunkPod->IndexCount);
                    for (std::uint32_t idx = 0; idx < chunkPod->IndexCount; ++idx) {
                        if (chunkPod->Indices[idx] >= chunkPod->VertexCount) return false;
                        chunk.Indices[idx] = chunkPod->Indices[idx];
                    }
                    const std::uint32_t triCount = chunkPod->IndexCount / 3u;
                    if (chunkPod->PerTriangleSurfaceTags && chunkPod->TriangleCount == triCount) {
                        chunk.PerTriangleSurfaceTags.assign(chunkPod->PerTriangleSurfaceTags, chunkPod->PerTriangleSurfaceTags + triCount);
                    }
                    if (chunkPod->PerTriangleAreaOverrides && chunkPod->TriangleCount == triCount) {
                        chunk.PerTriangleAreaOverrides.assign(chunkPod->PerTriangleAreaOverrides, chunkPod->PerTriangleAreaOverrides + triCount);
                    }
                }
                if (chunkPod->ModifierCount > 0 && chunkPod->Modifiers) {
                    chunk.Modifiers.reserve(chunkPod->ModifierCount);
                    for (std::uint32_t m = 0; m < chunkPod->ModifierCount; ++m) {
                        const auto& mp = chunkPod->Modifiers[m];
                        if ((mp.Version != 0 && mp.Version != SDK::Version) ||
                            (mp.StructSize != 0 && mp.StructSize < sizeof(SDK::NavModifierVolumePOD))) {
                            continue;
                        }
                        Navigation::NavModifierInput mi{};
                        mi.Shape = mp.Shape == static_cast<std::uint32_t>(Navigation::NavModifierShape::Cylinder)
                            ? Navigation::NavModifierShape::Cylinder
                            : Navigation::NavModifierShape::Box;
                        mi.AreaId = static_cast<Navigation::NavAreaId>(
                            mp.AreaId < 64u ? mp.AreaId : static_cast<std::uint32_t>(Navigation::NavAreaId::Walkable));
                        mi.Priority = mp.Priority;
                        mi.AgentTypeMask = mp.AgentTypeMask;
                        mi.Center = { mp.Center[0], mp.Center[1], mp.Center[2] };
                        mi.HalfExtents = { mp.HalfExtents[0], mp.HalfExtents[1], mp.HalfExtents[2] };
                        mi.YawRadians = mp.YawRadians;
                        mi.Radius = mp.Radius;
                        mi.Height = mp.Height;
                        mi.FromExternalProvider = true;
                        chunk.Modifiers.push_back(mi);
                    }
                }
                if (!chunk.Vertices.empty() || !chunk.Modifiers.empty()) {
                    dst->push_back(std::move(chunk));
                }
                return true;
            };
            fn(providerUser, sceneId, cmin, cmax, emitFn, &outChunks);
        };
        return SceneNavigationBridge::RegisterWalkableProvider(owner, providerId, std::move(bridgeFn))
            ? SDK::NavStatus::Ok
            : SDK::NavStatus::InvalidArgument;
    };
    state.NavApi.UnregisterWalkableGeometryProvider = [](void* user, std::uint64_t owner, std::uint64_t providerId) -> SDK::NavStatus {
        auto* state = static_cast<PluginServiceSession::State*>(user);
        if (!state) return SDK::NavStatus::InactiveScope;
        if (state->Thread != std::this_thread::get_id() || JobSystem::GetActiveTaskDepth() != 0)
            return SDK::NavStatus::WrongThread;
        if (!state->Access(owner)) return SDK::NavStatus::InactiveScope;
        if (providerId == 0u) return SDK::NavStatus::InvalidArgument;
        return SceneNavigationBridge::UnregisterWalkableProvider(owner, providerId)
            ? SDK::NavStatus::Ok
            : SDK::NavStatus::InvalidArgument;
    };
}

} // namespace Kite::PluginServicesDetail
