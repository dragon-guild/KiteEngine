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

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace Kite::Detail::SceneExtract {
namespace {

    struct ChunkMeshCacheKey {
        const DestructibleMeshData* Asset = nullptr;
        uint32_t ChunkIndex = 0u;
        uint32_t MaterialSlot = 0u;
        uint64_t DeviceEpoch = 0ull;

        bool operator==(const ChunkMeshCacheKey& o) const noexcept {
            return Asset == o.Asset && ChunkIndex == o.ChunkIndex &&
                   MaterialSlot == o.MaterialSlot && DeviceEpoch == o.DeviceEpoch;
        }
    };

    struct ChunkMeshCacheKeyHasher {
        size_t operator()(const ChunkMeshCacheKey& k) const noexcept {
            size_t h = reinterpret_cast<size_t>(k.Asset);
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

    struct DestructionMeshCacheState {
        std::mutex Mutex;
        uint64_t DeviceEpoch = 0ull;
        std::unordered_map<ChunkMeshCacheKey, CachedChunkMesh, ChunkMeshCacheKeyHasher> Chunks;
    };

    DestructionMeshCacheState& GetDestructionMeshCache() {
        static DestructionMeshCacheState s_Cache;
        return s_Cache;
    }

    uint64_t MakeChunkSubInstanceKey(const DestructibleMeshData* asset, uint32_t chunkIdx, uint32_t slot) noexcept {
        uint64_t h = (reinterpret_cast<uint64_t>(asset) ^ 0x4445535452554354ull) * 0xbf58476d1ce4e5b9ull;
        h ^= (static_cast<uint64_t>(chunkIdx) * 0x9e3779b97f4a7c15ull) ^ (static_cast<uint64_t>(slot) << 32);
        h ^= (h >> 30);
        h *= 0x94d049bb133111ebull;
        h ^= (h >> 31);
        return (h != 0ull) ? h : 1ull;
    }

    const CachedChunkMesh* GetOrBuildChunkSlotMesh(const DestructibleMeshData* asset,
                                                   uint32_t chunkIndex,
                                                   uint32_t materialSlot,
                                                   bool canCreateGPU,
                                                   uint64_t deviceEpoch,
                                                   std::vector<RHI::RHIVertex3D>& scratchVerts,
                                                   std::vector<uint32_t>& scratchIndices,
                                                   std::unordered_map<uint32_t, uint32_t>& scratchRemap,
                                                   CachedChunkMesh& outCopy) {
        if (!asset || chunkIndex >= asset->Chunks.size()) return nullptr;

        auto& cache = GetDestructionMeshCache();
        const ChunkMeshCacheKey key{ asset, chunkIndex, materialSlot, deviceEpoch };
        {
            std::lock_guard<std::mutex> lock(cache.Mutex);
            if (cache.DeviceEpoch != deviceEpoch) {
                cache.Chunks.clear();
                cache.DeviceEpoch = deviceEpoch;
            }
            if (auto it = cache.Chunks.find(key); it != cache.Chunks.end()) {
                outCopy = it->second;
                return &outCopy;
            }
        }

        if (!canCreateGPU) return nullptr;

        const auto& chunk = asset->Chunks[chunkIndex];
        scratchVerts.clear();
        scratchIndices.clear();
        scratchRemap.clear();

        const uint32_t idxEnd = chunk.IndexOffset + chunk.IndexCount;
        const glm::vec4 slotTint = (materialSlot == 0u)
            ? glm::vec4(0.68f, 0.67f, 0.64f, 1.0f)
            : glm::vec4(0.46f, 0.43f, 0.40f, 1.0f);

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
                auto [it, inserted] = scratchRemap.try_emplace(srcIdx, static_cast<uint32_t>(scratchVerts.size()));
                if (inserted) {
                    const auto& sv = asset->Vertices[srcIdx];
                    RHI::RHIVertex3D rv{};
                    rv.Position = sv.Position;
                    rv.Normal = sv.Normal;
                    rv.Tangent = glm::vec4(sv.Tangent, 1.0f);
                    rv.TexCoord = sv.UV;
                    rv.Color = slotTint;
                    scratchVerts.push_back(rv);
                }
                scratchIndices.push_back(it->second);
            }
        }

        CachedChunkMesh built;
        built.LocalMin = chunk.BoundsMin;
        built.LocalMax = chunk.BoundsMax;
        if (scratchVerts.empty() || scratchIndices.empty()) {
            built.Empty = true;
        } else {
            auto mesh = std::make_shared<RHI::RHIMesh>();
            const std::string dbg = "DestructChunk_" + std::to_string(chunkIndex) + "_S" + std::to_string(materialSlot);
            if (!mesh->Init(scratchVerts, scratchIndices, dbg)) {
                built.Empty = true;
            } else {
                built.View = mesh->CaptureView();
                built.Mesh = std::move(mesh);
            }
        }

        {
            std::lock_guard<std::mutex> lock(cache.Mutex);
            if (cache.DeviceEpoch != deviceEpoch) {
                cache.Chunks.clear();
                cache.DeviceEpoch = deviceEpoch;
            }
            if (cache.Chunks.size() >= 4096u) {
                cache.Chunks.clear();
            }
            cache.Chunks[key] = built;
        }
        outCopy = std::move(built);
        return &outCopy;
    }

} // namespace

void ExtractDestructibleChunks(const Scene& scene,
                               const PresentationMotionResolver& motionResolver,
                               RenderWorld& world) {
    const auto& dsys = scene.GetDestructionSystem();
    if (dsys.GetActiveFracturedEntityCount() == 0u) return; // Zero overhead when no destructible is fractured

    std::vector<DestructibleChunkDrawInstance> draws;
    draws.reserve(64u);
    dsys.CollectActiveChunkDraws(draws, scene.GetPhysicsScene());
    if (draws.empty()) return;

    auto& device = RHI::RHIDevice::Get();
    const bool canCreateGPU = device.IsNativeReady() && device.CanCreateResources();
    const uint64_t deviceEpoch = device.IsNativeReady() ? device.GetEpoch() : 0ull;

    std::vector<RHI::RHIVertex3D> scratchVerts;
    std::vector<uint32_t> scratchIndices;
    std::unordered_map<uint32_t, uint32_t> scratchRemap;
    std::unordered_map<std::string, RenderMaterialRecord> resolvedMats;
    ResolvedProceduralTextureMap emptyTexMap;

    const glm::dvec3 originD = motionResolver.ApplyOrigin ? motionResolver.ViewOriginD : glm::dvec3(0.0);

    for (const auto& draw : draws) {
        if (!draw.Asset || draw.FadeAlpha <= 0.01f) continue;

        glm::mat4 relWorld = draw.WorldTransform;
        if (motionResolver.ApplyOrigin) {
            relWorld[3] = glm::vec4(glm::vec3(glm::dvec3(glm::vec3(relWorld[3])) - originD), 1.0f);
        }

        for (uint32_t slot = 0u; slot < 2u; ++slot) {
            CachedChunkMesh cached;
            if (!GetOrBuildChunkSlotMesh(draw.Asset, draw.ChunkIndex, slot, canCreateGPU, deviceEpoch,
                                         scratchVerts, scratchIndices, scratchRemap, cached)) {
                continue;
            }
            if (cached.Empty || !cached.Mesh || !cached.View || !cached.View->IsValid()) continue;

            const std::string& matPath = (slot == 0u)
                ? draw.Asset->ExteriorMaterialPath
                : draw.Asset->InteriorMaterialPath;

            RenderMaterialRecord matRec{};
            if (!matPath.empty()) {
                auto it = resolvedMats.find(matPath);
                if (it == resolvedMats.end()) {
                    RenderMaterialRecord tmp{};
                    ResolveProceduralMaterialRecord(matPath, {}, {}, 1ull, emptyTexMap, tmp);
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
            meshRec.NativeMesh = cached.Mesh;
            meshRec.NativeView = cached.View;
            meshRec.HasProceduralLocalBounds = true;
            meshRec.ProceduralLocalBoundsMin = cached.LocalMin;
            meshRec.ProceduralLocalBoundsMax = cached.LocalMax;

            RenderMeshInstance rmi{};
            rmi.SubInstanceKey = MakeChunkSubInstanceKey(draw.Asset, draw.ChunkIndex, slot);
            rmi.WorldTransform = relWorld;
            rmi.PrevWorldTransform = relWorld;
            rmi.HasMotionHistory = false;
            rmi.CastsShadows = true;

            world.EmplaceMeshInstance(rmi, std::move(meshRec), std::move(matRec));
        }
    }
}

} // namespace Kite::Detail::SceneExtract
