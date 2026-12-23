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

#pragma once

#include <Kite/Export.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace Kite {

    namespace RHI {
        class RHITexture;
    }

    struct TerrainRVTPagePoolDesc {
        uint32_t IndirectionDim = 32u;          // 32x32 camera-centered virtual tile window
        uint32_t PhysicalSlotsPerAxis = 16u;    // 16x16 = 256 physical slots (~32 MB total VRAM)
        uint32_t PageResolution = 128u;         // Texels per tile edge including gutter border
        uint32_t BorderTexels = 2u;             // 2-texel bilinear gutter on each side
        float TileWorldSizeMeters = 16.0f;      // World XZ extent covered by each tile inner region
        uint32_t MaxBakesPerFrame = 8u;         // Default per-frame budget
    };

    struct TerrainRVTPageKey {
        int64_t TileX = 0;
        int64_t TileZ = 0;
        bool operator==(const TerrainRVTPageKey&) const = default;
    };

    struct TerrainRVTWindowState {
        int64_t OriginTileX = 0;
        int64_t OriginTileZ = 0;
        glm::vec2 OriginRelXZ{ 0.0f, 0.0f };    // (OriginTile * TileSize) - ViewOriginD.xz
        float TileWorldSizeMeters = 16.0f;
        uint32_t IndirectionDim = 32u;
        uint32_t PhysicalSlotsPerAxis = 16u;
        uint32_t PageResolution = 128u;
        uint32_t BorderTexels = 2u;
    };

    struct TerrainRVTBakeJob {
        int64_t TileX = 0;
        int64_t TileZ = 0;
        uint32_t SlotX = 0u;
        uint32_t SlotY = 0u;
        double WorldMinX = 0.0;
        double WorldMinZ = 0.0;
        double WorldMaxX = 0.0;
        double WorldMaxZ = 0.0;
        glm::vec2 TileOriginRelXZ{ 0.0f, 0.0f };
    };

    struct TerrainRVTPagePoolStats {
        uint32_t IndirectionDim = 0u;
        uint32_t PhysicalSlotCapacity = 0u;
        uint32_t ResidentPageCount = 0u;
        uint32_t DirtyPageCount = 0u;
        uint64_t AllocationCount = 0ull;
        uint64_t EvictionCount = 0ull;
        uint64_t InvalidationCount = 0ull;
        uint64_t BakedPageCount = 0ull;
        uint64_t BackingBytes = 0ull;
        uint64_t ContentRevision = 0ull;
    };

    /**
     * @brief LWC-aware Runtime Virtual Texture (RVT) page table and physical atlas pool for terrain splatting.
     *
     * Maintains:
     *   1. Physical Atlas 0 (RGBA8_UNORM): sRGB Albedo.rgb + Roughness.a (16x16 slots @ 128x128 = 2048x2048).
     *   2. Physical Atlas 1 (RGBA8_UNORM): EncodedTangentNormal.xy + AO.z + Metallic.w (2048x2048).
     *   3. Indirection Texture (RGBA8_UNORM): Window-relative virtual page table (32x32).
     * Total fixed VRAM footprint ~32 MB regardless of terrain world size or camera movement.
     */
    class TerrainRVTPagePool {
    public:
        KITE_API static TerrainRVTPagePool& Get();

        KITE_API TerrainRVTPagePool() = default;
        KITE_API ~TerrainRVTPagePool() = default;

        KITE_API bool Init(const TerrainRVTPagePoolDesc& desc = {});
        KITE_API void Shutdown();

        KITE_API void UpdateCameraWindow(
            const glm::dvec3& viewOriginD,
            const glm::vec3& camRelPos,
            uint64_t frameTick = 0ull);

        KITE_API void InvalidateWorldRect(
            double minWorldX,
            double minWorldZ,
            double maxWorldX,
            double maxWorldZ);

        KITE_API void InvalidateAll();

        KITE_API void PlanFrameBakes(
            double terrainMinWorldX,
            double terrainMinWorldZ,
            double terrainMaxWorldX,
            double terrainMaxWorldZ,
            uint32_t maxBakes,
            uint64_t frameTick,
            std::vector<TerrainRVTBakeJob>& outJobs);

        KITE_API bool LookupTile(
            int64_t tileX,
            int64_t tileZ,
            uint32_t& outSlotX,
            uint32_t& outSlotY,
            bool* outDirty = nullptr) const;

        KITE_API bool EnsureGPUResources(bool nativeReady, uint64_t deviceEpoch, bool uploadIndirectionImmediate = true);
        KITE_API bool GetIndirectionUploadSnapshot(
            uint32_t& outDim,
            std::vector<uint8_t>& outRGBA,
            uint64_t& outRevision) const;
        KITE_API void MarkIndirectionUploaded(uint64_t uploadedRevision);
        KITE_API void RevertPlannedBakes(const std::vector<TerrainRVTBakeJob>& jobs);

        KITE_API std::shared_ptr<const RHI::RHITexture> GetAlbedoRoughAtlasTexture() const;
        KITE_API std::shared_ptr<const RHI::RHITexture> GetNormalORMAtlasTexture() const;
        KITE_API std::shared_ptr<const RHI::RHITexture> GetIndirectionTexture() const;
        KITE_API TerrainRVTWindowState GetWindowState() const;
        KITE_API TerrainRVTPagePoolStats GetStats() const;

    private:
        struct PhysicalSlot {
            bool Occupied = false;
            bool Dirty = false;
            int64_t TileX = 0;
            int64_t TileZ = 0;
            uint64_t LastUsedTick = 0ull;
        };

        struct TileKeyHasher {
            size_t operator()(const TerrainRVTPageKey& k) const noexcept {
                const uint64_t a = static_cast<uint64_t>(k.TileX) * 0x9e3779b97f4a7c15ull;
                const uint64_t b = static_cast<uint64_t>(k.TileZ) * 0xbf58476d1ce4e5b9ull;
                uint64_t h = a ^ (b + 0x9e3779b97f4a7c15ull + (a << 6u) + (a >> 2u));
                h ^= h >> 30u;
                h *= 0xbf58476d1ce4e5b9ull;
                h ^= h >> 27u;
                return static_cast<size_t>(h);
            }
        };

        void RebuildWindowLocked(int64_t newOriginTileX, int64_t newOriginTileZ, const glm::dvec3& viewOriginD);
        void RebuildIndirectionRGBALocked();
        void UpdateIndirectionCellLocked(int64_t tileX, int64_t tileZ, uint32_t slotIdx, bool valid);
        void UpdateTelemetryLocked();

        mutable std::mutex m_Mutex;
        TerrainRVTPagePoolDesc m_Desc{};
        bool m_Initialized = false;
        glm::dvec3 m_ViewOriginD{ 0.0, 0.0, 0.0 };
        int64_t m_CenterTileX = 0;
        int64_t m_CenterTileZ = 0;
        int64_t m_OriginTileX = 0;
        int64_t m_OriginTileZ = 0;
        bool m_WindowValid = false;

        std::vector<PhysicalSlot> m_Slots;
        std::unordered_map<TerrainRVTPageKey, uint32_t, TileKeyHasher> m_TileToSlot;
        std::vector<uint8_t> m_IndirectionRGBA;
        bool m_IndirDirty = false;
        uint64_t m_IndirRevision = 0ull;
        uint64_t m_Clock = 0ull;
        uint64_t m_AllocationCount = 0ull;
        uint64_t m_EvictionCount = 0ull;
        uint64_t m_InvalidationCount = 0ull;
        uint64_t m_BakedPageCount = 0ull;
        uint64_t m_ContentRevision = 1ull;
        uint64_t m_DeviceEpoch = 0ull;

        std::shared_ptr<RHI::RHITexture> m_AlbedoRoughAtlasTex;
        std::shared_ptr<RHI::RHITexture> m_NormalORMAtlasTex;
        std::shared_ptr<RHI::RHITexture> m_IndirectionTex;
    };

} // namespace Kite
