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

#include "SceneExtractionInternal.hpp"

#include <Kite/Scene.hpp>
#include <Kite/SceneDestructionSystem.hpp>
#include <Kite/DestructibleMeshAsset.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIMesh.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace Kite::Detail::SceneExtract {
namespace {

    std::atomic<bool> g_ForceDeferDestructionUpload{ false };

    struct ChunkMeshCacheKey {
        std::uintptr_t AssetKey = 0;
        uint32_t ChunkIndex = 0u;
        uint32_t MaterialSlot = 0u;
        uint64_t DeviceEpoch = 0ull;

        bool operator==(const ChunkMeshCacheKey& o) const noexcept {
            return AssetKey == o.AssetKey && ChunkIndex == o.ChunkIndex &&
                   MaterialSlot == o.MaterialSlot && DeviceEpoch == o.DeviceEpoch;
        }
    };

    struct ChunkMeshCacheKeyHasher {
        size_t operator()(const ChunkMeshCacheKey& k) const noexcept {
            size_t h = static_cast<size_t>(k.AssetKey);
            h ^= static_cast<size_t>(k.ChunkIndex) * 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
            h ^= static_cast<size_t>(k.MaterialSlot) * 0x517cc1b727220a95ull + (h << 6) + (h >> 2);
            h ^= static_cast<size_t>(k.DeviceEpoch) * 0xbf58476d1ce4e5b9ull + (h << 6) + (h >> 2);
            return h;
        }
    };

    struct CachedChunkMesh {
        bool Empty = false;
        std::shared_ptr<RHI::RHIMesh> Mesh;
        std::shared_ptr<const RHI::RHIMeshView> View;
        glm::vec3 LocalMin{ 0.0f };
        glm::vec3 LocalMax{ 0.0f };
    };

    struct StaticBatchCacheKey {
        std::uintptr_t EntityKey = 0;
        uint32_t MaterialSlot = 0u;
        uint64_t DeviceEpoch = 0ull;

        bool operator==(const StaticBatchCacheKey& o) const noexcept {
            return EntityKey == o.EntityKey && MaterialSlot == o.MaterialSlot && DeviceEpoch == o.DeviceEpoch;
        }
    };

    struct StaticBatchCacheKeyHasher {
        size_t operator()(const StaticBatchCacheKey& k) const noexcept {
            size_t h = static_cast<size_t>(k.EntityKey);
            h ^= static_cast<size_t>(k.MaterialSlot) * 0x517cc1b727220a95ull + (h << 6) + (h >> 2);
            h ^= static_cast<size_t>(k.DeviceEpoch) * 0xbf58476d1ce4e5b9ull + (h << 6) + (h >> 2);
            return h;
        }
    };

    struct CachedStaticBatchMesh {
        uint64_t StaticVersion = 0ull;
        CachedChunkMesh Mesh;
    };

    struct DestructionMeshCacheState {
        std::mutex Mutex;
        uint64_t DeviceEpoch = 0ull;
        std::unordered_map<ChunkMeshCacheKey, CachedChunkMesh, ChunkMeshCacheKeyHasher> Chunks;
        std::unordered_map<StaticBatchCacheKey, CachedStaticBatchMesh, StaticBatchCacheKeyHasher> StaticBatches;
    };

    DestructionMeshCacheState& GetDestructionMeshCache() {
        static DestructionMeshCacheState s_Cache;
        return s_Cache;
    }

    uint64_t MakeChunkSubInstanceKey(std::uintptr_t assetKey, uint32_t chunkIdx, uint32_t slot) noexcept {
        uint64_t h = (static_cast<uint64_t>(assetKey) ^ 0x4445535452554354ull) * 0xbf58476d1ce4e5b9ull;
        h ^= (static_cast<uint64_t>(chunkIdx) * 0x9e3779b97f4a7c15ull) ^ (static_cast<uint64_t>(slot) << 32);
        h ^= (h >> 30);
        h *= 0x94d049bb133111ebull;
        h ^= (h >> 31);
        return (h != 0ull) ? h : 1ull;
    }

    bool TryLookupCachedChunkMesh(std::uintptr_t assetKey,
                                  uint32_t chunkIndex,
                                  uint32_t materialSlot,
                                  uint64_t deviceEpoch,
                                  CachedChunkMesh& outCopy) {
        auto& cache = GetDestructionMeshCache();
        const ChunkMeshCacheKey key{ assetKey, chunkIndex, materialSlot, deviceEpoch };
        std::lock_guard<std::mutex> lock(cache.Mutex);
        if (cache.DeviceEpoch != deviceEpoch) {
            cache.Chunks.clear();
            cache.StaticBatches.clear();
            cache.DeviceEpoch = deviceEpoch;
            return false;
        }
        if (auto it = cache.Chunks.find(key); it != cache.Chunks.end()) {
            outCopy = it->second;
            return true;
        }
        return false;
    }

    void StoreCachedChunkMesh(std::uintptr_t assetKey,
                              uint32_t chunkIndex,
                              uint32_t materialSlot,
                              uint64_t deviceEpoch,
                              CachedChunkMesh built) {
        auto& cache = GetDestructionMeshCache();
        const ChunkMeshCacheKey key{ assetKey, chunkIndex, materialSlot, deviceEpoch };
        std::lock_guard<std::mutex> lock(cache.Mutex);
        if (cache.DeviceEpoch != deviceEpoch) {
            cache.Chunks.clear();
            cache.StaticBatches.clear();
            cache.DeviceEpoch = deviceEpoch;
        }
        if (cache.Chunks.size() >= 4096u) {
            cache.Chunks.clear();
        }
        cache.Chunks[key] = std::move(built);
    }

    bool TryLookupCachedStaticBatch(std::uintptr_t entityKey,
                                    uint32_t materialSlot,
                                    uint64_t staticVersion,
                                    uint64_t deviceEpoch,
                                    CachedChunkMesh& outCopy) {
        auto& cache = GetDestructionMeshCache();
        const StaticBatchCacheKey key{ entityKey, materialSlot, deviceEpoch };
        std::lock_guard<std::mutex> lock(cache.Mutex);
        if (cache.DeviceEpoch != deviceEpoch) {
            cache.Chunks.clear();
            cache.StaticBatches.clear();
            cache.DeviceEpoch = deviceEpoch;
            return false;
        }
        if (auto it = cache.StaticBatches.find(key); it != cache.StaticBatches.end() &&
            it->second.StaticVersion == staticVersion) {
            outCopy = it->second.Mesh;
            return true;
        }
        return false;
    }

    void StoreCachedStaticBatch(std::uintptr_t entityKey,
                                uint32_t materialSlot,
                                uint64_t staticVersion,
                                uint64_t deviceEpoch,
                                CachedChunkMesh built) {
        auto& cache = GetDestructionMeshCache();
        const StaticBatchCacheKey key{ entityKey, materialSlot, deviceEpoch };
        std::lock_guard<std::mutex> lock(cache.Mutex);
        if (cache.DeviceEpoch != deviceEpoch) {
            cache.Chunks.clear();
            cache.StaticBatches.clear();
            cache.DeviceEpoch = deviceEpoch;
        }
        if (cache.StaticBatches.size() >= 1024u) {
            cache.StaticBatches.clear();
        }
        cache.StaticBatches[key] = CachedStaticBatchMesh{ staticVersion, std::move(built) };
    }

    bool BuildStaticBatchSlotGeometry(const DestructibleMeshData* asset,
                                      const std::vector<uint32_t>& chunkIndices,
                                      uint32_t materialSlot,
                                      std::vector<RHI::RHIVertex3D>& outVerts,
                                      std::vector<uint32_t>& outIndices,
                                      std::unordered_map<uint32_t, uint32_t>& scratchRemap,
                                      glm::vec3& outLocalMin,
                                      glm::vec3& outLocalMax) {
        outVerts.clear();
        outIndices.clear();
        outLocalMin = glm::vec3(1e30f);
        outLocalMax = glm::vec3(-1e30f);
        if (!asset || chunkIndices.empty()) return false;

        constexpr glm::vec4 slotTint(1.0f, 1.0f, 1.0f, 1.0f);
        bool anyBounds = false;
        for (const uint32_t chunkIndex : chunkIndices) {
            if (chunkIndex >= asset->Chunks.size()) continue;
            scratchRemap.clear(); // Prevent cross-chunk vertex welding (each chunk shifts by its own Centroid)
            const auto& chunk = asset->Chunks[chunkIndex];
            const uint32_t idxEnd = chunk.IndexOffset + chunk.IndexCount;
            bool chunkHasTris = false;

            for (uint32_t i = chunk.IndexOffset; i + 2u < idxEnd && i + 2u < asset->Indices.size(); i += 3u) {
                const uint32_t i0 = asset->Indices[i];
                const uint32_t i1 = asset->Indices[i + 1u];
                const uint32_t i2 = asset->Indices[i + 2u];
                if (i0 >= asset->Vertices.size() || i1 >= asset->Vertices.size() || i2 >= asset->Vertices.size()) {
                    continue;
                }
                if (asset->Vertices[i0].MaterialSlot != materialSlot) continue;

                chunkHasTris = true;
                const uint32_t tri[3] = { i0, i1, i2 };
                for (uint32_t srcIdx : tri) {
                    auto [it, inserted] = scratchRemap.try_emplace(srcIdx, static_cast<uint32_t>(outVerts.size()));
                    if (inserted) {
                        const auto& sv = asset->Vertices[srcIdx];
                        RHI::RHIVertex3D rv{};
                        rv.Position = sv.Position + chunk.Centroid;
                        rv.Normal = sv.Normal;
                        rv.Tangent = glm::vec4(sv.Tangent, 1.0f);
                        rv.TexCoord = sv.UV;
                        rv.Color = slotTint;
                        outVerts.push_back(rv);
                    }
                    outIndices.push_back(it->second);
                }
            }
            if (chunkHasTris) {
                outLocalMin = glm::min(outLocalMin, chunk.BoundsMin + chunk.Centroid);
                outLocalMax = glm::max(outLocalMax, chunk.BoundsMax + chunk.Centroid);
                anyBounds = true;
            }
        }
        if (!anyBounds) {
            outLocalMin = glm::vec3(0.0f);
            outLocalMax = glm::vec3(0.0f);
        }
        return !outVerts.empty() && !outIndices.empty();
    }

    bool BuildChunkSlotGeometry(const DestructibleMeshData* asset,
                                uint32_t chunkIndex,
                                uint32_t materialSlot,
                                std::vector<RHI::RHIVertex3D>& outVerts,
                                std::vector<uint32_t>& outIndices,
                                std::unordered_map<uint32_t, uint32_t>& scratchRemap,
                                glm::vec3& outLocalMin,
                                glm::vec3& outLocalMax) {
        outVerts.clear();
        outIndices.clear();
        scratchRemap.clear();
        if (!asset || chunkIndex >= asset->Chunks.size()) return false;

        const auto& chunk = asset->Chunks[chunkIndex];
        outLocalMin = chunk.BoundsMin;
        outLocalMax = chunk.BoundsMax;

        const uint32_t idxEnd = chunk.IndexOffset + chunk.IndexCount;
        // Keep vertex color neutral white so PBR materials match intact meshes without darkening.
        constexpr glm::vec4 slotTint(1.0f, 1.0f, 1.0f, 1.0f);

        for (uint32_t i = chunk.IndexOffset; i + 2u < idxEnd && i + 2u < asset->Indices.size(); i += 3u) {
            const uint32_t i0 = asset->Indices[i];
            const uint32_t i1 = asset->Indices[i + 1u];
            const uint32_t i2 = asset->Indices[i + 2u];
            if (i0 >= asset->Vertices.size() || i1 >= asset->Vertices.size() || i2 >= asset->Vertices.size()) {
                continue;
            }
            if (asset->Vertices[i0].MaterialSlot != materialSlot) continue;

            const uint32_t tri[3] = { i0, i1, i2 };
            for (uint32_t srcIdx : tri) {
                auto [it, inserted] = scratchRemap.try_emplace(srcIdx, static_cast<uint32_t>(outVerts.size()));
                if (inserted) {
                    const auto& sv = asset->Vertices[srcIdx];
                    RHI::RHIVertex3D rv{};
                    rv.Position = sv.Position;
                    rv.Normal = sv.Normal;
                    rv.Tangent = glm::vec4(sv.Tangent, 1.0f);
                    rv.TexCoord = sv.UV;
                    rv.Color = slotTint;
                    outVerts.push_back(rv);
                }
                outIndices.push_back(it->second);
            }
        }
        return !outVerts.empty() && !outIndices.empty();
    }

} // namespace

bool SyncCachedDestructionChunkMesh(const PendingDestructionMeshJob& job,
                                    uint64_t deviceEpoch,
                                    std::shared_ptr<RHI::RHIMesh>& outMesh,
                                    std::shared_ptr<const RHI::RHIMeshView>& outView) {
    CachedChunkMesh cached;
    const bool hit = job.IsStaticBatch
        ? TryLookupCachedStaticBatch(job.AssetKey, job.MaterialSlot, job.StaticVersion, deviceEpoch, cached)
        : TryLookupCachedChunkMesh(job.AssetKey, job.ChunkIndex, job.MaterialSlot, deviceEpoch, cached);
    if (hit) {
        if (cached.Empty || !cached.Mesh || !cached.View || !cached.View->IsValid()) {
            return false;
        }
        outMesh = std::move(cached.Mesh);
        outView = std::move(cached.View);
        return true;
    }

    CachedChunkMesh built;
    built.LocalMin = job.LocalMin;
    built.LocalMax = job.LocalMax;
    if (job.Vertices.empty() || job.Indices.empty()) {
        built.Empty = true;
        if (job.IsStaticBatch) {
            StoreCachedStaticBatch(job.AssetKey, job.MaterialSlot, job.StaticVersion, deviceEpoch, std::move(built));
        } else {
            StoreCachedChunkMesh(job.AssetKey, job.ChunkIndex, job.MaterialSlot, deviceEpoch, std::move(built));
        }
        return false;
    }

    auto mesh = std::make_shared<RHI::RHIMesh>();
    if (!mesh->Init(job.Vertices, job.Indices, job.DebugName)) {
        built.Empty = true;
        if (job.IsStaticBatch) {
            StoreCachedStaticBatch(job.AssetKey, job.MaterialSlot, job.StaticVersion, deviceEpoch, std::move(built));
        } else {
            StoreCachedChunkMesh(job.AssetKey, job.ChunkIndex, job.MaterialSlot, deviceEpoch, std::move(built));
        }
        return false;
    }

    built.View = mesh->CaptureView();
    built.Mesh = std::move(mesh);
    outMesh = built.Mesh;
    outView = built.View;
    if (job.IsStaticBatch) {
        StoreCachedStaticBatch(job.AssetKey, job.MaterialSlot, job.StaticVersion, deviceEpoch, std::move(built));
    } else {
        StoreCachedChunkMesh(job.AssetKey, job.ChunkIndex, job.MaterialSlot, deviceEpoch, std::move(built));
    }
    return outMesh && outMesh->IsValid() && outView && outView->IsValid();
}

void ExtractDestructibleChunks(const Scene& scene,
                               const PresentationMotionResolver& motionResolver,
                               RenderWorld& world) {
    const auto& dsys = scene.GetDestructionSystem();
    if (!dsys.HasAnyActiveDraws()) return; // Zero overhead when no destructible is fractured or previewed

    std::vector<DestructibleStaticBatchDraw> staticBatches;
    staticBatches.reserve(8u);
    dsys.CollectActiveStaticBatches(staticBatches);

    std::vector<DestructibleChunkDrawInstance> draws;
    draws.reserve(64u);
    dsys.CollectActiveDynamicAndPreviewDraws(draws, scene.GetPhysicsScene());
    if (staticBatches.empty() && draws.empty()) return;

    auto& device = RHI::RHIDevice::Get();
    const bool nativeReady = device.IsNativeReady();
    if (!nativeReady) return;

    const bool canCreateGPU = device.CanCreateResources() &&
                              !g_ForceDeferDestructionUpload.load(std::memory_order_relaxed);
    const uint64_t deviceEpoch = device.GetEpoch();

    auto ensurePendingPayload = [&]() -> PendingProceduralExtractionPayload& {
        if (!world.PendingProceduralResources) {
            auto payload = std::make_shared<PendingProceduralExtractionPayload>();
            payload->DeviceEpoch = deviceEpoch;
            world.PendingProceduralResources = std::move(payload);
        }
        return *std::static_pointer_cast<PendingProceduralExtractionPayload>(world.PendingProceduralResources);
    };

    std::vector<RHI::RHIVertex3D> scratchVerts;
    std::vector<uint32_t> scratchIndices;
    std::unordered_map<uint32_t, uint32_t> scratchRemap;
    std::unordered_map<std::string, RenderMaterialRecord> resolvedMats;
    ResolvedProceduralTextureMap emptyTexMap;

    auto resolveSlotMat = [&](const DestructibleMeshData* asset, uint32_t slot, float fadeAlpha) -> RenderMaterialRecord {
        const std::string& matPath = (slot == 0u) ? asset->ExteriorMaterialPath : asset->InteriorMaterialPath;
        RenderMaterialRecord matRec{};
        if (!matPath.empty()) {
            auto it = resolvedMats.find(matPath);
            if (it == resolvedMats.end()) {
                RenderMaterialRecord tmp{};
                ResolveProceduralMaterialRecord(matPath, {}, {}, 1ull, emptyTexMap, tmp);
                if (!tmp.RHIMaterialAsset && !tmp.UseMaterialGraph) {
                    tmp.AlbedoColor = (slot == 0u)
                        ? glm::vec4(0.68f, 0.67f, 0.64f, 1.0f)
                        : glm::vec4(0.46f, 0.43f, 0.40f, 1.0f);
                    tmp.Roughness = (slot == 0u) ? 0.85f : 0.95f;
                    tmp.Metallic = 0.0f;
                }
                it = resolvedMats.emplace(matPath, std::move(tmp)).first;
            }
            matRec = it->second;
        } else {
            matRec.AlbedoColor = (slot == 0u)
                ? glm::vec4(0.68f, 0.67f, 0.64f, 1.0f)
                : glm::vec4(0.46f, 0.43f, 0.40f, 1.0f);
            matRec.Roughness = (slot == 0u) ? 0.85f : 0.95f;
            matRec.Metallic = 0.0f;
        }
        matRec.AlbedoColor.a *= fadeAlpha;
        return matRec;
    };

    const glm::dvec3 originD = motionResolver.ApplyOrigin ? motionResolver.ViewOriginD : glm::dvec3(0.0);

    // 1. Batched StaticGrounded chunks (<= 2 draw calls per fractured entity: exterior + interior)
    for (const auto& batch : staticBatches) {
        if (!batch.Asset || batch.GroundedChunkIndices.empty()) continue;

        glm::mat4 relWorld = batch.BaseWorldTransform;
        if (motionResolver.ApplyOrigin) {
            relWorld[3] = glm::vec4(glm::vec3(glm::dvec3(glm::vec3(relWorld[3])) - originD), 1.0f);
        }

        for (uint32_t slot = 0u; slot < 2u; ++slot) {
            CachedChunkMesh cached;
            bool deferUpload = false;
            std::vector<RHI::RHIVertex3D> deferredVerts;
            std::vector<uint32_t> deferredIndices;
            std::string debugName;

            if (TryLookupCachedStaticBatch(batch.EntityKey, slot, batch.StaticVersion, deviceEpoch, cached)) {
                if (cached.Empty || !cached.Mesh || !cached.View || !cached.View->IsValid()) {
                    continue;
                }
            } else {
                glm::vec3 localMin{ 0.0f };
                glm::vec3 localMax{ 0.0f };
                if (!BuildStaticBatchSlotGeometry(batch.Asset, batch.GroundedChunkIndices, slot,
                                                  scratchVerts, scratchIndices, scratchRemap,
                                                  localMin, localMax)) {
                    CachedChunkMesh emptyEntry;
                    emptyEntry.Empty = true;
                    emptyEntry.LocalMin = localMin;
                    emptyEntry.LocalMax = localMax;
                    StoreCachedStaticBatch(batch.EntityKey, slot, batch.StaticVersion, deviceEpoch, std::move(emptyEntry));
                    continue;
                }

                debugName = "DestructStaticBatch_" + batch.Asset->Name + "_S" + std::to_string(slot);
                cached.LocalMin = localMin;
                cached.LocalMax = localMax;

                if (canCreateGPU) {
                    PendingDestructionMeshJob job;
                    job.AssetKey = batch.EntityKey;
                    job.MaterialSlot = slot;
                    job.IsStaticBatch = true;
                    job.StaticVersion = batch.StaticVersion;
                    job.LocalMin = localMin;
                    job.LocalMax = localMax;
                    job.Vertices = std::move(scratchVerts);
                    job.Indices = std::move(scratchIndices);
                    job.DebugName = std::move(debugName);
                    if (!SyncCachedDestructionChunkMesh(job, deviceEpoch, cached.Mesh, cached.View)) {
                        continue;
                    }
                } else {
                    deferUpload = true;
                    deferredVerts = std::move(scratchVerts);
                    deferredIndices = std::move(scratchIndices);
                }
            }

            RenderMaterialRecord matRec = resolveSlotMat(batch.Asset, slot, 1.0f);

            RenderMeshRecord meshRec{};
            meshRec.MeshURI = "destructible://" + batch.Asset->Name + "/static/s" + std::to_string(slot);
            if (!deferUpload) {
                meshRec.NativeMesh = cached.Mesh;
                meshRec.NativeView = cached.View;
            }
            meshRec.HasProceduralLocalBounds = true;
            meshRec.ProceduralLocalBoundsMin = cached.LocalMin;
            meshRec.ProceduralLocalBoundsMax = cached.LocalMax;

            RenderMeshInstance rmi{};
            rmi.SubInstanceKey = MakeChunkSubInstanceKey(batch.EntityKey, 0xFFFF0000u, slot);
            rmi.WorldTransform = relWorld;
            rmi.PrevWorldTransform = relWorld;
            rmi.HasMotionHistory = false;
            rmi.CastsShadows = true;

            const auto& pushed = world.EmplaceMeshInstance(rmi, std::move(meshRec), std::move(matRec));
            if (deferUpload) {
                PendingDestructionMeshJob job;
                job.AssetKey = batch.EntityKey;
                job.MaterialSlot = slot;
                job.MeshIndex = pushed.MeshIndex;
                job.IsStaticBatch = true;
                job.StaticVersion = batch.StaticVersion;
                job.LocalMin = cached.LocalMin;
                job.LocalMax = cached.LocalMax;
                job.Vertices = std::move(deferredVerts);
                job.Indices = std::move(deferredIndices);
                job.DebugName = std::move(debugName);
                ensurePendingPayload().DestructionMeshJobs.push_back(std::move(job));
            }
        }
    }

    // 2. Dynamic flying chunks & editor exploded-view previews (per-chunk cached)
    for (const auto& draw : draws) {
        if (!draw.Asset || draw.FadeAlpha <= 0.01f) continue;
        const std::uintptr_t assetKey = reinterpret_cast<std::uintptr_t>(draw.Asset);

        glm::mat4 relWorld = draw.WorldTransform;
        if (motionResolver.ApplyOrigin) {
            relWorld[3] = glm::vec4(glm::vec3(glm::dvec3(glm::vec3(relWorld[3])) - originD), 1.0f);
        }

        for (uint32_t slot = 0u; slot < 2u; ++slot) {
            CachedChunkMesh cached;
            bool deferUpload = false;
            std::vector<RHI::RHIVertex3D> deferredVerts;
            std::vector<uint32_t> deferredIndices;
            std::string debugName;

            if (TryLookupCachedChunkMesh(assetKey, draw.ChunkIndex, slot, deviceEpoch, cached)) {
                if (cached.Empty || !cached.Mesh || !cached.View || !cached.View->IsValid()) {
                    continue;
                }
            } else {
                glm::vec3 localMin{ 0.0f };
                glm::vec3 localMax{ 0.0f };
                if (!BuildChunkSlotGeometry(draw.Asset, draw.ChunkIndex, slot,
                                            scratchVerts, scratchIndices, scratchRemap,
                                            localMin, localMax)) {
                    CachedChunkMesh emptyEntry;
                    emptyEntry.Empty = true;
                    emptyEntry.LocalMin = localMin;
                    emptyEntry.LocalMax = localMax;
                    StoreCachedChunkMesh(assetKey, draw.ChunkIndex, slot, deviceEpoch, std::move(emptyEntry));
                    continue;
                }

                debugName = "DestructChunk_" + std::to_string(draw.ChunkIndex) + "_S" + std::to_string(slot);
                cached.LocalMin = localMin;
                cached.LocalMax = localMax;

                if (canCreateGPU) {
                    PendingDestructionMeshJob job;
                    job.AssetKey = assetKey;
                    job.ChunkIndex = draw.ChunkIndex;
                    job.MaterialSlot = slot;
                    job.LocalMin = localMin;
                    job.LocalMax = localMax;
                    job.Vertices = std::move(scratchVerts);
                    job.Indices = std::move(scratchIndices);
                    job.DebugName = std::move(debugName);
                    if (!SyncCachedDestructionChunkMesh(job, deviceEpoch, cached.Mesh, cached.View)) {
                        continue;
                    }
                } else {
                    deferUpload = true;
                    deferredVerts = std::move(scratchVerts);
                    deferredIndices = std::move(scratchIndices);
                }
            }

            const std::string& matPath = (slot == 0u)
                ? draw.Asset->ExteriorMaterialPath
                : draw.Asset->InteriorMaterialPath;

            RenderMaterialRecord matRec{};
            if (!matPath.empty()) {
                auto it = resolvedMats.find(matPath);
                if (it == resolvedMats.end()) {
                    RenderMaterialRecord tmp{};
                    ResolveProceduralMaterialRecord(matPath, {}, {}, 1ull, emptyTexMap, tmp);
                    if (!tmp.RHIMaterialAsset && !tmp.UseMaterialGraph) {
                        tmp.AlbedoColor = (slot == 0u)
                            ? glm::vec4(0.68f, 0.67f, 0.64f, 1.0f)
                            : glm::vec4(0.46f, 0.43f, 0.40f, 1.0f);
                        tmp.Roughness = (slot == 0u) ? 0.85f : 0.95f;
                        tmp.Metallic = 0.0f;
                    }
                    it = resolvedMats.emplace(matPath, std::move(tmp)).first;
                }
                matRec = it->second;
            } else {
                matRec.AlbedoColor = (slot == 0u)
                    ? glm::vec4(0.68f, 0.67f, 0.64f, 1.0f)
                    : glm::vec4(0.46f, 0.43f, 0.40f, 1.0f);
                matRec.Roughness = (slot == 0u) ? 0.85f : 0.95f;
                matRec.Metallic = 0.0f;
            }
            matRec.AlbedoColor.a *= draw.FadeAlpha;

            RenderMeshRecord meshRec{};
            meshRec.MeshURI = "destructible://" + draw.Asset->Name + "/" +
                              std::to_string(draw.ChunkIndex) + "/s" + std::to_string(slot);
            if (!deferUpload) {
                meshRec.NativeMesh = cached.Mesh;
                meshRec.NativeView = cached.View;
            }
            meshRec.HasProceduralLocalBounds = true;
            meshRec.ProceduralLocalBoundsMin = cached.LocalMin;
            meshRec.ProceduralLocalBoundsMax = cached.LocalMax;

            RenderMeshInstance rmi{};
            rmi.SubInstanceKey = MakeChunkSubInstanceKey(assetKey, draw.ChunkIndex, slot);
            rmi.WorldTransform = relWorld;
            rmi.PrevWorldTransform = relWorld;
            rmi.HasMotionHistory = false;
            rmi.CastsShadows = true;

            const auto& pushed = world.EmplaceMeshInstance(rmi, std::move(meshRec), std::move(matRec));
            if (deferUpload) {
                PendingDestructionMeshJob job;
                job.AssetKey = assetKey;
                job.ChunkIndex = draw.ChunkIndex;
                job.MaterialSlot = slot;
                job.MeshIndex = pushed.MeshIndex;
                job.LocalMin = cached.LocalMin;
                job.LocalMax = cached.LocalMax;
                job.Vertices = std::move(deferredVerts);
                job.Indices = std::move(deferredIndices);
                job.DebugName = std::move(debugName);
                ensurePendingPayload().DestructionMeshJobs.push_back(std::move(job));
            }
        }
    }
}

} // namespace Kite::Detail::SceneExtract

namespace Kite {

void SetForceDeferDestructionMeshUploadForTest(bool enable) {
    Detail::SceneExtract::g_ForceDeferDestructionUpload.store(enable, std::memory_order_relaxed);
}

void ClearDestructionMeshCacheForTest() {
    auto& cache = Detail::SceneExtract::GetDestructionMeshCache();
    std::lock_guard<std::mutex> lock(cache.Mutex);
    cache.Chunks.clear();
    cache.StaticBatches.clear();
}

} // namespace Kite
