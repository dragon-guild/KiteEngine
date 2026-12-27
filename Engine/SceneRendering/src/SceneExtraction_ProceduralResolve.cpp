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

#include <Kite/SceneExtraction.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/PersistentGrassBendMap.hpp>
#include <Kite/ProceduralVirtualGeometryRegistry.hpp>
#include <Kite/VirtualSplatPagePool.hpp>
#include <Kite/MemoryTelemetry.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <algorithm>
#include <mutex>
#include <unordered_set>
#include <vector>

#include "SceneExtractionInternal.hpp"

namespace Kite::Detail::SceneExtract {

    void SyncCachedProceduralTextureLocked(ProceduralGPUCacheState& gpuCache,
                                           const ExtensionProceduralTexture& pt,
                                           uint64_t cacheTick,
                                           uint64_t& inOutStagingBytes,
                                           std::shared_ptr<const RHI::RHITexture>& outTex) {
        const ProceduralTextureCacheKey key{ pt.OwnerId, pt.TextureId };
        auto& cached = gpuCache.Textures[key];
        const bool metadataChanged =
            cached.Width != pt.Width || cached.Height != pt.Height ||
            cached.ArrayLayers != pt.ArrayLayers || cached.Format != pt.Format ||
            cached.SRGB != pt.SRGB;
        if (!cached.Texture || !cached.Texture->IsValid() || metadataChanged ||
            cached.ContentRevision != pt.ContentRevision) {
            bool patchedInPlace = false;
            const bool compatibleTex =
                cached.MutableTexture && cached.MutableTexture->IsValid() &&
                !pt.FromAssets &&
                cached.Width == pt.Width &&
                cached.Height == pt.Height &&
                cached.ArrayLayers == pt.ArrayLayers &&
                cached.Format == pt.Format &&
                cached.SRGB == pt.SRGB &&
                !pt.PendingSubrects.empty() &&
                cached.AppliedUpdateSeq < pt.LastUpdateSeq &&
                (pt.LastUpdateSeq - cached.AppliedUpdateSeq) <= pt.PendingSubrects.size() &&
                pt.PendingSubrects.front().UpdateSeq <= (cached.AppliedUpdateSeq + 1ull);
            if (compatibleTex) {
                patchedInPlace = true;
                for (const auto& sub : pt.PendingSubrects) {
                    if (sub.UpdateSeq <= cached.AppliedUpdateSeq) continue;
                    if (!sub.Pixels ||
                        !cached.MutableTexture->UploadRegion2D(
                            sub.Layer, sub.X, sub.Y, sub.Width, sub.Height,
                            sub.Pixels->data(), sub.RowPitchBytes, sub.Pixels->size())) {
                        patchedInPlace = false;
                        break;
                    }
                    inOutStagingBytes += static_cast<uint64_t>(sub.Pixels->size());
                }
            }
            if (!patchedInPlace) {
                uint64_t bytes = 0;
                std::shared_ptr<const RHI::RHITexture> built;
                if (pt.FromAssets && !pt.AssetPaths.empty()) {
                    std::string assetKey = std::to_string(FileSystem::GetSourceGeneration());
                    assetKey += pt.SRGB ? "|sRGB|" : "|Lin|";
                    for (const auto& p : pt.AssetPaths) {
                        assetKey += p;
                        assetKey.push_back('\n');
                    }
                    if (const auto it = gpuCache.AssetTextureArrays.find(assetKey);
                        it != gpuCache.AssetTextureArrays.end()) {
                        if (auto reused = it->second.Texture.lock(); reused && reused->IsValid()) {
                            built = std::move(reused);
                            bytes = it->second.ByteSize;
                        }
                    }
                    if (!built) {
                        built = BuildProceduralRHITexture(pt, bytes);
                        if (built && built->IsValid()) {
                            gpuCache.AssetTextureArrays[assetKey] = { built, bytes };
                        }
                    }
                } else {
                    built = BuildProceduralRHITexture(pt, bytes);
                }
                cached.MutableTexture = std::const_pointer_cast<RHI::RHITexture>(built);
                cached.Texture = std::move(built);
                cached.ByteSize = bytes;
                cached.Width = pt.Width;
                cached.Height = pt.Height;
                cached.ArrayLayers = pt.ArrayLayers;
                cached.Format = pt.Format;
                cached.SRGB = pt.SRGB;
            }
            cached.AppliedUpdateSeq = pt.LastUpdateSeq;
            cached.ContentRevision = pt.ContentRevision;
        }
        cached.LastUsedTick = (std::max)(cached.LastUsedTick, cacheTick);
        outTex = cached.Texture;
    }

    bool SyncCachedProceduralMeshLocked(ProceduralGPUCacheState& gpuCache,
                                        const ProceduralMeshCacheKey& key,
                                        uint64_t contentRevision,
                                        const std::vector<ExtensionProceduralVertex>& vertices,
                                        const std::vector<uint32_t>& indices,
                                        const std::string& debugName,
                                        uint64_t cacheTick,
                                        std::vector<RHI::RHIVertex3D>& scratchVertices,
                                        std::shared_ptr<RHI::RHIMesh>& outMesh,
                                        std::shared_ptr<const RHI::RHIMeshView>& outView) {
        auto& cachedMesh = gpuCache.Meshes[key];
        if (!cachedMesh.Mesh || !cachedMesh.Mesh->IsValid() ||
            !cachedMesh.View || !cachedMesh.View->IsValid() ||
            cachedMesh.ContentRevision != contentRevision) {
            CopyProceduralVerticesToRHI(vertices, scratchVertices);
            auto mesh = std::make_shared<RHI::RHIMesh>();
            if (mesh->Init(scratchVertices, indices, debugName)) {
                cachedMesh.Mesh = std::move(mesh);
                cachedMesh.View = cachedMesh.Mesh->CaptureView();
                cachedMesh.ByteSize = vertices.size() * sizeof(RHI::RHIVertex3D) +
                    indices.size() * sizeof(uint32_t);
            } else {
                cachedMesh.Mesh.reset();
                cachedMesh.View.reset();
                cachedMesh.ByteSize = 0;
            }
            cachedMesh.ContentRevision = contentRevision;
        }
        cachedMesh.LastUsedTick = (std::max)(cachedMesh.LastUsedTick, cacheTick);
        outMesh = cachedMesh.Mesh;
        outView = cachedMesh.View;
        return outMesh && outMesh->IsValid() && outView && outView->IsValid();
    }

    void UpdateTerrainClipmapVRAMGauge(const RenderWorld& world) {
        uint64_t clipmapVramBytes = 0ull;
        auto accumTex = [&](const std::shared_ptr<const RHI::RHITexture>& tex) {
            if (tex && tex->IsValid()) {
                clipmapVramBytes += RHI::ComputeTextureSliceSizeBytes(
                    tex->GetFormat(), tex->GetWidth(), tex->GetHeight()) *
                    static_cast<uint64_t>((std::max)(1u, tex->GetDesc().ArrayLayers));
            }
        };
        for (const auto& tc : world.TerrainClipmaps) {
            accumTex(tc.HeightmapAtlasTex);
            accumTex(tc.Splat0AtlasTex);
            accumTex(tc.Splat1AtlasTex);
            accumTex(tc.HoleMaskTex);
            accumTex(tc.AlbedoArrayTex);
            accumTex(tc.NormalArrayTex);
            accumTex(tc.ORMArrayTex);
        }
        MemoryTelemetryRegistry::Get().SetGauge(MemoryDomain::TerrainClipmap, clipmapVramBytes);
    }

    void UpdateProceduralGeometryVRAMGauge(const ProceduralGPUCacheState& gpuCache) {
        uint64_t totalBytes = 0ull;
        for (const auto& kv : gpuCache.Meshes) totalBytes += kv.second.ByteSize;
        std::unordered_set<const RHI::RHITexture*> seenTex;
        seenTex.reserve(gpuCache.Textures.size());
        for (const auto& kv : gpuCache.Textures) {
            const auto* ptr = kv.second.Texture.get();
            if (!ptr || seenTex.insert(ptr).second) {
                totalBytes += kv.second.ByteSize;
            }
        }
        MemoryTelemetryRegistry::Get().SetGauge(GetProceduralPluginGeometryDomainId(), totalBytes);
    }

    bool ResolvePendingProceduralResources(RenderWorld& world) {
        if (!world.PendingProceduralResources) {
            return true;
        }
        auto pending = std::static_pointer_cast<PendingProceduralExtractionPayload>(world.PendingProceduralResources);
        world.PendingProceduralResources.reset();

        auto& device = RHI::RHIDevice::Get();
        const bool nativeReady = device.IsNativeReady();
        if (!nativeReady) {
            return true;
        }
        if (!device.CanCreateResources()) {
            world.ErrorMessage = "ResolvePendingProceduralResources requires RHI device owner thread";
            return false;
        }
        const uint64_t currentEpoch = device.GetEpoch();

        ResolvedProceduralTextureMap resolvedProcTextures;
        {
            auto& gpuCache = GetProceduralGPUCache();
            std::lock_guard<std::mutex> cacheLock(gpuCache.Mutex);
            if (gpuCache.DeviceEpoch != currentEpoch) {
                gpuCache.Meshes.clear();
                gpuCache.Textures.clear();
                gpuCache.AssetTextureArrays.clear();
                gpuCache.DeviceEpoch = currentEpoch;
            }
            const uint64_t commitTick = (std::max)(gpuCache.Tick, pending->CacheTick);
            uint64_t frameStagingBytes = 0ull;
            resolvedProcTextures.reserve(pending->Textures.size());

            for (const auto& pt : pending->Textures) {
                std::shared_ptr<const RHI::RHITexture> tex;
                SyncCachedProceduralTextureLocked(gpuCache, pt, commitTick, frameStagingBytes, tex);
                if (tex) {
                    resolvedProcTextures.emplace(
                        ProceduralTextureCacheKey{ pt.OwnerId, pt.TextureId },
                        std::make_pair(std::move(tex), pt.ContentRevision));
                }
            }

            auto resolveTexKey = [&](uint64_t ownerId, uint64_t texId, uint64_t& outRev) -> std::shared_ptr<const RHI::RHITexture> {
                if (texId == 0ull) return nullptr;
                const ProceduralTextureCacheKey key{ ownerId, texId };
                if (const auto it = resolvedProcTextures.find(key); it != resolvedProcTextures.end()) {
                    outRev = it->second.second;
                    return it->second.first;
                }
                if (const auto cit = gpuCache.Textures.find(key);
                    cit != gpuCache.Textures.end() && cit->second.Texture && cit->second.Texture->IsValid()) {
                    outRev = cit->second.ContentRevision;
                    resolvedProcTextures.emplace(key, std::make_pair(cit->second.Texture, cit->second.ContentRevision));
                    return cit->second.Texture;
                }
                return nullptr;
            };

            for (const auto& tile : pending->VGTiles) {
                for (const auto& tb : tile.TextureBindings) {
                    uint64_t unusedRev = 0ull;
                    (void)resolveTexKey(tb.OwnerId, tb.TextureId, unusedRev);
                }
            }

            for (const auto& mb : pending->MaterialTextureBindings) {
                if (mb.MaterialIndex >= world.MaterialTable.size()) continue;
                uint64_t rev = 0ull;
                auto tex = resolveTexKey(mb.OwnerId, mb.TextureId, rev);
                if (!tex) continue;
                auto& matRec = world.MaterialTable[mb.MaterialIndex];
                bool updatedExisting = false;
                for (auto& ov : matRec.ProceduralTextureOverrides) {
                    if (ov.SlotName == mb.SlotName) {
                        matRec.ContentRevision ^= (ov.ContentRevision + 0x9e3779b97f4a7c15ull);
                        ov.Texture = tex;
                        ov.ContentRevision = rev;
                        matRec.ContentRevision ^= (rev + 0x9e3779b97f4a7c15ull);
                        updatedExisting = true;
                        break;
                    }
                }
                if (!updatedExisting) {
                    matRec.ProceduralTextureOverrides.push_back({ mb.SlotName, std::move(tex), rev });
                    matRec.ContentRevision ^= (rev + 0x9e3779b97f4a7c15ull);
                }
            }

            for (const auto& cb : pending->ClipmapTextureBindings) {
                if (cb.ClipmapIndex >= world.TerrainClipmaps.size()) continue;
                auto& dst = world.TerrainClipmaps[cb.ClipmapIndex];
                auto fillIfMissing = [&](uint64_t texId, std::shared_ptr<const RHI::RHITexture>& targetTex) {
                    if (texId == 0ull || (targetTex && targetTex->IsValid())) return;
                    uint64_t rev = 0ull;
                    if (auto tex = resolveTexKey(cb.OwnerId, texId, rev)) {
                        targetTex = std::move(tex);
                    }
                };
                fillIfMissing(cb.HeightmapAtlasTexId, dst.HeightmapAtlasTex);
                fillIfMissing(cb.Splat0AtlasTexId, dst.Splat0AtlasTex);
                fillIfMissing(cb.Splat1AtlasTexId, dst.Splat1AtlasTex);
                fillIfMissing(cb.HoleMaskTexId, dst.HoleMaskTex);
                fillIfMissing(cb.AlbedoArrayTexId, dst.AlbedoArrayTex);
                fillIfMissing(cb.NormalArrayTexId, dst.NormalArrayTex);
                fillIfMissing(cb.ORMArrayTexId, dst.ORMArrayTex);
            }

            std::vector<RHI::RHIVertex3D> scratchVertices;
            for (const auto& mj : pending->MeshJobs) {
                if (!mj.Vertices || mj.Vertices->empty() || !mj.Indices || mj.Indices->empty()) continue;
                std::shared_ptr<RHI::RHIMesh> builtMesh;
                std::shared_ptr<const RHI::RHIMeshView> builtView;
                SyncCachedProceduralMeshLocked(
                    gpuCache,
                    mj.CacheKey,
                    mj.ContentRevision,
                    *mj.Vertices,
                    *mj.Indices,
                    mj.DebugName,
                    commitTick,
                    scratchVertices,
                    builtMesh,
                    builtView);
                if (mj.MeshIndex < world.MeshTable.size()) {
                    world.MeshTable[mj.MeshIndex].NativeMesh = builtMesh;
                    world.MeshTable[mj.MeshIndex].NativeView = builtView;
                }
                if (mj.IsWaterProxy) {
                    for (auto& wb : world.WaterBodies) {
                        if (wb.OwnerId == mj.OwnerId && wb.MeshProxyId == mj.ProxyId) {
                            wb.NativeMesh = builtMesh;
                            wb.NativeView = builtView;
                        }
                    }
                }
            }

            for (const auto& bj : pending->InstancedBatchMeshJobs) {
                if (bj.BatchIndex >= world.InstancedBatches.size() ||
                    !bj.Vertices || bj.Vertices->empty() || !bj.Indices || bj.Indices->empty()) {
                    continue;
                }
                std::shared_ptr<RHI::RHIMesh> builtMesh;
                std::shared_ptr<const RHI::RHIMeshView> builtView;
                SyncCachedProceduralMeshLocked(
                    gpuCache,
                    bj.CacheKey,
                    bj.ContentRevision,
                    *bj.Vertices,
                    *bj.Indices,
                    bj.DebugName,
                    commitTick,
                    scratchVertices,
                    builtMesh,
                    builtView);
                world.InstancedBatches[bj.BatchIndex].NativeMesh = std::move(builtMesh);
                world.InstancedBatches[bj.BatchIndex].NativeView = std::move(builtView);
            }

            UpdateProceduralGeometryVRAMGauge(gpuCache);
            if (frameStagingBytes > 0ull) {
                const uint32_t stagingFrameDomain = MemoryTelemetryRegistry::Get().RegisterCustomDomain(
                    "TerrainStagingFrameUpload", MemoryDomainKind::LogicalBreakdown);
                MemoryTelemetryRegistry::Get().SetGauge(stagingFrameDomain, frameStagingBytes);
            }
        }

        for (const auto& dj : pending->DestructionMeshJobs) {
            if (dj.Vertices.empty() || dj.Indices.empty()) continue;
            std::shared_ptr<RHI::RHIMesh> builtMesh;
            std::shared_ptr<const RHI::RHIMeshView> builtView;
            if (SyncCachedDestructionChunkMesh(dj, currentEpoch, builtMesh, builtView) &&
                dj.MeshIndex < world.MeshTable.size()) {
                world.MeshTable[dj.MeshIndex].NativeMesh = std::move(builtMesh);
                world.MeshTable[dj.MeshIndex].NativeView = std::move(builtView);
            }
        }

        if (!pending->ClipmapTextureBindings.empty()) {
            UpdateTerrainClipmapVRAMGauge(world);
        }

        if (pending->HasPendingSplatPool || !pending->VGTiles.empty()) {
            auto& splatPool = VirtualSplatPagePool::Get();
            splatPool.UploadDirtyToGPU(true, currentEpoch);
            if (!pending->VGTiles.empty()) {
                const auto poolSplat0 = splatPool.GetSplatAtlas0Texture();
                const auto poolSplat1 = splatPool.GetSplatAtlas1Texture();
                const auto poolIndir = splatPool.GetIndirectionTexture();
                const uint64_t poolRev = splatPool.GetStats().ContentRevision;

                std::vector<ResolvedVirtualGeometryTileOutput> resolvedTiles;
                ProceduralVirtualGeometryRegistry::Get().SyncTiles(
                    pending->VGTiles, true, currentEpoch, resolvedTiles);
                EmitResolvedVirtualGeometryTiles(
                    resolvedTiles,
                    pending->VGOriginD,
                    poolSplat0,
                    poolSplat1,
                    poolIndir,
                    poolRev,
                    resolvedProcTextures,
                    world);
            }
        }

        if (pending->HasPendingGrassBendUpload) {
            auto& bendState = GetPersistentGrassBendState();
            std::lock_guard<std::mutex> bendLock(bendState.Mutex);
            if (bendState.Initialized) {
                (void)bendState.Map.UploadToGPU();
                world.GrassBendMap.Texture = bendState.Map.GetTexture();
            }
        }

        return true;
    }

} // namespace Kite::Detail::SceneExtract
