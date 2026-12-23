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

#include <Kite/TerrainRVTPagePool.hpp>

#include <Kite/MemoryTelemetry.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace Kite {
namespace {

uint64_t ComputeFixedAtlasBackingBytes(const TerrainRVTPagePoolDesc& desc) noexcept {
    const uint64_t atlasSide = static_cast<uint64_t>(desc.PhysicalSlotsPerAxis) * desc.PageResolution;
    const uint64_t singleAtlasBytes = atlasSide * atlasSide * 4ull;
    const uint64_t indirBytes = static_cast<uint64_t>(desc.IndirectionDim) * desc.IndirectionDim * 4ull;
    return singleAtlasBytes * 2ull + indirBytes;
}

bool CreateZeroedStorageAtlas2D(uint32_t side,
                                 const char* debugName,
                                 std::shared_ptr<RHI::RHITexture>& outTex) {
    if (side == 0u) return false;
    if (outTex && outTex->IsValid() && outTex->GetWidth() == side && outTex->GetHeight() == side) {
        return true;
    }
    RHI::RHITextureDesc td{};
    td.Width = side;
    td.Height = side;
    td.MipLevels = 1u;
    td.Format = RHI::RHITextureFormat::RGBA8_UNORM;
    td.Usage = RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::Storage;
    td.DebugName = debugName ? debugName : "TerrainRVTAtlas";
    auto created = std::make_shared<RHI::RHITexture>();
    if (!created->Init(td)) {
        return false;
    }

    const uint32_t rowPitch = RHI::ComputeTextureRowPitchBytes(RHI::RHITextureFormat::RGBA8_UNORM, side);
    const uint64_t sliceBytes = RHI::ComputeTextureSliceSizeBytes(RHI::RHITextureFormat::RGBA8_UNORM, side, side);
    if (rowPitch == 0u || sliceBytes == 0ull || sliceBytes > std::numeric_limits<uint32_t>::max()) {
        return false;
    }

    // One-time epoch creation upload puts the atlas cleanly into SHADER_RESOURCE layout.
    std::vector<uint8_t> zeros(static_cast<size_t>(sliceBytes), 0u);
    nri::TextureSubresourceUploadDesc sub{};
    sub.slices = zeros.data();
    sub.sliceNum = 1u;
    sub.rowPitch = rowPitch;
    sub.slicePitch = static_cast<uint32_t>(sliceBytes);
    nri::TextureUploadDesc upload{};
    upload.texture = created->GetNative();
    upload.subresources = &sub;
    upload.planes = nri::PlaneBits::COLOR;
    upload.after = { nri::AccessBits::SHADER_RESOURCE, nri::Layout::SHADER_RESOURCE, nri::StageBits::ALL };
    if (RHI::RHIDevice::Get().UploadData(&upload, 1u, nullptr, 0u) != nri::Result::SUCCESS) {
        return false;
    }

    outTex = std::move(created);
    return true;
}

bool UploadRGBA8Indirection2D(uint32_t dim,
                              const std::vector<uint8_t>& rgba,
                              const char* debugName,
                              std::shared_ptr<RHI::RHITexture>& inOutTex) {
    if (dim == 0u || rgba.size() < static_cast<size_t>(dim) * dim * 4ull) {
        return false;
    }
    if (!inOutTex || !inOutTex->IsValid() || inOutTex->GetWidth() != dim || inOutTex->GetHeight() != dim) {
        RHI::RHITextureDesc td{};
        td.Width = dim;
        td.Height = dim;
        td.MipLevels = 1u;
        td.Format = RHI::RHITextureFormat::RGBA8_UNORM;
        td.Usage = RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopyDest;
        td.DebugName = debugName ? debugName : "TerrainRVTIndirection";
        auto created = std::make_shared<RHI::RHITexture>();
        if (!created->Init(td)) {
            return false;
        }
        inOutTex = std::move(created);
    }

    const uint32_t rowPitch = RHI::ComputeTextureRowPitchBytes(RHI::RHITextureFormat::RGBA8_UNORM, dim);
    const uint64_t sliceBytes = RHI::ComputeTextureSliceSizeBytes(RHI::RHITextureFormat::RGBA8_UNORM, dim, dim);
    if (rowPitch == 0u || sliceBytes == 0ull || sliceBytes > std::numeric_limits<uint32_t>::max()) {
        return false;
    }
    nri::TextureSubresourceUploadDesc sub{};
    sub.slices = rgba.data();
    sub.sliceNum = 1u;
    sub.rowPitch = rowPitch;
    sub.slicePitch = static_cast<uint32_t>(sliceBytes);
    nri::TextureUploadDesc upload{};
    upload.texture = inOutTex->GetNative();
    upload.subresources = &sub;
    upload.planes = nri::PlaneBits::COLOR;
    upload.after = { nri::AccessBits::SHADER_RESOURCE, nri::Layout::SHADER_RESOURCE, nri::StageBits::ALL };
    return RHI::RHIDevice::Get().UploadData(&upload, 1u, nullptr, 0u) == nri::Result::SUCCESS;
}

} // namespace

TerrainRVTPagePool& TerrainRVTPagePool::Get() {
    static TerrainRVTPagePool s_Pool;
    return s_Pool;
}

bool TerrainRVTPagePool::Init(const TerrainRVTPagePoolDesc& desc) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Desc.IndirectionDim = std::clamp(desc.IndirectionDim, 8u, 128u);
    m_Desc.PhysicalSlotsPerAxis = std::clamp(desc.PhysicalSlotsPerAxis, 2u, 32u);
    m_Desc.PageResolution = std::clamp(desc.PageResolution, 32u, 256u);
    m_Desc.BorderTexels = std::clamp(desc.BorderTexels, 0u, std::max(1u, m_Desc.PageResolution / 8u));
    m_Desc.TileWorldSizeMeters = std::clamp(desc.TileWorldSizeMeters, 2.0f, 128.0f);
    m_Desc.MaxBakesPerFrame = std::clamp(desc.MaxBakesPerFrame, 1u, 64u);

    const uint32_t totalSlots = m_Desc.PhysicalSlotsPerAxis * m_Desc.PhysicalSlotsPerAxis;
    const size_t indirBytes = static_cast<size_t>(m_Desc.IndirectionDim) * m_Desc.IndirectionDim * 4ull;

    m_Slots.assign(totalSlots, PhysicalSlot{});
    m_TileToSlot.clear();
    m_IndirectionRGBA.assign(indirBytes, 0u);
    for (size_t i = 0u; i < static_cast<size_t>(m_Desc.IndirectionDim) * m_Desc.IndirectionDim; ++i) {
        m_IndirectionRGBA[i * 4ull + 3ull] = 255u;
    }

    m_ViewOriginD = glm::dvec3(0.0, 0.0, 0.0);
    m_CenterTileX = 0;
    m_CenterTileZ = 0;
    const int64_t halfDim = static_cast<int64_t>(m_Desc.IndirectionDim / 2u);
    m_OriginTileX = -halfDim;
    m_OriginTileZ = -halfDim;
    m_WindowValid = false;

    m_IndirDirty = true;
    ++m_IndirRevision;
    m_Clock = 1ull;
    m_AllocationCount = 0ull;
    m_EvictionCount = 0ull;
    m_InvalidationCount = 0ull;
    m_BakedPageCount = 0ull;
    ++m_ContentRevision;
    m_DeviceEpoch = 0ull;
    m_AlbedoRoughAtlasTex.reset();
    m_NormalORMAtlasTex.reset();
    m_IndirectionTex.reset();
    m_Initialized = true;

    UpdateTelemetryLocked();
    return true;
}

void TerrainRVTPagePool::Shutdown() {
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_AlbedoRoughAtlasTex.reset();
    m_NormalORMAtlasTex.reset();
    m_IndirectionTex.reset();
    m_Slots.clear();
    m_TileToSlot.clear();
    m_IndirectionRGBA.clear();
    m_WindowValid = false;
    m_IndirDirty = false;
    m_Initialized = false;

    const uint32_t domId = MemoryTelemetryRegistry::Get().RegisterCustomDomain(
        "TerrainRVTPagePool", MemoryDomainKind::LogicalBreakdown);
    MemoryTelemetryRegistry::Get().SetGauge(domId, 0ull);
}

void TerrainRVTPagePool::UpdateTelemetryLocked() {
    const uint32_t domId = MemoryTelemetryRegistry::Get().RegisterCustomDomain(
        "TerrainRVTPagePool", MemoryDomainKind::LogicalBreakdown);
    MemoryTelemetryRegistry::Get().SetGauge(domId, ComputeFixedAtlasBackingBytes(m_Desc));
}

void TerrainRVTPagePool::UpdateIndirectionCellLocked(
    int64_t tileX,
    int64_t tileZ,
    uint32_t slotIdx,
    bool valid) {
    if (!m_Initialized) return;
    const int64_t lx = tileX - m_OriginTileX;
    const int64_t lz = tileZ - m_OriginTileZ;
    const int64_t dim = static_cast<int64_t>(m_Desc.IndirectionDim);
    if (lx < 0 || lz < 0 || lx >= dim || lz >= dim) {
        return;
    }
    const size_t idx = (static_cast<size_t>(lz) * m_Desc.IndirectionDim + static_cast<size_t>(lx)) * 4ull;
    const uint8_t slotX = valid ? static_cast<uint8_t>(slotIdx % m_Desc.PhysicalSlotsPerAxis) : 0u;
    const uint8_t slotY = valid ? static_cast<uint8_t>(slotIdx / m_Desc.PhysicalSlotsPerAxis) : 0u;
    m_IndirectionRGBA[idx + 0ull] = slotX;
    m_IndirectionRGBA[idx + 1ull] = slotY;
    m_IndirectionRGBA[idx + 2ull] = valid ? 255u : 0u;
    m_IndirectionRGBA[idx + 3ull] = 255u;
    m_IndirDirty = true;
    ++m_IndirRevision;
}

void TerrainRVTPagePool::RebuildIndirectionRGBALocked() {
    const uint32_t dim = m_Desc.IndirectionDim;
    const size_t cellCount = static_cast<size_t>(dim) * dim;
    m_IndirectionRGBA.assign(cellCount * 4ull, 0u);
    for (size_t i = 0u; i < cellCount; ++i) {
        m_IndirectionRGBA[i * 4ull + 3ull] = 255u;
    }
    for (const auto& [key, slotIdx] : m_TileToSlot) {
        if (slotIdx >= m_Slots.size()) continue;
        const PhysicalSlot& s = m_Slots[slotIdx];
        if (!s.Occupied || s.Dirty) continue;
        UpdateIndirectionCellLocked(key.TileX, key.TileZ, slotIdx, true);
    }
    m_IndirDirty = true;
    ++m_IndirRevision;
}

void TerrainRVTPagePool::RebuildWindowLocked(
    int64_t newOriginTileX,
    int64_t newOriginTileZ,
    const glm::dvec3& viewOriginD) {
    m_ViewOriginD = viewOriginD;
    const bool originTileChanged = !m_WindowValid ||
                                   newOriginTileX != m_OriginTileX ||
                                   newOriginTileZ != m_OriginTileZ;
    m_OriginTileX = newOriginTileX;
    m_OriginTileZ = newOriginTileZ;
    m_WindowValid = true;
    if (originTileChanged) {
        RebuildIndirectionRGBALocked();
    }
}

void TerrainRVTPagePool::UpdateCameraWindow(
    const glm::dvec3& viewOriginD,
    const glm::vec3& camRelPos,
    uint64_t frameTick) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized) {
        m_Mutex.unlock();
        Init({});
        m_Mutex.lock();
    }
    if (frameTick > 0ull) {
        m_Clock = std::max(m_Clock, frameTick);
    }
    const double tileSize = static_cast<double>(m_Desc.TileWorldSizeMeters);
    const double camWorldX = viewOriginD.x + static_cast<double>(camRelPos.x);
    const double camWorldZ = viewOriginD.z + static_cast<double>(camRelPos.z);
    m_CenterTileX = static_cast<int64_t>(std::floor(camWorldX / tileSize));
    m_CenterTileZ = static_cast<int64_t>(std::floor(camWorldZ / tileSize));
    const int64_t halfDim = static_cast<int64_t>(m_Desc.IndirectionDim / 2u);
    RebuildWindowLocked(m_CenterTileX - halfDim, m_CenterTileZ - halfDim, viewOriginD);
}

void TerrainRVTPagePool::InvalidateWorldRect(
    double minWorldX,
    double minWorldZ,
    double maxWorldX,
    double maxWorldZ) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized) return;
    if (maxWorldX < minWorldX) std::swap(minWorldX, maxWorldX);
    if (maxWorldZ < minWorldZ) std::swap(minWorldZ, maxWorldZ);

    const double tileSize = static_cast<double>(m_Desc.TileWorldSizeMeters);
    const int64_t minTileX = static_cast<int64_t>(std::floor(minWorldX / tileSize));
    const int64_t minTileZ = static_cast<int64_t>(std::floor(minWorldZ / tileSize));
    const int64_t maxTileX = static_cast<int64_t>(std::floor(maxWorldX / tileSize));
    const int64_t maxTileZ = static_cast<int64_t>(std::floor(maxWorldZ / tileSize));

    bool invalidatedAny = false;
    for (const auto& [key, slotIdx] : m_TileToSlot) {
        if (key.TileX < minTileX || key.TileX > maxTileX ||
            key.TileZ < minTileZ || key.TileZ > maxTileZ) {
            continue;
        }
        if (slotIdx < m_Slots.size() && m_Slots[slotIdx].Occupied) {
            m_Slots[slotIdx].Dirty = true;
            UpdateIndirectionCellLocked(key.TileX, key.TileZ, 0u, false);
            ++m_InvalidationCount;
            invalidatedAny = true;
        }
    }
    if (invalidatedAny) {
        ++m_ContentRevision;
    }
}

void TerrainRVTPagePool::InvalidateAll() {
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized) return;
    bool invalidatedAny = false;
    for (PhysicalSlot& s : m_Slots) {
        if (s.Occupied) {
            s.Dirty = true;
            ++m_InvalidationCount;
            invalidatedAny = true;
        }
    }
    RebuildIndirectionRGBALocked();
    if (invalidatedAny) {
        ++m_ContentRevision;
    }
}

void TerrainRVTPagePool::PlanFrameBakes(
    double terrainMinWorldX,
    double terrainMinWorldZ,
    double terrainMaxWorldX,
    double terrainMaxWorldZ,
    uint32_t maxBakes,
    uint64_t frameTick,
    std::vector<TerrainRVTBakeJob>& outJobs) {
    outJobs.clear();
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized) return;

    const uint64_t tick = (frameTick != 0ull) ? frameTick : (++m_Clock);
    m_Clock = std::max(m_Clock, tick);

    if (terrainMaxWorldX <= terrainMinWorldX || terrainMaxWorldZ <= terrainMinWorldZ) {
        return;
    }

    const double tileSize = static_cast<double>(m_Desc.TileWorldSizeMeters);
    const int64_t winMinX = m_OriginTileX;
    const int64_t winMinZ = m_OriginTileZ;
    const int64_t winMaxX = m_OriginTileX + static_cast<int64_t>(m_Desc.IndirectionDim) - 1;
    const int64_t winMaxZ = m_OriginTileZ + static_cast<int64_t>(m_Desc.IndirectionDim) - 1;

    const int64_t terMinX = static_cast<int64_t>(std::floor(terrainMinWorldX / tileSize));
    const int64_t terMinZ = static_cast<int64_t>(std::floor(terrainMinWorldZ / tileSize));
    const int64_t terMaxX = static_cast<int64_t>(std::floor((terrainMaxWorldX - 1e-6) / tileSize));
    const int64_t terMaxZ = static_cast<int64_t>(std::floor((terrainMaxWorldZ - 1e-6) / tileSize));

    const int64_t startX = std::max(winMinX, terMinX);
    const int64_t startZ = std::max(winMinZ, terMinZ);
    const int64_t endX = std::min(winMaxX, terMaxX);
    const int64_t endZ = std::min(winMaxZ, terMaxZ);
    if (endX < startX || endZ < startZ) {
        return;
    }

    struct Candidate {
        int64_t TileX = 0;
        int64_t TileZ = 0;
        int64_t DistSq = 0;
        uint32_t ExistingDirtySlot = UINT32_MAX;
    };
    std::vector<Candidate> candidates;

    for (int64_t tz = startZ; tz <= endZ; ++tz) {
        for (int64_t tx = startX; tx <= endX; ++tx) {
            const TerrainRVTPageKey key{ tx, tz };
            const auto it = m_TileToSlot.find(key);
            if (it != m_TileToSlot.end() && it->second < m_Slots.size()) {
                PhysicalSlot& s = m_Slots[it->second];
                s.LastUsedTick = tick;
                if (s.Occupied && !s.Dirty) {
                    continue;
                }
                const int64_t dx = tx - m_CenterTileX;
                const int64_t dz = tz - m_CenterTileZ;
                candidates.push_back({ tx, tz, dx * dx + dz * dz, it->second });
            } else {
                const int64_t dx = tx - m_CenterTileX;
                const int64_t dz = tz - m_CenterTileZ;
                candidates.push_back({ tx, tz, dx * dx + dz * dz, UINT32_MAX });
            }
        }
    }

    if (candidates.empty() || maxBakes == 0u) {
        return;
    }

    std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        return a.DistSq < b.DistSq;
    });

    const uint32_t budget = std::min<uint32_t>(maxBakes, static_cast<uint32_t>(candidates.size()));
    outJobs.reserve(budget);

    for (uint32_t ci = 0u; ci < budget; ++ci) {
        const Candidate& cand = candidates[ci];
        uint32_t chosenSlot = cand.ExistingDirtySlot;
        if (chosenSlot == UINT32_MAX) {
            for (uint32_t si = 0u; si < static_cast<uint32_t>(m_Slots.size()); ++si) {
                if (!m_Slots[si].Occupied) {
                    chosenSlot = si;
                    break;
                }
            }
            if (chosenSlot == UINT32_MAX) {
                uint64_t oldestTick = UINT64_MAX;
                for (uint32_t si = 0u; si < static_cast<uint32_t>(m_Slots.size()); ++si) {
                    if (m_Slots[si].LastUsedTick < oldestTick) {
                        oldestTick = m_Slots[si].LastUsedTick;
                        chosenSlot = si;
                    }
                }
                if (chosenSlot != UINT32_MAX && m_Slots[chosenSlot].Occupied) {
                    const PhysicalSlot victim = m_Slots[chosenSlot];
                    m_TileToSlot.erase(TerrainRVTPageKey{ victim.TileX, victim.TileZ });
                    UpdateIndirectionCellLocked(victim.TileX, victim.TileZ, 0u, false);
                    ++m_EvictionCount;
                }
            }
            if (chosenSlot == UINT32_MAX) {
                break;
            }
            PhysicalSlot& slot = m_Slots[chosenSlot];
            slot.Occupied = true;
            slot.TileX = cand.TileX;
            slot.TileZ = cand.TileZ;
            m_TileToSlot[TerrainRVTPageKey{ cand.TileX, cand.TileZ }] = chosenSlot;
            ++m_AllocationCount;
        }

        PhysicalSlot& slot = m_Slots[chosenSlot];
        slot.Dirty = false;
        slot.LastUsedTick = tick;

        const uint32_t slotX = chosenSlot % m_Desc.PhysicalSlotsPerAxis;
        const uint32_t slotY = chosenSlot / m_Desc.PhysicalSlotsPerAxis;
        UpdateIndirectionCellLocked(cand.TileX, cand.TileZ, chosenSlot, true);

        const double wMinX = static_cast<double>(cand.TileX) * tileSize;
        const double wMinZ = static_cast<double>(cand.TileZ) * tileSize;
        TerrainRVTBakeJob job{};
        job.TileX = cand.TileX;
        job.TileZ = cand.TileZ;
        job.SlotX = slotX;
        job.SlotY = slotY;
        job.WorldMinX = wMinX;
        job.WorldMinZ = wMinZ;
        job.WorldMaxX = wMinX + tileSize;
        job.WorldMaxZ = wMinZ + tileSize;
        job.TileOriginRelXZ = glm::vec2(
            static_cast<float>(wMinX - m_ViewOriginD.x),
            static_cast<float>(wMinZ - m_ViewOriginD.z));
        outJobs.push_back(job);
        ++m_BakedPageCount;
    }
}

bool TerrainRVTPagePool::LookupTile(
    int64_t tileX,
    int64_t tileZ,
    uint32_t& outSlotX,
    uint32_t& outSlotY,
    bool* outDirty) const {
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto it = m_TileToSlot.find(TerrainRVTPageKey{ tileX, tileZ });
    if (it == m_TileToSlot.end() || it->second >= m_Slots.size()) {
        return false;
    }
    const PhysicalSlot& slot = m_Slots[it->second];
    if (!slot.Occupied) {
        return false;
    }
    outSlotX = it->second % m_Desc.PhysicalSlotsPerAxis;
    outSlotY = it->second / m_Desc.PhysicalSlotsPerAxis;
    if (outDirty) {
        *outDirty = slot.Dirty;
    }
    return true;
}

bool TerrainRVTPagePool::EnsureGPUResources(bool nativeReady, uint64_t deviceEpoch, bool uploadIndirectionImmediate) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized) {
        return false;
    }
    if (!nativeReady || !RHI::RHIDevice::Get().CanCreateResources()) {
        return false;
    }
    if (m_DeviceEpoch != deviceEpoch) {
        m_AlbedoRoughAtlasTex.reset();
        m_NormalORMAtlasTex.reset();
        m_IndirectionTex.reset();
        m_IndirDirty = true;
        ++m_IndirRevision;
        m_DeviceEpoch = deviceEpoch;
    }
    const uint32_t atlasSide = m_Desc.PhysicalSlotsPerAxis * m_Desc.PageResolution;
    if (!CreateZeroedStorageAtlas2D(atlasSide, "TerrainRVTAlbedoRoughAtlas", m_AlbedoRoughAtlasTex)) {
        return false;
    }
    if (!CreateZeroedStorageAtlas2D(atlasSide, "TerrainRVTNormalORMAtlas", m_NormalORMAtlasTex)) {
        return false;
    }
    const bool needsIndirCreate = !m_IndirectionTex || !m_IndirectionTex->IsValid() ||
        m_IndirectionTex->GetWidth() != m_Desc.IndirectionDim ||
        m_IndirectionTex->GetHeight() != m_Desc.IndirectionDim;
    if (needsIndirCreate) {
        if (!UploadRGBA8Indirection2D(
                m_Desc.IndirectionDim, m_IndirectionRGBA, "TerrainRVTIndirection", m_IndirectionTex)) {
            return false;
        }
        m_IndirDirty = false;
    } else if (uploadIndirectionImmediate && m_IndirDirty) {
        auto& dev = RHI::RHIDevice::Get();
        const auto lease = dev.GetResources().AcquireNative(m_IndirectionTex->GetNative());
        if (lease.IsLive() && !dev.GetResources().IsInUse(lease)) {
            if (!UploadRGBA8Indirection2D(
                    m_Desc.IndirectionDim, m_IndirectionRGBA, "TerrainRVTIndirection", m_IndirectionTex)) {
                return false;
            }
            m_IndirDirty = false;
        }
    }
    UpdateTelemetryLocked();
    return true;
}

bool TerrainRVTPagePool::GetIndirectionUploadSnapshot(
    uint32_t& outDim,
    std::vector<uint8_t>& outRGBA,
    uint64_t& outRevision) const {
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized || !m_IndirDirty || m_IndirectionRGBA.empty()) {
        return false;
    }
    outDim = m_Desc.IndirectionDim;
    outRGBA = m_IndirectionRGBA;
    outRevision = m_IndirRevision;
    return true;
}

void TerrainRVTPagePool::MarkIndirectionUploaded(uint64_t uploadedRevision) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_Initialized && m_IndirRevision == uploadedRevision) {
        m_IndirDirty = false;
    }
}

void TerrainRVTPagePool::RevertPlannedBakes(const std::vector<TerrainRVTBakeJob>& jobs) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized || jobs.empty()) {
        return;
    }
    for (const auto& job : jobs) {
        const TerrainRVTPageKey key{ job.TileX, job.TileZ };
        const auto it = m_TileToSlot.find(key);
        if (it == m_TileToSlot.end()) {
            continue;
        }
        const uint32_t slotIdx = it->second;
        const uint32_t expectedSlotIdx = job.SlotY * m_Desc.PhysicalSlotsPerAxis + job.SlotX;
        if (slotIdx >= m_Slots.size() || slotIdx != expectedSlotIdx || !m_Slots[slotIdx].Occupied) {
            continue;
        }
        if (!m_Slots[slotIdx].Dirty) {
            m_Slots[slotIdx].Dirty = true;
            if (m_BakedPageCount > 0ull) {
                --m_BakedPageCount;
            }
        }
        UpdateIndirectionCellLocked(job.TileX, job.TileZ, 0u, false);
    }
}

std::shared_ptr<const RHI::RHITexture> TerrainRVTPagePool::GetAlbedoRoughAtlasTexture() const {
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_AlbedoRoughAtlasTex;
}

std::shared_ptr<const RHI::RHITexture> TerrainRVTPagePool::GetNormalORMAtlasTexture() const {
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_NormalORMAtlasTex;
}

std::shared_ptr<const RHI::RHITexture> TerrainRVTPagePool::GetIndirectionTexture() const {
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_IndirectionTex;
}

TerrainRVTWindowState TerrainRVTPagePool::GetWindowState() const {
    std::lock_guard<std::mutex> lock(m_Mutex);
    TerrainRVTWindowState w{};
    w.OriginTileX = m_OriginTileX;
    w.OriginTileZ = m_OriginTileZ;
    const double tileSize = static_cast<double>(m_Desc.TileWorldSizeMeters);
    w.OriginRelXZ = glm::vec2(
        static_cast<float>(static_cast<double>(m_OriginTileX) * tileSize - m_ViewOriginD.x),
        static_cast<float>(static_cast<double>(m_OriginTileZ) * tileSize - m_ViewOriginD.z));
    w.TileWorldSizeMeters = m_Desc.TileWorldSizeMeters;
    w.IndirectionDim = m_Desc.IndirectionDim;
    w.PhysicalSlotsPerAxis = m_Desc.PhysicalSlotsPerAxis;
    w.PageResolution = m_Desc.PageResolution;
    w.BorderTexels = m_Desc.BorderTexels;
    return w;
}

TerrainRVTPagePoolStats TerrainRVTPagePool::GetStats() const {
    std::lock_guard<std::mutex> lock(m_Mutex);
    TerrainRVTPagePoolStats s{};
    s.IndirectionDim = m_Desc.IndirectionDim;
    s.PhysicalSlotCapacity = m_Desc.PhysicalSlotsPerAxis * m_Desc.PhysicalSlotsPerAxis;
    s.ResidentPageCount = static_cast<uint32_t>(m_TileToSlot.size());
    for (const PhysicalSlot& slot : m_Slots) {
        if (slot.Occupied && slot.Dirty) {
            ++s.DirtyPageCount;
        }
    }
    s.AllocationCount = m_AllocationCount;
    s.EvictionCount = m_EvictionCount;
    s.InvalidationCount = m_InvalidationCount;
    s.BakedPageCount = m_BakedPageCount;
    s.BackingBytes = ComputeFixedAtlasBackingBytes(m_Desc);
    s.ContentRevision = m_ContentRevision;
    return s;
}

} // namespace Kite
