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
#include <Kite/CookManifest.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace Kite::PluginServicesDetail {

namespace {

SDK::PhysicsStatus ValidateStaticPhysicsScene(void* user,
                                              std::uint64_t owner,
                                              std::uint64_t sceneId,
                                              PluginServiceSession::State*& outState,
                                              PhysicsScene*& outPhysics) {
    outState = nullptr;
    outPhysics = nullptr;
    auto* state = static_cast<PluginServiceSession::State*>(user);
    if (!state) return SDK::PhysicsStatus::InactiveScope;
    if (state->Thread != std::this_thread::get_id() || JobSystem::GetActiveTaskDepth() != 0)
        return SDK::PhysicsStatus::WrongThread;
    if (!state->Access(owner)) return SDK::PhysicsStatus::InactiveScope;
    SceneData* sd = SceneData::FindInstance(sceneId);
    if (!sd) return SDK::PhysicsStatus::SceneMismatchOrReloaded;
    Scene* rt = sd->GetRuntimeScene();
    if (!rt) return SDK::PhysicsStatus::NoBody;
    PhysicsScene* physics = rt->GetPhysicsScene();
    if (!physics) return SDK::PhysicsStatus::NoBody;
    outState = state;
    outPhysics = physics;
    return SDK::PhysicsStatus::Ok;
}

bool PopulateHeightFieldDesc(const SDK::StaticHeightFieldBodyDescPOD& src, StaticHeightFieldBodyDesc& dst) {
    if (src.StructSize != sizeof(SDK::StaticHeightFieldBodyDescPOD) || src.Version != SDK::Version) {
        return false;
    }
    if (!IsFiniteFloat3(src.Position) || !IsFiniteFloat3(src.Scale) ||
        src.Scale[0] <= 1e-4f || src.Scale[1] <= 1e-4f || src.Scale[2] <= 1e-4f ||
        src.SampleCount < 2u || !src.Heights ||
        src.HeightSampleCount < static_cast<std::uint64_t>(src.SampleCount) * src.SampleCount ||
        !std::isfinite(src.MinHeight) || !std::isfinite(src.MaxHeight)) {
        return false;
    }
    dst.Position = { src.Position[0], src.Position[1], src.Position[2] };
    dst.Scale = { src.Scale[0], src.Scale[1], src.Scale[2] };
    dst.SampleCount = src.SampleCount;
    dst.MinHeight = src.MinHeight;
    dst.MaxHeight = src.MaxHeight;
    dst.ActiveEdgeCosThreshold = std::isfinite(src.ActiveEdgeCosThreshold) ? src.ActiveEdgeCosThreshold : 0.9659258f;
    dst.Heights = std::span<const f32>(src.Heights, src.HeightSampleCount);
    if (src.HoleMask && src.HoleQuadCount > 0u) {
        dst.HoleMask = std::span<const u8>(src.HoleMask, src.HoleQuadCount);
    }
    if (src.MaterialIndices && src.MaterialQuadCount > 0u) {
        dst.MaterialIndices = std::span<const u8>(src.MaterialIndices, src.MaterialQuadCount);
    }
    if (src.SurfaceTagIds && src.SurfaceTagCount > 0u) {
        dst.SurfaceTagIds = std::span<const u32>(src.SurfaceTagIds, src.SurfaceTagCount);
    }
    dst.Friction = std::isfinite(src.Friction) ? src.Friction : 0.6f;
    dst.Restitution = std::isfinite(src.Restitution) ? src.Restitution : 0.0f;
    dst.LayerIndex = src.LayerIndex;
    dst.UserData = src.UserData;
    return true;
}

} // namespace

void DestroyOwnerPluginPhysicsBodies(PluginServiceSession::State& state, std::uint64_t owner) {
    const auto ownerIt = state.PluginPhysicsBodies.find(owner);
    if (ownerIt == state.PluginPhysicsBodies.end()) return;
    for (const auto& [bodyId, entry] : ownerIt->second) {
        (void)bodyId;
        if (entry.Handle.IsInvalid()) continue;
        if (SceneData* sd = SceneData::FindInstance(entry.SceneId)) {
            if (Scene* rt = sd->GetRuntimeScene()) {
                if (PhysicsScene* phys = rt->GetPhysicsScene()) {
                    phys->DestroyBody(entry.Handle);
                }
            }
        }
    }
    state.PluginPhysicsBodies.erase(ownerIt);
}

void InitPhysicsServiceExtensions(PluginServiceSession::State& state) {
    state.RegisterOwnerTeardownHook(&DestroyOwnerPluginPhysicsBodies);
    state.PhysicsApi.CreateStaticHeightFieldBody = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                       const SDK::StaticHeightFieldBodyDescPOD* desc,
                                                       std::uint64_t* outBodyId) -> SDK::PhysicsStatus {
        PluginServiceSession::State* st = nullptr;
        PhysicsScene* physics = nullptr;
        if (const auto s = ValidateStaticPhysicsScene(user, owner, sceneId, st, physics); s != SDK::PhysicsStatus::Ok)
            return s;
        if (!desc || !outBodyId) return SDK::PhysicsStatus::InvalidArgument;
        if (desc->StructSize != sizeof(SDK::StaticHeightFieldBodyDescPOD)) return SDK::PhysicsStatus::InvalidArgument;
        if (desc->Version != SDK::Version) return SDK::PhysicsStatus::UnsupportedVersion;

        StaticHeightFieldBodyDesc nativeDesc{};
        if (!PopulateHeightFieldDesc(*desc, nativeDesc)) return SDK::PhysicsStatus::InvalidArgument;
        if (!st->EnsureOwner(owner)) return SDK::PhysicsStatus::InactiveScope;

        const PhysicsBodyHandle handle = physics->CreateStaticHeightFieldBody(nativeDesc);
        if (handle.IsInvalid()) return SDK::PhysicsStatus::InvalidArgument;

        const std::uint64_t id = st->NextPluginPhysicsBodyId++;
        st->PluginPhysicsBodies[owner].emplace(id, PluginOwnedPhysicsBody{ sceneId, handle });
        *outBodyId = id;
        return SDK::PhysicsStatus::Ok;
    };

    state.PhysicsApi.UpdateStaticHeightFieldRegion = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                         std::uint64_t bodyId, const SDK::StaticHeightFieldBodyDescPOD* desc,
                                                         std::uint32_t startX, std::uint32_t startZ,
                                                         std::uint32_t sizeX, std::uint32_t sizeZ) -> SDK::PhysicsStatus {
        PluginServiceSession::State* st = nullptr;
        PhysicsScene* physics = nullptr;
        if (const auto s = ValidateStaticPhysicsScene(user, owner, sceneId, st, physics); s != SDK::PhysicsStatus::Ok)
            return s;
        if (!desc) return SDK::PhysicsStatus::InvalidArgument;
        if (desc->StructSize != sizeof(SDK::StaticHeightFieldBodyDescPOD)) return SDK::PhysicsStatus::InvalidArgument;
        if (desc->Version != SDK::Version) return SDK::PhysicsStatus::UnsupportedVersion;

        StaticHeightFieldBodyDesc nativeDesc{};
        if (!PopulateHeightFieldDesc(*desc, nativeDesc)) return SDK::PhysicsStatus::InvalidArgument;

        const auto oIt = st->PluginPhysicsBodies.find(owner);
        if (oIt == st->PluginPhysicsBodies.end()) return SDK::PhysicsStatus::NoBody;
        const auto bIt = oIt->second.find(bodyId);
        if (bIt == oIt->second.end() || bIt->second.SceneId != sceneId) return SDK::PhysicsStatus::NoBody;

        return physics->UpdateStaticHeightFieldRegion(bIt->second.Handle, nativeDesc, startX, startZ, sizeX, sizeZ)
            ? SDK::PhysicsStatus::Ok
            : SDK::PhysicsStatus::NoBody;
    };

    state.PhysicsApi.CreateStaticMeshBody = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                 const SDK::StaticMeshBodyDescPOD* desc,
                                                 std::uint64_t* outBodyId) -> SDK::PhysicsStatus {
        PluginServiceSession::State* st = nullptr;
        PhysicsScene* physics = nullptr;
        if (const auto s = ValidateStaticPhysicsScene(user, owner, sceneId, st, physics); s != SDK::PhysicsStatus::Ok)
            return s;
        if (!desc || !outBodyId) return SDK::PhysicsStatus::InvalidArgument;
        if (desc->StructSize != sizeof(SDK::StaticMeshBodyDescPOD)) return SDK::PhysicsStatus::InvalidArgument;
        if (desc->Version != SDK::Version) return SDK::PhysicsStatus::UnsupportedVersion;
        if (!IsFiniteFloat3(desc->Position) || !IsFiniteQuat4(desc->RotationWxyz) ||
            !desc->VerticesXYZ || desc->VertexCount == 0u || !desc->Indices || desc->IndexCount < 3u) {
            return SDK::PhysicsStatus::InvalidArgument;
        }
        if (!st->EnsureOwner(owner)) return SDK::PhysicsStatus::InactiveScope;

        std::vector<glm::vec3> verts(desc->VertexCount);
        for (std::uint32_t i = 0; i < desc->VertexCount; ++i) {
            verts[i] = glm::vec3(desc->VerticesXYZ[i * 3u], desc->VerticesXYZ[i * 3u + 1u], desc->VerticesXYZ[i * 3u + 2u]);
        }

        StaticMeshBodyDesc nativeDesc{};
        nativeDesc.Position = { desc->Position[0], desc->Position[1], desc->Position[2] };
        nativeDesc.Rotation = glm::normalize(glm::quat(
            desc->RotationWxyz[0], desc->RotationWxyz[1], desc->RotationWxyz[2], desc->RotationWxyz[3]));
        nativeDesc.Vertices = verts;
        nativeDesc.Indices = std::span<const u32>(desc->Indices, desc->IndexCount);
        if (desc->PerTriangleSurfaceTagIds && desc->TriangleTagCount > 0u) {
            nativeDesc.PerTriangleSurfaceTagIds = std::span<const u32>(desc->PerTriangleSurfaceTagIds, desc->TriangleTagCount);
        }
        nativeDesc.ActiveEdgeCosThreshold = std::isfinite(desc->ActiveEdgeCosThreshold) ? desc->ActiveEdgeCosThreshold : 0.9659258f;
        nativeDesc.Friction = std::isfinite(desc->Friction) ? desc->Friction : 0.6f;
        nativeDesc.Restitution = std::isfinite(desc->Restitution) ? desc->Restitution : 0.0f;
        nativeDesc.LayerIndex = desc->LayerIndex;
        nativeDesc.IsTrigger = (desc->IsTrigger != 0u);
        nativeDesc.UserData = desc->UserData;

        if (!nativeDesc.IsTrigger && desc->UserData != 0u) {
            if (const auto manifest = CookManifest::GetMounted()) {
                const std::string suffix = "#" + std::to_string(desc->UserData);
                for (const auto& entry : manifest->GetSortedPhysicsEntries()) {
                    if (entry.ShapeKindTag == "SplineRoadMesh" &&
                        !entry.DerivedPath.empty() &&
                        entry.AuthoredMeshRef.size() >= suffix.size() &&
                        entry.AuthoredMeshRef.compare(
                            entry.AuthoredMeshRef.size() - suffix.size(), suffix.size(), suffix) == 0) {
                        BodyDesc bodyDesc{};
                        bodyDesc.Shape.Kind = PhysicsShapeKind::Mesh;
                        bodyDesc.Shape.CookedShapePath = entry.DerivedPath;
                        bodyDesc.Shape.Scale = glm::vec3{1.0f};
                        bodyDesc.Position = nativeDesc.Position;
                        bodyDesc.Rotation = nativeDesc.Rotation;
                        bodyDesc.IsDynamic = false;
                        bodyDesc.IsKinematic = false;
                        bodyDesc.Friction = nativeDesc.Friction;
                        bodyDesc.Restitution = nativeDesc.Restitution;
                        bodyDesc.LayerIndex = nativeDesc.LayerIndex;
                        bodyDesc.IsSensor = false;
                        bodyDesc.UserData = desc->UserData;
                        const PhysicsBodyHandle cookedHandle = physics->CreateBody(bodyDesc);
                        if (!cookedHandle.IsInvalid()) {
                            const std::uint64_t id = st->NextPluginPhysicsBodyId++;
                            st->PluginPhysicsBodies[owner].emplace(id, PluginOwnedPhysicsBody{ sceneId, cookedHandle });
                            *outBodyId = id;
                            return SDK::PhysicsStatus::Ok;
                        }
                        break;
                    }
                }
            }
        }

        const PhysicsBodyHandle handle = physics->CreateStaticMeshBody(nativeDesc);
        if (handle.IsInvalid()) return SDK::PhysicsStatus::InvalidArgument;

        const std::uint64_t id = st->NextPluginPhysicsBodyId++;
        st->PluginPhysicsBodies[owner].emplace(id, PluginOwnedPhysicsBody{ sceneId, handle });
        *outBodyId = id;
        return SDK::PhysicsStatus::Ok;
    };

    state.PhysicsApi.DestroyPluginBody = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                            std::uint64_t bodyId) -> SDK::PhysicsStatus {
        PluginServiceSession::State* st = nullptr;
        PhysicsScene* physics = nullptr;
        if (const auto s = ValidateStaticPhysicsScene(user, owner, sceneId, st, physics); s != SDK::PhysicsStatus::Ok)
            return s;
        const auto oIt = st->PluginPhysicsBodies.find(owner);
        if (oIt == st->PluginPhysicsBodies.end()) return SDK::PhysicsStatus::NoBody;
        const auto bIt = oIt->second.find(bodyId);
        if (bIt == oIt->second.end() || bIt->second.SceneId != sceneId) return SDK::PhysicsStatus::NoBody;

        physics->DestroyBody(bIt->second.Handle);
        oIt->second.erase(bIt);
        return SDK::PhysicsStatus::Ok;
    };

    state.PhysicsApi.CreateStaticPrimitiveBody = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                      const SDK::StaticPrimitiveBodyDescPOD* desc,
                                                      std::uint64_t* outBodyId) -> SDK::PhysicsStatus {
        PluginServiceSession::State* st = nullptr;
        PhysicsScene* physics = nullptr;
        if (const auto s = ValidateStaticPhysicsScene(user, owner, sceneId, st, physics); s != SDK::PhysicsStatus::Ok)
            return s;
        if (!desc || !outBodyId) return SDK::PhysicsStatus::InvalidArgument;
        if (desc->StructSize != sizeof(SDK::StaticPrimitiveBodyDescPOD)) return SDK::PhysicsStatus::InvalidArgument;
        if (desc->Version != SDK::Version) return SDK::PhysicsStatus::UnsupportedVersion;
        if (!IsFiniteFloat3(desc->Position) || !IsFiniteQuat4(desc->RotationWxyz) ||
            !std::isfinite(desc->Radius) || desc->Radius <= 1e-4f ||
            !std::isfinite(desc->HalfHeight) || desc->HalfHeight <= 1e-4f) {
            return SDK::PhysicsStatus::InvalidArgument;
        }
        if (!st->EnsureOwner(owner)) return SDK::PhysicsStatus::InactiveScope;

        BodyDesc bodyDesc{};
        bodyDesc.Shape.Kind = (desc->Shape == SDK::StaticPrimitiveShape::Cylinder)
            ? PhysicsShapeKind::Cylinder
            : PhysicsShapeKind::Capsule;
        bodyDesc.Shape.Radius = desc->Radius;
        bodyDesc.Shape.HalfHeight = desc->HalfHeight;
        bodyDesc.Shape.CapsuleAxis = 1u;
        bodyDesc.Shape.IsTrigger = (desc->IsTrigger != 0u);
        bodyDesc.Position = { desc->Position[0], desc->Position[1], desc->Position[2] };
        bodyDesc.Rotation = glm::normalize(glm::quat(
            desc->RotationWxyz[0], desc->RotationWxyz[1], desc->RotationWxyz[2], desc->RotationWxyz[3]));
        bodyDesc.IsDynamic = false;
        bodyDesc.Friction = std::isfinite(desc->Friction) ? desc->Friction : 0.6f;
        bodyDesc.Restitution = std::isfinite(desc->Restitution) ? desc->Restitution : 0.0f;
        bodyDesc.LayerIndex = desc->LayerIndex;
        bodyDesc.IsSensor = (desc->IsTrigger != 0u);
        bodyDesc.UserData = desc->UserData;

        const PhysicsBodyHandle handle = physics->CreateBody(bodyDesc);
        if (handle.IsInvalid()) return SDK::PhysicsStatus::InvalidArgument;

        const std::uint64_t id = st->NextPluginPhysicsBodyId++;
        st->PluginPhysicsBodies[owner].emplace(id, PluginOwnedPhysicsBody{ sceneId, handle });
        *outBodyId = id;
        return SDK::PhysicsStatus::Ok;
    };

    state.PhysicsApi.CreateCookedStaticBody = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                 const SDK::CookedStaticBodyDescPOD* desc,
                                                 std::uint64_t* outBodyId) -> SDK::PhysicsStatus {
        PluginServiceSession::State* st = nullptr;
        PhysicsScene* physics = nullptr;
        if (const auto s = ValidateStaticPhysicsScene(user, owner, sceneId, st, physics); s != SDK::PhysicsStatus::Ok)
            return s;
        if (!desc || !outBodyId || !desc->AuthoredRef || desc->AuthoredRef[0] == '\0' ||
            !desc->ShapeKindTag || desc->ShapeKindTag[0] == '\0') {
            return SDK::PhysicsStatus::InvalidArgument;
        }
        if (desc->StructSize != sizeof(SDK::CookedStaticBodyDescPOD)) return SDK::PhysicsStatus::InvalidArgument;
        if (desc->Version != SDK::Version) return SDK::PhysicsStatus::UnsupportedVersion;
        if (!IsFiniteFloat3(desc->Position) || !IsFiniteQuat4(desc->RotationWxyz) ||
            !IsFiniteFloat3(desc->Scale) || desc->Scale[0] <= 1e-4f || desc->Scale[1] <= 1e-4f || desc->Scale[2] <= 1e-4f) {
            return SDK::PhysicsStatus::InvalidArgument;
        }
        if (!st->EnsureOwner(owner)) return SDK::PhysicsStatus::InactiveScope;

        std::string cookedPath;
        if (const auto manifest = CookManifest::GetMounted()) {
            if (const auto* entry = manifest->FindPhysicsShape(desc->AuthoredRef, desc->ShapeKindTag)) {
                if (!entry->DerivedPath.empty()) {
                    cookedPath = entry->DerivedPath;
                }
            }
        }
        if (cookedPath.empty()) {
            std::filesystem::path sidecar = PathFromUtf8(desc->AuthoredRef);
            sidecar.replace_extension(".kitephys");
            const std::filesystem::path appended = PathFromUtf8(std::string(desc->AuthoredRef) + ".kitephys");
            if (FileSystem::Exists(sidecar)) {
                cookedPath = PathToUtf8(sidecar);
            } else if (FileSystem::Exists(appended)) {
                cookedPath = PathToUtf8(appended);
            }
        }
        if (cookedPath.empty()) {
            return SDK::PhysicsStatus::NoBody;
        }

        BodyDesc bodyDesc{};
        bodyDesc.Shape.Kind = PhysicsShapeKind::Mesh;
        bodyDesc.Shape.CookedShapePath = cookedPath;
        bodyDesc.Shape.Scale = { desc->Scale[0], desc->Scale[1], desc->Scale[2] };
        bodyDesc.Position = { desc->Position[0], desc->Position[1], desc->Position[2] };
        bodyDesc.Rotation = glm::normalize(glm::quat(
            desc->RotationWxyz[0], desc->RotationWxyz[1], desc->RotationWxyz[2], desc->RotationWxyz[3]));
        bodyDesc.IsDynamic = false;
        bodyDesc.IsKinematic = false;
        bodyDesc.Friction = std::isfinite(desc->Friction) ? desc->Friction : 0.85f;
        bodyDesc.Restitution = std::isfinite(desc->Restitution) ? desc->Restitution : 0.05f;
        bodyDesc.LayerIndex = desc->LayerIndex;
        bodyDesc.IsSensor = false;
        bodyDesc.UserData = desc->UserData;

        const PhysicsBodyHandle handle = physics->CreateBody(bodyDesc);
        if (handle.IsInvalid()) return SDK::PhysicsStatus::NoBody;

        const std::uint64_t id = st->NextPluginPhysicsBodyId++;
        st->PluginPhysicsBodies[owner].emplace(id, PluginOwnedPhysicsBody{ sceneId, handle });
        *outBodyId = id;
        return SDK::PhysicsStatus::Ok;
    };

    state.PhysicsApi.QueueAsyncStaticHeightFieldRegion = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                               std::uint64_t bodyId, const SDK::StaticHeightFieldBodyDescPOD* desc,
                                                               std::uint32_t startX, std::uint32_t startZ,
                                                               std::uint32_t sizeX, std::uint32_t sizeZ) -> SDK::PhysicsStatus {
        PluginServiceSession::State* st = nullptr;
        PhysicsScene* physics = nullptr;
        if (const auto s = ValidateStaticPhysicsScene(user, owner, sceneId, st, physics); s != SDK::PhysicsStatus::Ok)
            return s;
        if (!desc) return SDK::PhysicsStatus::InvalidArgument;
        if (desc->StructSize != sizeof(SDK::StaticHeightFieldBodyDescPOD)) return SDK::PhysicsStatus::InvalidArgument;
        if (desc->Version != SDK::Version) return SDK::PhysicsStatus::UnsupportedVersion;

        StaticHeightFieldBodyDesc nativeDesc{};
        if (!PopulateHeightFieldDesc(*desc, nativeDesc)) return SDK::PhysicsStatus::InvalidArgument;

        const auto oIt = st->PluginPhysicsBodies.find(owner);
        if (oIt == st->PluginPhysicsBodies.end()) return SDK::PhysicsStatus::NoBody;
        const auto bIt = oIt->second.find(bodyId);
        if (bIt == oIt->second.end() || bIt->second.SceneId != sceneId) return SDK::PhysicsStatus::NoBody;

        return physics->QueueAsyncStaticHeightFieldRegion(bIt->second.Handle, nativeDesc, startX, startZ, sizeX, sizeZ)
            ? SDK::PhysicsStatus::Ok
            : SDK::PhysicsStatus::NoBody;
    };

    state.PhysicsApi.PumpAsyncHeightFieldPatches = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                        std::uint32_t maxApplyPerStep, bool waitForInFlight,
                                                        std::uint32_t* outAppliedCount, std::uint32_t* outPendingCount) -> SDK::PhysicsStatus {
        PluginServiceSession::State* st = nullptr;
        PhysicsScene* physics = nullptr;
        if (const auto s = ValidateStaticPhysicsScene(user, owner, sceneId, st, physics); s != SDK::PhysicsStatus::Ok)
            return s;
        const u32 applied = waitForInFlight
            ? physics->WaitForAsyncHeightFieldPatches()
            : physics->PumpAsyncStaticHeightFieldPatches(maxApplyPerStep);
        if (outAppliedCount) *outAppliedCount = applied;
        if (outPendingCount) *outPendingCount = physics->GetPendingAsyncHeightFieldPatchCount();
        return SDK::PhysicsStatus::Ok;
    };
    InitPhysicsServiceV2Extensions(state);
}


SDK::PhysicsStatus ValidatePhysicsSceneCall(void* user,
                                            std::uint64_t owner,
                                            std::uint64_t sceneId,
                                            SceneData*& outSceneData,
                                            Scene*& outRuntimeScene,
                                            PhysicsScene*& outPhysics) {
    outSceneData = nullptr;
    outRuntimeScene = nullptr;
    outPhysics = nullptr;
    auto* state = static_cast<PluginServiceSession::State*>(user);
    if (!state) return SDK::PhysicsStatus::InactiveScope;
    if (state->Thread != std::this_thread::get_id() || JobSystem::GetActiveTaskDepth() != 0)
        return SDK::PhysicsStatus::WrongThread;
    if (!state->Alive || !Registry::OwnerIsActive(state->Registrations, owner))
        return SDK::PhysicsStatus::InactiveScope;
    outSceneData = SceneData::FindInstance(sceneId);
    outRuntimeScene = outSceneData ? outSceneData->GetRuntimeScene() : nullptr;
    if (!outSceneData || !outRuntimeScene)
        return SDK::PhysicsStatus::SceneMismatchOrReloaded;
    outPhysics = outRuntimeScene->GetPhysicsScene();
    if (!outPhysics)
        return SDK::PhysicsStatus::NoBody;
    return SDK::PhysicsStatus::Ok;
}

SDK::PhysicsStatus ValidatePhysicsBodyCall(void* user,
                                           std::uint64_t owner,
                                           SDK::EntityRef ref,
                                           PhysicsScene*& outPhysics,
                                           PhysicsBodyHandle& outBody,
                                           bool requireMovable) {
    SceneData* sceneData = nullptr;
    Scene* runtimeScene = nullptr;
    const auto status = ValidatePhysicsSceneCall(user, owner, ref.Scene, sceneData, runtimeScene, outPhysics);
    if (status != SDK::PhysicsStatus::Ok) return status;
    Entity entity = ref.Entity ? sceneData->GetEntityByUUID(UUID(ref.Entity)) : Entity{};
    if (!entity) return SDK::PhysicsStatus::StaleEntity;
    if (!entity.HasComponent<RigidBody3D>()) return SDK::PhysicsStatus::NoBody;
    const auto& rb = entity.GetComponent<RigidBody3D>();
    outBody = rb.RuntimeBodyID;
    if (outBody.IsInvalid() || !outPhysics->IsBodyAlive(outBody))
        return SDK::PhysicsStatus::NoBody;
    if (requireMovable && rb.MotionType == BodyMotionType::Static)
        return SDK::PhysicsStatus::InvalidArgument;
    return SDK::PhysicsStatus::Ok;
}

void FillRayHitPOD(std::uint64_t sceneId, SceneData& sceneData, const RayCastHit& src, SDK::PhysicsRayHitPOD& dst) {
    dst = {};
    dst.StructSize = sizeof(SDK::PhysicsRayHitPOD);
    dst.Version = SDK::Version;
    const Entity hitEntity = ScenePhysicsBridge::FindEntityByBodyID(sceneData, src.HitBodyID);
    dst.HitEntity = hitEntity ? SDK::EntityRef{ sceneId, static_cast<std::uint64_t>(hitEntity.GetUUID()) }
                              : SDK::EntityRef{ 0, 0 };
    dst.Position[0] = src.Position.x;
    dst.Position[1] = src.Position.y;
    dst.Position[2] = src.Position.z;
    dst.Normal[0] = src.Normal.x;
    dst.Normal[1] = src.Normal.y;
    dst.Normal[2] = src.Normal.z;
    dst.Distance = src.Distance;
    dst.SubShapeIndex = src.SubShapeIndex;
    dst.SurfaceTagId = src.SurfaceTagId;
    dst.IsTrigger = src.IsTrigger ? 1u : 0u;
}

PhysicsQueryFilter BuildPhysicsQueryFilter(SceneData& sceneData,
                                           std::uint64_t sceneId,
                                           std::uint32_t layerMask,
                                           bool ignoreTriggers,
                                           SDK::EntityRef ignoreEntity,
                                           PhysicsBodyHandle& outIgnoreHandle) {
    outIgnoreHandle = {};
    if (ignoreEntity.Scene == sceneId && ignoreEntity.Entity != 0) {
        if (Entity ignoreEnt = sceneData.GetEntityByUUID(UUID(ignoreEntity.Entity));
            ignoreEnt && ignoreEnt.HasComponent<RigidBody3D>()) {
            outIgnoreHandle = ignoreEnt.GetComponent<RigidBody3D>().RuntimeBodyID;
        }
    }
    PhysicsQueryFilter filter;
    filter.LayerMask = layerMask;
    filter.TriggerMode = ignoreTriggers ? QueryTriggerMode::Ignore : QueryTriggerMode::Include;
    if (outIgnoreHandle.IsValid()) {
        filter.IgnoreBodies = std::span<const PhysicsBodyHandle>(&outIgnoreHandle, 1);
    }
    return filter;
}

void InitPhysicsBaseService(PluginServiceSession::State& state) {
    state.PhysicsApi = {};
    state.PhysicsApi.StructSize = sizeof(SDK::PhysicsService);
    state.PhysicsApi.Version = SDK::Version;
    state.PhysicsApi.SdkFingerprint = KITE_PLUGIN_SDK_FINGERPRINT;
    state.PhysicsApi.User = &state;
    state.PhysicsApi.AddForce = [](void* user, std::uint64_t owner, SDK::EntityRef entity, const float* force3) -> SDK::PhysicsStatus {
        if (!IsFiniteFloat3(force3)) return SDK::PhysicsStatus::InvalidArgument;
        PhysicsScene* physics = nullptr; PhysicsBodyHandle body{};
        const auto s = ValidatePhysicsBodyCall(user, owner, entity, physics, body);
        if (s != SDK::PhysicsStatus::Ok) return s;
        physics->AddForce(body, { force3[0], force3[1], force3[2] });
        return SDK::PhysicsStatus::Ok;
    };
    state.PhysicsApi.AddForceAtPosition = [](void* user, std::uint64_t owner, SDK::EntityRef entity, const float* force3, const float* worldPos3) -> SDK::PhysicsStatus {
        if (!IsFiniteFloat3(force3) || !IsFiniteFloat3(worldPos3)) return SDK::PhysicsStatus::InvalidArgument;
        PhysicsScene* physics = nullptr; PhysicsBodyHandle body{};
        const auto s = ValidatePhysicsBodyCall(user, owner, entity, physics, body);
        if (s != SDK::PhysicsStatus::Ok) return s;
        physics->AddForceAtPosition(body, { force3[0], force3[1], force3[2] }, { worldPos3[0], worldPos3[1], worldPos3[2] });
        return SDK::PhysicsStatus::Ok;
    };
    state.PhysicsApi.AddTorque = [](void* user, std::uint64_t owner, SDK::EntityRef entity, const float* torque3) -> SDK::PhysicsStatus {
        if (!IsFiniteFloat3(torque3)) return SDK::PhysicsStatus::InvalidArgument;
        PhysicsScene* physics = nullptr; PhysicsBodyHandle body{};
        const auto s = ValidatePhysicsBodyCall(user, owner, entity, physics, body);
        if (s != SDK::PhysicsStatus::Ok) return s;
        physics->AddTorque(body, { torque3[0], torque3[1], torque3[2] });
        return SDK::PhysicsStatus::Ok;
    };
    state.PhysicsApi.AddImpulse = [](void* user, std::uint64_t owner, SDK::EntityRef entity, const float* impulse3) -> SDK::PhysicsStatus {
        if (!IsFiniteFloat3(impulse3)) return SDK::PhysicsStatus::InvalidArgument;
        PhysicsScene* physics = nullptr; PhysicsBodyHandle body{};
        const auto s = ValidatePhysicsBodyCall(user, owner, entity, physics, body);
        if (s != SDK::PhysicsStatus::Ok) return s;
        physics->AddLinearImpulse(body, { impulse3[0], impulse3[1], impulse3[2] });
        return SDK::PhysicsStatus::Ok;
    };
    state.PhysicsApi.AddImpulseAtPosition = [](void* user, std::uint64_t owner, SDK::EntityRef entity, const float* impulse3, const float* worldPos3) -> SDK::PhysicsStatus {
        if (!IsFiniteFloat3(impulse3) || !IsFiniteFloat3(worldPos3)) return SDK::PhysicsStatus::InvalidArgument;
        PhysicsScene* physics = nullptr; PhysicsBodyHandle body{};
        const auto s = ValidatePhysicsBodyCall(user, owner, entity, physics, body);
        if (s != SDK::PhysicsStatus::Ok) return s;
        physics->AddImpulseAtPosition(body, { impulse3[0], impulse3[1], impulse3[2] }, { worldPos3[0], worldPos3[1], worldPos3[2] });
        return SDK::PhysicsStatus::Ok;
    };
    state.PhysicsApi.AddAngularImpulse = [](void* user, std::uint64_t owner, SDK::EntityRef entity, const float* angularImpulse3) -> SDK::PhysicsStatus {
        if (!IsFiniteFloat3(angularImpulse3)) return SDK::PhysicsStatus::InvalidArgument;
        PhysicsScene* physics = nullptr; PhysicsBodyHandle body{};
        const auto s = ValidatePhysicsBodyCall(user, owner, entity, physics, body);
        if (s != SDK::PhysicsStatus::Ok) return s;
        physics->AddAngularImpulse(body, { angularImpulse3[0], angularImpulse3[1], angularImpulse3[2] });
        return SDK::PhysicsStatus::Ok;
    };
    state.PhysicsApi.MoveKinematic = [](void* user, std::uint64_t owner, SDK::EntityRef entity, const float* targetPos3, const float* targetRotWxyz4, float deltaTime) -> SDK::PhysicsStatus {
        if (!IsFiniteFloat3(targetPos3) || !IsFiniteQuat4(targetRotWxyz4) || !std::isfinite(deltaTime) || deltaTime <= 0.0f)
            return SDK::PhysicsStatus::InvalidArgument;
        PhysicsScene* physics = nullptr; PhysicsBodyHandle body{};
        const auto s = ValidatePhysicsBodyCall(user, owner, entity, physics, body, /*requireMovable=*/true);
        if (s != SDK::PhysicsStatus::Ok) return s;
        const glm::quat rot(targetRotWxyz4[0], targetRotWxyz4[1], targetRotWxyz4[2], targetRotWxyz4[3]);
        physics->MoveKinematic(body, { targetPos3[0], targetPos3[1], targetPos3[2] }, rot, deltaTime);
        return SDK::PhysicsStatus::Ok;
    };
    state.PhysicsApi.GetLinearVelocity = [](void* user, std::uint64_t owner, SDK::EntityRef entity, float* outVel3) -> SDK::PhysicsStatus {
        if (!outVel3) return SDK::PhysicsStatus::InvalidArgument;
        PhysicsScene* physics = nullptr; PhysicsBodyHandle body{};
        const auto s = ValidatePhysicsBodyCall(user, owner, entity, physics, body);
        if (s != SDK::PhysicsStatus::Ok) return s;
        const glm::vec3 vel = physics->GetLinearVelocity(body);
        outVel3[0] = vel.x; outVel3[1] = vel.y; outVel3[2] = vel.z;
        return SDK::PhysicsStatus::Ok;
    };
    state.PhysicsApi.SetLinearVelocity = [](void* user, std::uint64_t owner, SDK::EntityRef entity, const float* vel3) -> SDK::PhysicsStatus {
        if (!IsFiniteFloat3(vel3)) return SDK::PhysicsStatus::InvalidArgument;
        PhysicsScene* physics = nullptr; PhysicsBodyHandle body{};
        const auto s = ValidatePhysicsBodyCall(user, owner, entity, physics, body);
        if (s != SDK::PhysicsStatus::Ok) return s;
        physics->SetLinearVelocity(body, { vel3[0], vel3[1], vel3[2] });
        return SDK::PhysicsStatus::Ok;
    };
    state.PhysicsApi.GetAngularVelocity = [](void* user, std::uint64_t owner, SDK::EntityRef entity, float* outVel3) -> SDK::PhysicsStatus {
        if (!outVel3) return SDK::PhysicsStatus::InvalidArgument;
        PhysicsScene* physics = nullptr; PhysicsBodyHandle body{};
        const auto s = ValidatePhysicsBodyCall(user, owner, entity, physics, body);
        if (s != SDK::PhysicsStatus::Ok) return s;
        const glm::vec3 vel = physics->GetAngularVelocity(body);
        outVel3[0] = vel.x; outVel3[1] = vel.y; outVel3[2] = vel.z;
        return SDK::PhysicsStatus::Ok;
    };
    state.PhysicsApi.SetAngularVelocity = [](void* user, std::uint64_t owner, SDK::EntityRef entity, const float* vel3) -> SDK::PhysicsStatus {
        if (!IsFiniteFloat3(vel3)) return SDK::PhysicsStatus::InvalidArgument;
        PhysicsScene* physics = nullptr; PhysicsBodyHandle body{};
        const auto s = ValidatePhysicsBodyCall(user, owner, entity, physics, body);
        if (s != SDK::PhysicsStatus::Ok) return s;
        physics->SetAngularVelocity(body, { vel3[0], vel3[1], vel3[2] });
        return SDK::PhysicsStatus::Ok;
    };
    state.PhysicsApi.CastRay = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                      const float* origin3, const float* dir3, float maxDistance,
                                      std::uint32_t layerMask, bool ignoreTriggers,
                                      SDK::EntityRef ignoreEntity, SDK::PhysicsRayHitPOD* outHit, bool* outHasHit) -> SDK::PhysicsStatus {
        if (!IsFiniteFloat3(origin3) || !IsFiniteFloat3(dir3) || !std::isfinite(maxDistance) || maxDistance <= 0.0f || !outHasHit)
            return SDK::PhysicsStatus::InvalidArgument;
        if (outHit && ((outHit->Version != 0 && outHit->Version != SDK::Version) ||
                       (outHit->StructSize != 0 && outHit->StructSize < sizeof(SDK::PhysicsRayHitPOD)))) {
            return SDK::PhysicsStatus::UnsupportedVersion;
        }
        *outHasHit = false;
        SceneData* sceneData = nullptr; Scene* runtimeScene = nullptr; PhysicsScene* physics = nullptr;
        const auto s = ValidatePhysicsSceneCall(user, owner, sceneId, sceneData, runtimeScene, physics);
        if (s != SDK::PhysicsStatus::Ok) return s;
        PhysicsBodyHandle ignoreBodyHandle{};
        const PhysicsQueryFilter filter = BuildPhysicsQueryFilter(
            *sceneData, sceneId, layerMask, ignoreTriggers, ignoreEntity, ignoreBodyHandle);
        RayCastHit hit;
        const bool hasHit = physics->CastRay(
            { origin3[0], origin3[1], origin3[2] },
            { dir3[0], dir3[1], dir3[2] },
            maxDistance, hit, filter);
        *outHasHit = hasHit;
        if (hasHit && outHit) {
            FillRayHitPOD(sceneId, *sceneData, hit, *outHit);
        }
        return SDK::PhysicsStatus::Ok;
    };
    state.PhysicsApi.SphereCast = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                         const float* origin3, float radius, const float* dir3, float maxDistance,
                                         std::uint32_t layerMask, bool ignoreTriggers,
                                         SDK::EntityRef ignoreEntity, SDK::PhysicsRayHitPOD* outHit, bool* outHasHit) -> SDK::PhysicsStatus {
        if (!IsFiniteFloat3(origin3) || !IsFiniteFloat3(dir3) || !std::isfinite(radius) || radius <= 0.0f ||
            !std::isfinite(maxDistance) || maxDistance <= 0.0f || !outHasHit)
            return SDK::PhysicsStatus::InvalidArgument;
        if (outHit && ((outHit->Version != 0 && outHit->Version != SDK::Version) ||
                       (outHit->StructSize != 0 && outHit->StructSize < sizeof(SDK::PhysicsRayHitPOD)))) {
            return SDK::PhysicsStatus::UnsupportedVersion;
        }
        *outHasHit = false;
        SceneData* sceneData = nullptr; Scene* runtimeScene = nullptr; PhysicsScene* physics = nullptr;
        const auto s = ValidatePhysicsSceneCall(user, owner, sceneId, sceneData, runtimeScene, physics);
        if (s != SDK::PhysicsStatus::Ok) return s;
        PhysicsBodyHandle ignoreBodyHandle{};
        const PhysicsQueryFilter filter = BuildPhysicsQueryFilter(
            *sceneData, sceneId, layerMask, ignoreTriggers, ignoreEntity, ignoreBodyHandle);
        RayCastHit hit;
        const bool hasHit = physics->SphereCast(
            { origin3[0], origin3[1], origin3[2] }, radius,
            { dir3[0], dir3[1], dir3[2] },
            maxDistance, hit, filter);
        *outHasHit = hasHit;
        if (hasHit && outHit) {
            FillRayHitPOD(sceneId, *sceneData, hit, *outHit);
        }
        return SDK::PhysicsStatus::Ok;
    };
    state.PhysicsApi.OverlapSphere = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                            const float* center3, float radius,
                                            std::uint32_t layerMask, bool ignoreTriggers,
                                            SDK::EntityRef* outEntities, std::uint32_t maxEntities, std::uint32_t* outCount) -> SDK::PhysicsStatus {
        if (!IsFiniteFloat3(center3) || !std::isfinite(radius) || radius <= 0.0f || !outCount ||
            (maxEntities > 0 && !outEntities)) {
            return SDK::PhysicsStatus::InvalidArgument;
        }
        *outCount = 0;
        SceneData* sceneData = nullptr; Scene* runtimeScene = nullptr; PhysicsScene* physics = nullptr;
        const auto s = ValidatePhysicsSceneCall(user, owner, sceneId, sceneData, runtimeScene, physics);
        if (s != SDK::PhysicsStatus::Ok) return s;
        PhysicsQueryFilter filter;
        filter.LayerMask = layerMask;
        filter.TriggerMode = ignoreTriggers ? QueryTriggerMode::Ignore : QueryTriggerMode::Include;
        std::vector<PhysicsOverlapHit> hits;
        physics->OverlapSphere({ center3[0], center3[1], center3[2] }, radius, hits, filter);
        std::vector<std::uint64_t> uuids;
        uuids.reserve(hits.size());
        for (const PhysicsOverlapHit& overlapHit : hits) {
            if (const Entity hitEnt = ScenePhysicsBridge::FindEntityByBodyID(*sceneData, overlapHit.Body)) {
                uuids.push_back(static_cast<std::uint64_t>(hitEnt.GetUUID()));
            }
        }
        std::sort(uuids.begin(), uuids.end());
        uuids.erase(std::unique(uuids.begin(), uuids.end()), uuids.end());
        *outCount = static_cast<std::uint32_t>(uuids.size());
        const std::uint32_t toWrite = std::min<std::uint32_t>(maxEntities, *outCount);
        for (std::uint32_t i = 0; i < toWrite; ++i) {
            outEntities[i] = SDK::EntityRef{ sceneId, uuids[i] };
        }
        return SDK::PhysicsStatus::Ok;
    };
}

} // namespace Kite::PluginServicesDetail
