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

#include "SplineRuntimeInternal.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace KiteSpline::Runtime {

std::unordered_map<SceneEntityKey, ExtrudeData*, SceneEntityKeyHash> SceneExtrudes;
std::unordered_map<SceneEntityKey, DeformerData*, SceneEntityKeyHash> SceneDeformers;

namespace {

void* ExtrudeCreate(void*, Kite::SDK::EntityRef entity, const char* bytes, std::uint32_t count) {
    try {
        auto value = std::make_unique<ExtrudeData>();
        if (count > 0u && (!bytes || !value->Read(std::string(bytes, count)))) return nullptr;
        value->SceneId = entity.Scene;
        value->EntityId = entity.Entity;
        if (entity.Scene != 0u && entity.Entity != 0u) {
            SceneExtrudes[{entity.Scene, entity.Entity}] = value.get();
            RebuildSplineExtrudePresentation(*value, false);
        }
        return value.release();
    } catch (...) {
        return nullptr;
    }
}

void ExtrudeDestroy(void*, void* value) {
    auto* data = static_cast<ExtrudeData*>(value);
    if (data) {
        DestroyExtrudeRuntimeHandles(*data);
        if (data->SceneId != 0u && data->EntityId != 0u) {
            const auto it = SceneExtrudes.find({data->SceneId, data->EntityId});
            if (it != SceneExtrudes.end() && it->second == data) SceneExtrudes.erase(it);
        }
    }
    delete data;
}

bool ExtrudeSerialize(void*, const void* value, Kite::SDK::TextSink sink, void* user) {
    try {
        if (!value || !sink) return false;
        const std::string text = static_cast<const ExtrudeData*>(value)->Write();
        return !text.empty() && sink(user, text.data(), static_cast<std::uint32_t>(text.size()));
    } catch (...) {
        return false;
    }
}

void* ExtrudeClone(void*,
                   const void* value,
                   Kite::SDK::EntityRef destination,
                   const Kite::SDK::EntityRemap* remaps,
                   std::uint32_t remapCount) {
    try {
        if (!value) return nullptr;
        auto copy = std::make_unique<ExtrudeData>(*static_cast<const ExtrudeData*>(value));
        copy->Running = false;
        copy->SceneId = destination.Scene;
        copy->EntityId = destination.Entity;
        copy->RenderProxyId = 0u;
        copy->ChunkRenderProxyIds.clear();
        copy->PhysicsBodyId = 0u;
        copy->GeometryDirty = true;
        copy->RemapEntities(remaps, remapCount);
        if (destination.Scene != 0u && destination.Entity != 0u) {
            SceneExtrudes[{destination.Scene, destination.Entity}] = copy.get();
            RebuildSplineExtrudePresentation(*copy, false);
        }
        return copy.release();
    } catch (...) {
        return nullptr;
    }
}

void ExtrudeStart(void*, void* value, Kite::SDK::EntityRef entity) {
    auto* data = static_cast<ExtrudeData*>(value);
    data->Running = true;
    data->SceneId = entity.Scene;
    data->EntityId = entity.Entity;
    RebuildSplineExtrudePresentation(*data, true);
}

void ExtrudeStop(void*, void* value, Kite::SDK::EntityRef) {
    auto* data = static_cast<ExtrudeData*>(value);
    data->Running = false;
    if (PhysicsService && PhysicsService->DestroyPluginBody && data->SceneId != 0u && data->PhysicsBodyId != 0u) {
        PhysicsService->DestroyPluginBody(PhysicsService->User, Owner, data->SceneId, data->PhysicsBodyId);
        data->PhysicsBodyId = 0u;
    }
}

void ExtrudeUpdate(void*, void* value, Kite::SDK::EntityRef, Kite::SDK::Phase phase, float) {
    if (!Services || !value || phase != Kite::SDK::Phase::Late) return;
    auto& data = *static_cast<ExtrudeData*>(value);
    if (data.Running && data.GeometryDirty) {
        RebuildSplineExtrudePresentation(data, true);
    }
}

void* DeformerCreate(void*, Kite::SDK::EntityRef entity, const char* bytes, std::uint32_t count) {
    try {
        auto value = std::make_unique<DeformerData>();
        if (count > 0u && (!bytes || !value->Read(std::string(bytes, count)))) return nullptr;
        value->SceneId = entity.Scene;
        value->EntityId = entity.Entity;
        if (entity.Scene != 0u && entity.Entity != 0u) {
            SceneDeformers[{entity.Scene, entity.Entity}] = value.get();
            RebuildSplineDeformerPresentation(*value, false);
        }
        return value.release();
    } catch (...) {
        return nullptr;
    }
}

void DeformerDestroy(void*, void* value) {
    auto* data = static_cast<DeformerData*>(value);
    if (data) {
        DestroyDeformerRuntimeHandles(*data);
        if (data->SceneId != 0u && data->EntityId != 0u) {
            const auto it = SceneDeformers.find({data->SceneId, data->EntityId});
            if (it != SceneDeformers.end() && it->second == data) SceneDeformers.erase(it);
        }
    }
    delete data;
}

bool DeformerSerialize(void*, const void* value, Kite::SDK::TextSink sink, void* user) {
    try {
        if (!value || !sink) return false;
        const std::string text = static_cast<const DeformerData*>(value)->Write();
        return !text.empty() && sink(user, text.data(), static_cast<std::uint32_t>(text.size()));
    } catch (...) {
        return false;
    }
}

void* DeformerClone(void*,
                    const void* value,
                    Kite::SDK::EntityRef destination,
                    const Kite::SDK::EntityRemap* remaps,
                    std::uint32_t remapCount) {
    try {
        if (!value) return nullptr;
        auto copy = std::make_unique<DeformerData>(*static_cast<const DeformerData*>(value));
        copy->Running = false;
        copy->SceneId = destination.Scene;
        copy->EntityId = destination.Entity;
        copy->RenderProxyId = 0u;
        copy->ChunkRenderProxyIds.clear();
        copy->PhysicsBodyId = 0u;
        copy->GeometryDirty = true;
        copy->RemapEntities(remaps, remapCount);
        if (destination.Scene != 0u && destination.Entity != 0u) {
            SceneDeformers[{destination.Scene, destination.Entity}] = copy.get();
            RebuildSplineDeformerPresentation(*copy, false);
        }
        return copy.release();
    } catch (...) {
        return nullptr;
    }
}

void DeformerStart(void*, void* value, Kite::SDK::EntityRef entity) {
    auto* data = static_cast<DeformerData*>(value);
    data->Running = true;
    data->SceneId = entity.Scene;
    data->EntityId = entity.Entity;
    RebuildSplineDeformerPresentation(*data, true);
}

void DeformerStop(void*, void* value, Kite::SDK::EntityRef) {
    auto* data = static_cast<DeformerData*>(value);
    data->Running = false;
    if (PhysicsService && PhysicsService->DestroyPluginBody && data->SceneId != 0u && data->PhysicsBodyId != 0u) {
        PhysicsService->DestroyPluginBody(PhysicsService->User, Owner, data->SceneId, data->PhysicsBodyId);
        data->PhysicsBodyId = 0u;
    }
}

void DeformerUpdate(void*, void* value, Kite::SDK::EntityRef, Kite::SDK::Phase phase, float) {
    if (!Services || !value || phase != Kite::SDK::Phase::Late) return;
    auto& data = *static_cast<DeformerData*>(value);
    if (data.Running && data.GeometryDirty) {
        RebuildSplineDeformerPresentation(data, true);
    }
}

} // namespace

void DestroyExtrudeRuntimeHandles(ExtrudeData& extrude) {
    if (ProcGeoService && ProcGeoService->DestroyMeshProxy && extrude.SceneId != 0u) {
        SyncProxySlotCount(extrude.SceneId, extrude.ChunkRenderProxyIds, 0u);
    }
    extrude.ChunkRenderProxyIds.clear();
    extrude.RenderProxyId = 0u;
    if (PhysicsService && PhysicsService->DestroyPluginBody && extrude.SceneId != 0u && extrude.PhysicsBodyId != 0u) {
        PhysicsService->DestroyPluginBody(PhysicsService->User, Owner, extrude.SceneId, extrude.PhysicsBodyId);
        extrude.PhysicsBodyId = 0u;
    }
}

void RebuildSplineExtrudePresentation(ExtrudeData& extrude,
                                      bool buildPhysicsIfReady,
                                      float stepMultiplier,
                                      std::uint32_t maxLods) {
    if (!extrude.Valid() || extrude.SceneId == 0u || extrude.EntityId == 0u) return;
    const std::uint64_t splineEid = (extrude.TargetSplineEntityUUID != 0u)
        ? extrude.TargetSplineEntityUUID
        : extrude.EntityId;

    const auto sIt = SceneSplines.find({extrude.SceneId, splineEid});
    if (sIt == SceneSplines.end() || !sIt->second || !sIt->second->Valid()) {
        DestroyExtrudeRuntimeHandles(extrude);
        extrude.GeometryDirty = false;
        return;
    }

    KiteSpline::NativeSpline eff = extrude.BuildEffectiveSpline(*sIt->second);
    if (std::isfinite(stepMultiplier) && stepMultiplier > 1.0f) {
        eff.Step = std::max(0.25f, eff.Step * stepMultiplier);
    }
    const std::uint32_t lodsToBuild = std::clamp<std::uint32_t>(maxLods, 1u, 3u);
    const KiteSpline::ExtrudedSplineResult extruded = KiteSpline::SplineExtruder::Build(eff, lodsToBuild);
    if (extruded.Chunks.empty()) {
        DestroyExtrudeRuntimeHandles(extrude);
        extrude.GeometryDirty = false;
        return;
    }

    std::memcpy(extrude.CachedBoundsMin.data(), extruded.LocalBoundsMin, sizeof(extruded.LocalBoundsMin));
    std::memcpy(extrude.CachedBoundsMax.data(), extruded.LocalBoundsMax, sizeof(extruded.LocalBoundsMax));

    if (ProcGeoService) {
        const bool separateEntity = (splineEid != extrude.EntityId);
        const Kite::SDK::Transform splineXf = separateEntity
            ? GetEntityWorldTransform(extrude.SceneId, splineEid)
            : Kite::SDK::Transform{};
        const Kite::SDK::Transform* overrideXf = separateEntity ? &splineXf : nullptr;

        SyncProxySlotCount(extrude.SceneId, extrude.ChunkRenderProxyIds, extruded.Chunks.size());
        for (std::size_t ci = 0u; ci < extruded.Chunks.size(); ++ci) {
            const auto& chunk = extruded.Chunks[ci];
            std::array<Kite::SDK::ProceduralMeshLODDescPOD, 4> lodDescs{};
            const std::uint32_t lodCount = static_cast<std::uint32_t>(
                std::min<std::size_t>(chunk.LODs.size(), lodDescs.size()));
            for (std::uint32_t i = 0u; i < lodCount; ++i) {
                lodDescs[i].StructSize = sizeof(Kite::SDK::ProceduralMeshLODDescPOD);
                lodDescs[i].Version = Kite::SDK::Version;
                lodDescs[i].Vertices = chunk.LODs[i].Vertices.data();
                lodDescs[i].VertexCount = static_cast<std::uint32_t>(chunk.LODs[i].Vertices.size());
                lodDescs[i].Indices = chunk.LODs[i].Indices.data();
                lodDescs[i].IndexCount = static_cast<std::uint32_t>(chunk.LODs[i].Indices.size());
                lodDescs[i].MaxDistance = chunk.LODs[i].MaxDistance;
            }
            const char* matPath = (chunk.MaterialSlot < extrude.MaterialSlots.size() &&
                                   !extrude.MaterialSlots[chunk.MaterialSlot].empty())
                ? extrude.MaterialSlots[chunk.MaterialSlot].c_str()
                : (extrude.MaterialPath.empty() ? nullptr : extrude.MaterialPath.c_str());
            UploadProxyChain(extrude.SceneId, extrude.EntityId, extrude.ChunkRenderProxyIds[ci],
                             lodDescs.data(), lodCount, chunk.LocalBoundsMin, chunk.LocalBoundsMax,
                             matPath, overrideXf);
        }
        extrude.RenderProxyId = extrude.ChunkRenderProxyIds.empty() ? 0u : extrude.ChunkRenderProxyIds[0];
    }

    if (buildPhysicsIfReady && extrude.GenerateCollider &&
        !extruded.PhysicsVerticesXYZ.empty() && !extruded.PhysicsIndices.empty()) {
        CreateOrReplaceStaticMeshCollider(
            extrude.SceneId, extrude.EntityId,
            extruded.PhysicsVerticesXYZ, extruded.PhysicsIndices, &extruded.PhysicsSurfaceTagIds,
            extrude.PhysicsBodyId, false, splineEid);
    } else if (PhysicsService && PhysicsService->DestroyPluginBody &&
               extrude.SceneId != 0u && extrude.PhysicsBodyId != 0u) {
        PhysicsService->DestroyPluginBody(PhysicsService->User, Owner, extrude.SceneId, extrude.PhysicsBodyId);
        extrude.PhysicsBodyId = 0u;
    }

    extrude.GeometryDirty = false;
}

void RelinkExtrudesForSpline(std::uint64_t sceneId, std::uint64_t splineEntityId) {
    for (const auto& [eKey, ePtr] : SceneExtrudes) {
        if (eKey.SceneId == sceneId && ePtr &&
            (ePtr->TargetSplineEntityUUID == splineEntityId ||
             (ePtr->TargetSplineEntityUUID == 0u && ePtr->EntityId == splineEntityId))) {
            RebuildSplineExtrudePresentation(*ePtr, ePtr->Running);
        }
    }
}

void RelinkExtrudesForSplinePreview(std::uint64_t sceneId, std::uint64_t splineEntityId) {
    for (const auto& [eKey, ePtr] : SceneExtrudes) {
        if (eKey.SceneId == sceneId && ePtr &&
            (ePtr->TargetSplineEntityUUID == splineEntityId ||
             (ePtr->TargetSplineEntityUUID == 0u && ePtr->EntityId == splineEntityId))) {
            RebuildSplineExtrudePresentation(*ePtr, false, 2.0f, 1u);
        }
    }
}

void DestroyDeformerRuntimeHandles(DeformerData& deformer) {
    if (ProcGeoService && ProcGeoService->DestroyMeshProxy && deformer.SceneId != 0u) {
        SyncProxySlotCount(deformer.SceneId, deformer.ChunkRenderProxyIds, 0u);
    }
    deformer.ChunkRenderProxyIds.clear();
    deformer.RenderProxyId = 0u;
    if (PhysicsService && PhysicsService->DestroyPluginBody && deformer.SceneId != 0u && deformer.PhysicsBodyId != 0u) {
        PhysicsService->DestroyPluginBody(PhysicsService->User, Owner, deformer.SceneId, deformer.PhysicsBodyId);
        deformer.PhysicsBodyId = 0u;
    }
}

void RebuildSplineDeformerPresentation(DeformerData& deformer, bool buildPhysicsIfReady) {
    if (!deformer.Valid() || deformer.SceneId == 0u || deformer.EntityId == 0u) return;
    const std::uint64_t splineEid = (deformer.TargetSplineEntityUUID != 0u)
        ? deformer.TargetSplineEntityUUID
        : deformer.EntityId;

    const auto sIt = SceneSplines.find({deformer.SceneId, splineEid});
    if (sIt == SceneSplines.end() || !sIt->second || !sIt->second->Valid()) {
        DestroyDeformerRuntimeHandles(deformer);
        deformer.GeometryDirty = false;
        return;
    }

    const KiteSpline::SplineArcLengthTable* localTable = GetOrBuildLocalSplineTable(*sIt->second);
    const CachedSourceMesh* srcMesh = deformer.MeshPath.empty()
        ? nullptr
        : ReadCachedSourceMeshGeometry(deformer.MeshPath);
    if (!localTable || !srcMesh) {
        DestroyDeformerRuntimeHandles(deformer);
        deformer.GeometryDirty = false;
        return;
    }

    const CachedSourceMesh* startCap = deformer.StartCapMeshPath.empty()
        ? nullptr
        : ReadCachedSourceMeshGeometry(deformer.StartCapMeshPath);
    const CachedSourceMesh* endCap = deformer.EndCapMeshPath.empty()
        ? nullptr
        : ReadCachedSourceMeshGeometry(deformer.EndCapMeshPath);

    KiteSpline::SplineMeshDeformOptions opts{};
    opts.CustomSpacing = deformer.Spacing;
    opts.DeformAxis = deformer.DeformAxis;
    opts.ScaleToSplineWidth = deformer.ScaleToWidth;
    opts.LateralOffset = deformer.LateralOffset;
    opts.VerticalOffset = deformer.VerticalOffset;
    opts.RangeStart01 = deformer.RangeStart;
    opts.RangeEnd01 = deformer.RangeEnd;
    opts.ChunkLength = deformer.ChunkLength;
    if (startCap) {
        opts.StartCapVertices = &startCap->Vertices;
        opts.StartCapIndices = &startCap->Indices;
        opts.StartCapBoundsMin3 = startCap->BoundsMin;
        opts.StartCapBoundsMax3 = startCap->BoundsMax;
    }
    if (endCap) {
        opts.EndCapVertices = &endCap->Vertices;
        opts.EndCapIndices = &endCap->Indices;
        opts.EndCapBoundsMin3 = endCap->BoundsMin;
        opts.EndCapBoundsMax3 = endCap->BoundsMax;
    }

    const KiteSpline::DeformedMeshResult deformed = KiteSpline::SplineMeshDeformer::DeformAlongSpline(
        *localTable,
        srcMesh->Vertices,
        srcMesh->Indices,
        srcMesh->BoundsMin,
        srcMesh->BoundsMax,
        opts);
    if (deformed.Vertices.empty() || deformed.Indices.empty()) {
        DestroyDeformerRuntimeHandles(deformer);
        deformer.GeometryDirty = false;
        return;
    }

    std::memcpy(deformer.CachedBoundsMin.data(), deformed.LocalBoundsMin, sizeof(deformed.LocalBoundsMin));
    std::memcpy(deformer.CachedBoundsMax.data(), deformed.LocalBoundsMax, sizeof(deformed.LocalBoundsMax));

    if (ProcGeoService) {
        const bool separateEntity = (splineEid != deformer.EntityId);
        const Kite::SDK::Transform splineXf = separateEntity
            ? GetEntityWorldTransform(deformer.SceneId, splineEid)
            : Kite::SDK::Transform{};
        const Kite::SDK::Transform* overrideXf = separateEntity ? &splineXf : nullptr;

        const char* defMat = !deformer.MaterialPath.empty()
            ? deformer.MaterialPath.c_str()
            : (sIt->second->MaterialPath.empty() ? nullptr : sIt->second->MaterialPath.c_str());

        const std::size_t chunkCount = deformed.Chunks.empty() ? 1u : deformed.Chunks.size();
        SyncProxySlotCount(deformer.SceneId, deformer.ChunkRenderProxyIds, chunkCount);

        for (std::size_t ci = 0u; ci < chunkCount; ++ci) {
            Kite::SDK::ProceduralMeshLODDescPOD lod0{};
            lod0.StructSize = sizeof(lod0);
            lod0.Version = Kite::SDK::Version;
            lod0.MaxDistance = 250.0f;
            const float* bmin = deformed.LocalBoundsMin;
            const float* bmax = deformed.LocalBoundsMax;
            if (!deformed.Chunks.empty()) {
                const auto& ch = deformed.Chunks[ci];
                lod0.Vertices = ch.Vertices.data();
                lod0.VertexCount = static_cast<std::uint32_t>(ch.Vertices.size());
                lod0.Indices = ch.Indices.data();
                lod0.IndexCount = static_cast<std::uint32_t>(ch.Indices.size());
                bmin = ch.LocalBoundsMin;
                bmax = ch.LocalBoundsMax;
            } else {
                lod0.Vertices = deformed.Vertices.data();
                lod0.VertexCount = static_cast<std::uint32_t>(deformed.Vertices.size());
                lod0.Indices = deformed.Indices.data();
                lod0.IndexCount = static_cast<std::uint32_t>(deformed.Indices.size());
            }
            UploadProxyChain(deformer.SceneId, deformer.EntityId, deformer.ChunkRenderProxyIds[ci],
                             &lod0, 1u, bmin, bmax, defMat, overrideXf);
        }
        deformer.RenderProxyId = deformer.ChunkRenderProxyIds.empty() ? 0u : deformer.ChunkRenderProxyIds[0];
    }

    if (buildPhysicsIfReady && deformer.GenerateCollider &&
        !deformed.PhysicsVerticesXYZ.empty() && !deformed.PhysicsIndices.empty()) {
        CreateOrReplaceStaticMeshCollider(
            deformer.SceneId, deformer.EntityId,
            deformed.PhysicsVerticesXYZ, deformed.PhysicsIndices, nullptr,
            deformer.PhysicsBodyId, false, splineEid);
    } else if (PhysicsService && PhysicsService->DestroyPluginBody &&
               deformer.SceneId != 0u && deformer.PhysicsBodyId != 0u) {
        PhysicsService->DestroyPluginBody(PhysicsService->User, Owner, deformer.SceneId, deformer.PhysicsBodyId);
        deformer.PhysicsBodyId = 0u;
    }

    deformer.GeometryDirty = false;
}

void RelinkDeformersForSpline(std::uint64_t sceneId, std::uint64_t splineEntityId) {
    for (const auto& [dKey, dPtr] : SceneDeformers) {
        if (dKey.SceneId == sceneId && dPtr &&
            (dPtr->TargetSplineEntityUUID == splineEntityId ||
             (dPtr->TargetSplineEntityUUID == 0u && dPtr->EntityId == splineEntityId))) {
            RebuildSplineDeformerPresentation(*dPtr, dPtr->Running);
        }
    }
}

void RegisterExtrudeAndDeformerHooks(Kite::SDK::ComponentType& outExtrude,
                                     Kite::SDK::ComponentType& outDeformer) {
    outExtrude = {};
    outExtrude.StructSize = sizeof(outExtrude);
    outExtrude.TypeId = "kite.spline/SplineExtrude";
    outExtrude.Schema = 1;
    outExtrude.Required = true;
    outExtrude.ContainsEntityReferences = true;
    outExtrude.Create = ExtrudeCreate;
    outExtrude.Destroy = ExtrudeDestroy;
    outExtrude.Serialize = ExtrudeSerialize;
    outExtrude.Clone = ExtrudeClone;
    outExtrude.Start = ExtrudeStart;
    outExtrude.Stop = ExtrudeStop;
    outExtrude.Update = ExtrudeUpdate;

    outDeformer = {};
    outDeformer.StructSize = sizeof(outDeformer);
    outDeformer.TypeId = "kite.spline/SplineMeshDeformer";
    outDeformer.Schema = 1;
    outDeformer.Required = true;
    outDeformer.ContainsEntityReferences = true;
    outDeformer.Create = DeformerCreate;
    outDeformer.Destroy = DeformerDestroy;
    outDeformer.Serialize = DeformerSerialize;
    outDeformer.Clone = DeformerClone;
    outDeformer.Start = DeformerStart;
    outDeformer.Stop = DeformerStop;
    outDeformer.Update = DeformerUpdate;
}

} // namespace KiteSpline::Runtime
