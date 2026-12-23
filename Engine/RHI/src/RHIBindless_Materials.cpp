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

#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/Log.hpp>

#include <algorithm>
#include <cstring>

namespace Kite::RHI {

    namespace {
        template <typename RangeVec>
        void AppendAndCoalesceRange(RangeVec& ranges,
                                    uint32_t offset,
                                    uint32_t size) {
            if (size == 0u) return;
            if (!ranges.empty()) {
                auto& back = ranges.back();
                const uint32_t backEnd = back.Offset + back.Size;
                const uint32_t newEnd = offset + size;
                if (offset <= backEnd && newEnd >= back.Offset) {
                    const uint32_t mergedStart = std::min(back.Offset, offset);
                    const uint32_t mergedEnd = std::max(backEnd, newEnd);
                    back.Offset = mergedStart;
                    back.Size = mergedEnd - mergedStart;
                    return;
                }
            }
            ranges.push_back({ offset, size });
        }

        template <typename RangeVec>
        void SortAndCoalesceRanges(RangeVec& ranges) {
            if (ranges.size() <= 1u) return;
            std::sort(ranges.begin(), ranges.end(), [](const auto& a, const auto& b) {
                return a.Offset < b.Offset;
            });
            size_t write = 0u;
            for (size_t i = 1u; i < ranges.size(); ++i) {
                auto& dst = ranges[write];
                const auto& cur = ranges[i];
                if (cur.Offset <= dst.Offset + dst.Size) {
                    const uint32_t end = std::max(dst.Offset + dst.Size, cur.Offset + cur.Size);
                    dst.Size = end - dst.Offset;
                } else {
                    ++write;
                    ranges[write] = cur;
                }
            }
            ranges.resize(write + 1u);
        }
    } // namespace

    void RHIBindlessRegistry::MarkMaterialSlotDirtyLocked(uint32_t slotIndex) {
        if (slotIndex >= m_MaterialHeapShadow.size()) return;
        const uint32_t matOffset = slotIndex * static_cast<uint32_t>(sizeof(GPUBindlessMaterialRecord));
        const uint32_t relOffset = slotIndex * static_cast<uint32_t>(sizeof(GPUMaterialReliefRecord));
        AppendAndCoalesceRange(m_DirtyMaterialRanges, matOffset, static_cast<uint32_t>(sizeof(GPUBindlessMaterialRecord)));
        AppendAndCoalesceRange(m_DirtyReliefRanges, relOffset, static_cast<uint32_t>(sizeof(GPUMaterialReliefRecord)));
        m_MaterialHeapDirty = true;
    }

    void RHIBindlessRegistry::MarkParamRangeDirtyLocked(uint32_t offset, uint32_t byteSize) {
        if (byteSize == 0u || offset >= m_ParamHeapShadow.size()) return;
        const uint32_t clampedSize = std::min<uint32_t>(byteSize, static_cast<uint32_t>(m_ParamHeapShadow.size()) - offset);
        AppendAndCoalesceRange(m_DirtyParamRanges, offset, clampedSize);
        m_ParamHeapDirty = true;
    }

    BindlessResourceHandle RHIBindlessRegistry::RegisterMaterialRecord(const GPUBindlessMaterialRecord& record) {
        return RegisterMaterialRecord(record, GPUMaterialReliefRecord{});
    }

    BindlessResourceHandle RHIBindlessRegistry::RegisterMaterialRecord(const GPUBindlessMaterialRecord& record,
                                                                         const GPUMaterialReliefRecord& reliefRecord) {
        if (!IsInitialized()) return {};
        std::lock_guard<std::mutex> lock(m_Mutex);
        ReclaimRetiredSlotsLocked();
        if (m_MaterialFreeList.empty()) {
            ++m_Diagnostics.CapacityExhaustions;
            return { 0u, 1u, BindlessResourceDomain::MaterialRecord };
        }
        const uint32_t idx = m_MaterialFreeList.back();
        m_MaterialFreeList.pop_back();
        MaterialSlot& slot = m_MaterialSlots[idx];
        slot.Record = record;
        slot.Record.TextureIndices1AndMeta.w = slot.Generation;
        slot.ReliefRecord = reliefRecord;
        slot.Occupied = true;
        slot.PendingRetire = false;
        m_MaterialHeapShadow[idx] = slot.Record;
        m_MaterialReliefShadow[idx] = slot.ReliefRecord;
        ++m_Diagnostics.ActiveMaterials;
        MarkMaterialSlotDirtyLocked(idx);
        return { idx, slot.Generation, BindlessResourceDomain::MaterialRecord };
    }

    bool RHIBindlessRegistry::UpdateMaterialRecord(BindlessResourceHandle handle, const GPUBindlessMaterialRecord& record) {
        return UpdateMaterialRecord(handle, record, GPUMaterialReliefRecord{});
    }

    bool RHIBindlessRegistry::UpdateMaterialRecord(BindlessResourceHandle handle,
                                                   const GPUBindlessMaterialRecord& record,
                                                   const GPUMaterialReliefRecord& reliefRecord) {
        if (!IsInitialized() || handle.Domain != BindlessResourceDomain::MaterialRecord ||
            handle.Index >= m_MaterialSlots.size()) {
            return false;
        }
        std::lock_guard<std::mutex> lock(m_Mutex);
        MaterialSlot& slot = m_MaterialSlots[handle.Index];
        if (!slot.Occupied || slot.PendingRetire || slot.Generation != handle.Generation) {
            ++m_Diagnostics.StaleHandleLookups;
            return false;
        }
        slot.Record = record;
        slot.Record.TextureIndices1AndMeta.w = slot.Generation;
        slot.ReliefRecord = reliefRecord;
        m_MaterialHeapShadow[handle.Index] = slot.Record;
        m_MaterialReliefShadow[handle.Index] = slot.ReliefRecord;
        MarkMaterialSlotDirtyLocked(handle.Index);
        return true;
    }

    uint32_t RHIBindlessRegistry::ResolveMaterialIndex(BindlessResourceHandle handle) {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_Initialized || handle.Domain != BindlessResourceDomain::MaterialRecord || handle.Generation == 0u) {
            ++m_Diagnostics.MissingHandleLookups;
            return 0u;
        }
        if (handle.Index >= m_MaterialSlots.size() || !m_MaterialSlots[handle.Index].Occupied ||
            m_MaterialSlots[handle.Index].PendingRetire || m_MaterialSlots[handle.Index].Generation != handle.Generation) {
            ++m_Diagnostics.StaleHandleLookups;
            return 0u;
        }
        return handle.Index;
    }

    bool RHIBindlessRegistry::UnregisterMaterialRecord(BindlessResourceHandle handle, RHICompletionToken inFlightToken) {
        if (!IsInitialized() || handle.Domain != BindlessResourceDomain::MaterialRecord ||
            handle.Index < 1u || handle.Index >= m_MaterialSlots.size()) {
            return false;
        }
        std::lock_guard<std::mutex> lock(m_Mutex);
        MaterialSlot& slot = m_MaterialSlots[handle.Index];
        if (!slot.Occupied || slot.Generation != handle.Generation || slot.PendingRetire) {
            ++m_Diagnostics.StaleHandleLookups;
            KITE_CORE_WARN("RHIBindlessRegistry: stale UnregisterMaterialRecord index={0} gen={1}", handle.Index, handle.Generation);
            return false;
        }
        if (!inFlightToken || RHIDevice::Get().IsCompleted(inFlightToken)) {
            slot.Record = {};
            slot.ReliefRecord = {};
            slot.Occupied = false;
            ++slot.Generation;
            if (m_Diagnostics.ActiveMaterials > 1u) --m_Diagnostics.ActiveMaterials;
            m_MaterialFreeList.push_back(handle.Index);
            m_MaterialHeapShadow[handle.Index] = {};
            m_MaterialReliefShadow[handle.Index] = {};
            MarkMaterialSlotDirtyLocked(handle.Index);
            ++m_Diagnostics.ReclaimedRetirements;
            return true;
        }
        slot.PendingRetire = true;
        m_PendingRetirements.push_back({ BindlessResourceDomain::MaterialRecord, handle.Index, inFlightToken, {} });
        return true;
    }

    BindlessResourceHandle RHIBindlessRegistry::AllocateMaterialGraphParamBlock(const void* data, uint32_t byteSize) {
        if (!IsInitialized() || byteSize == 0u || (!data && byteSize > 0u)) {
            return {};
        }
        std::lock_guard<std::mutex> lock(m_Mutex);
        ReclaimRetiredSlotsLocked();
        const uint32_t alignedSize = std::max(16u, (byteSize + 15u) & ~15u);

        for (auto& range : m_ParamBlockRanges) {
            if (!range.Occupied && !range.PendingRetire && range.Size >= alignedSize) {
                range.Occupied = true;
                ++range.Generation;
                if (range.Generation == 0u) range.Generation = 1u;
                std::fill(m_ParamHeapShadow.begin() + range.Offset,
                          m_ParamHeapShadow.begin() + range.Offset + range.Size,
                          0u);
                std::memcpy(m_ParamHeapShadow.data() + range.Offset, data, byteSize);
                MarkParamRangeDirtyLocked(range.Offset, range.Size);
                ++m_Diagnostics.ActiveParamBlocks;
                return { range.Offset, range.Generation, BindlessResourceDomain::MaterialGraphParamBlock };
            }
        }

        if (alignedSize > m_ParamHeapShadow.size() ||
            m_ParamHeapCursor > static_cast<uint32_t>(m_ParamHeapShadow.size()) - alignedSize) {
            ++m_Diagnostics.CapacityExhaustions;
            return {};
        }

        const uint32_t offset = m_ParamHeapCursor;
        m_ParamHeapCursor += alignedSize;
        std::memcpy(m_ParamHeapShadow.data() + offset, data, byteSize);
        const size_t rangeIdx = m_ParamBlockRanges.size();
        m_ParamBlockRanges.push_back({ offset, alignedSize, 1u, true, false });
        m_ParamBlockByOffset[offset] = rangeIdx;
        MarkParamRangeDirtyLocked(offset, alignedSize);
        ++m_Diagnostics.ActiveParamBlocks;
        return { offset, 1u, BindlessResourceDomain::MaterialGraphParamBlock };
    }

    bool RHIBindlessRegistry::UpdateMaterialGraphParamBlock(BindlessResourceHandle handle, const void* data, uint32_t byteSize) {
        if (!IsInitialized() || handle.Domain != BindlessResourceDomain::MaterialGraphParamBlock ||
            !data || byteSize == 0u) {
            return false;
        }
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_ParamBlockByOffset.find(handle.Index);
        if (it == m_ParamBlockByOffset.end()) {
            ++m_Diagnostics.MissingHandleLookups;
            return false;
        }
        ParamBlockRange& range = m_ParamBlockRanges[it->second];
        if (!range.Occupied || range.PendingRetire || range.Generation != handle.Generation || byteSize > range.Size) {
            ++m_Diagnostics.StaleHandleLookups;
            return false;
        }
        std::fill(m_ParamHeapShadow.begin() + range.Offset,
                  m_ParamHeapShadow.begin() + range.Offset + range.Size,
                  0u);
        std::memcpy(m_ParamHeapShadow.data() + range.Offset, data, byteSize);
        MarkParamRangeDirtyLocked(range.Offset, range.Size);
        return true;
    }

    bool RHIBindlessRegistry::FreeMaterialGraphParamBlock(BindlessResourceHandle handle, RHICompletionToken inFlightToken) {
        if (!IsInitialized() || handle.Domain != BindlessResourceDomain::MaterialGraphParamBlock) {
            return false;
        }
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_ParamBlockByOffset.find(handle.Index);
        if (it == m_ParamBlockByOffset.end()) {
            ++m_Diagnostics.MissingHandleLookups;
            return false;
        }
        const size_t rangeIdx = it->second;
        ParamBlockRange& range = m_ParamBlockRanges[rangeIdx];
        if (!range.Occupied || range.Generation != handle.Generation || range.PendingRetire) {
            ++m_Diagnostics.StaleHandleLookups;
            KITE_CORE_WARN("RHIBindlessRegistry: stale FreeMaterialGraphParamBlock offset={0} gen={1}", handle.Index, handle.Generation);
            return false;
        }
        if (!inFlightToken || RHIDevice::Get().IsCompleted(inFlightToken)) {
            std::fill(m_ParamHeapShadow.begin() + range.Offset,
                      m_ParamHeapShadow.begin() + range.Offset + range.Size,
                      0u);
            range.Occupied = false;
            ++range.Generation;
            if (range.Generation == 0u) range.Generation = 1u;
            if (m_Diagnostics.ActiveParamBlocks > 0u) --m_Diagnostics.ActiveParamBlocks;
            MarkParamRangeDirtyLocked(range.Offset, range.Size);
            ++m_Diagnostics.ReclaimedRetirements;
            return true;
        }
        range.PendingRetire = true;
        m_PendingRetirements.push_back({ BindlessResourceDomain::MaterialGraphParamBlock, static_cast<uint32_t>(rangeIdx), inFlightToken, {} });
        return true;
    }

    bool RHIBindlessRegistry::UpdateMaterialCollectionHeader(const void* data, uint32_t byteSize) {
        if (!IsInitialized() || !data || byteSize == 0u ||
            byteSize > kMaterialCollectionHeaderBytes || byteSize > m_ParamHeapShadow.size()) {
            return false;
        }
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (std::memcmp(m_ParamHeapShadow.data(), data, byteSize) != 0) {
            std::memcpy(m_ParamHeapShadow.data(), data, byteSize);
            MarkParamRangeDirtyLocked(0u, byteSize);
        }
        return true;
    }

    void RHIBindlessRegistry::ReclaimStagingSlicesLocked() {
        auto& device = RHIDevice::Get();
        if (m_StagingInFlightCount == 0u || !device.IsNativeReady()) {
            if (m_StagingInFlightCount == 0u) {
                m_StagingHead = 0u;
                m_StagingTail = 0u;
            }
            return;
        }
        device.PollCompletedSubmissions();
        const auto& resources = device.GetResources();
        while (m_StagingInFlightCount > 0u) {
            StagingInFlightSlice& front = m_StagingInFlight[m_StagingInFlightHead];
            // Pooled FlushCmdSlots command buffers are reused every 4 flushes, so once
            // a slice has an explicit submission token, track completion via that token
            // rather than CmdLease state (which may belong to a later flush submission).
            const bool done = front.Token
                ? device.IsCompleted(front.Token)
                : (!front.CmdLease.IsLive() ||
                   (!resources.IsRecording(front.CmdLease) &&
                    !resources.IsExecutable(front.CmdLease) &&
                    !resources.IsInUse(front.CmdLease)));
            if (!done) {
                break;
            }
            front = {};
            m_StagingInFlightHead = (m_StagingInFlightHead + 1u) % static_cast<uint32_t>(m_StagingInFlight.size());
            --m_StagingInFlightCount;
        }
        if (m_StagingInFlightCount == 0u) {
            m_StagingHead = 0u;
            m_StagingTail = 0u;
        } else {
            m_StagingTail = m_StagingInFlight[m_StagingInFlightHead].Offset;
        }
    }

    bool RHIBindlessRegistry::AllocateStagingSliceLocked(uint32_t byteSize, uint32_t& outOffset) {
        const uint32_t alignedSize = (byteSize + 15u) & ~15u;
        if (alignedSize == 0u || alignedSize > m_HeapStagingSize) {
            KITE_CORE_ERROR("AllocateStagingSliceLocked: invalid alignedSize={} heapStagingSize={}",
                alignedSize, m_HeapStagingSize);
            return false;
        }
        auto& device = RHIDevice::Get();
        const int maxAttempts = static_cast<int>(m_StagingInFlight.size()) + 2;
        for (int attempt = 0; attempt < maxAttempts; ++attempt) {
            ReclaimStagingSlicesLocked();
            if (m_StagingInFlightCount < m_StagingInFlight.size()) {
                if (m_StagingInFlightCount == 0u) {
                    outOffset = 0u;
                    m_StagingHead = alignedSize;
                    m_StagingTail = 0u;
                    return true;
                }
                if (m_StagingHead >= m_StagingTail) {
                    if (m_StagingHead + alignedSize <= m_HeapStagingSize) {
                        outOffset = m_StagingHead;
                        m_StagingHead += alignedSize;
                        return true;
                    }
                    if (alignedSize <= m_StagingTail) {
                        outOffset = 0u;
                        m_StagingHead = alignedSize;
                        return true;
                    }
                } else if (m_StagingHead + alignedSize <= m_StagingTail) {
                    outOffset = m_StagingHead;
                    m_StagingHead += alignedSize;
                    return true;
                }
            }
            if (m_StagingInFlightCount > 0u) {
                const auto& front = m_StagingInFlight[m_StagingInFlightHead];
                if (front.Token) {
                    device.WaitForCompletion(front.Token, 2000u);
                } else {
                    device.PollCompletedSubmissions();
                }
            }
        }
        KITE_CORE_ERROR("AllocateStagingSliceLocked: exhausted after {} attempts need={} inFlight={} head={} tail={}",
            maxAttempts, alignedSize, m_StagingInFlightCount, m_StagingHead, m_StagingTail);
        return false;
    }

    bool RHIBindlessRegistry::RecordMaterialHeapUploadsLocked(RHICommandBuffer& cmdBuffer,
                                                              RHICompletionToken* outTokenForSlice) {
        const bool anyMat = !m_DirtyMaterialRanges.empty();
        const bool anyRel = !m_DirtyReliefRanges.empty();
        const bool anyParam = !m_DirtyParamRanges.empty();
        if (!anyMat && !anyRel && !anyParam) {
            m_MaterialHeapDirty = false;
            m_ParamHeapDirty = false;
            m_Diagnostics.LastMaterialUploadBytes = 0ull;
            m_Diagnostics.LastParamUploadBytes = 0ull;
            return true;
        }
        if (!m_HeapStagingMapped || !m_HeapStagingBuffer.IsValid() || !cmdBuffer.IsRecording()) {
            return false;
        }

        SortAndCoalesceRanges(m_DirtyMaterialRanges);
        SortAndCoalesceRanges(m_DirtyReliefRanges);
        SortAndCoalesceRanges(m_DirtyParamRanges);

        uint64_t matBytes = 0ull;
        uint64_t relBytes = 0ull;
        uint64_t paramBytes = 0ull;
        for (const auto& r : m_DirtyMaterialRanges) matBytes += r.Size;
        for (const auto& r : m_DirtyReliefRanges) relBytes += r.Size;
        for (const auto& r : m_DirtyParamRanges) paramBytes += r.Size;

        const uint64_t totalNeeded64 = matBytes + relBytes + paramBytes;
        if (totalNeeded64 == 0ull || totalNeeded64 > m_HeapStagingSize) {
            return false;
        }
        const uint32_t totalNeeded = static_cast<uint32_t>(totalNeeded64);

        if (!cmdBuffer.KeepAlive(m_HeapStagingBuffer.AcquireLease())) {
            return false;
        }
        if ((anyMat && !cmdBuffer.KeepAlive(m_MaterialHeapBuffer.AcquireLease())) ||
            (anyRel && !cmdBuffer.KeepAlive(m_MaterialReliefHeapBuffer.AcquireLease())) ||
            (anyParam && !cmdBuffer.KeepAlive(m_MaterialGraphParamHeapBuffer.AcquireLease()))) {
            return false;
        }

        uint32_t stagingBase = 0u;
        if (!AllocateStagingSliceLocked(totalNeeded, stagingBase)) {
            return false;
        }

        uint32_t writeCursor = stagingBase;
        const auto* matSrc = reinterpret_cast<const uint8_t*>(m_MaterialHeapShadow.data());
        for (const auto& r : m_DirtyMaterialRanges) {
            std::memcpy(m_HeapStagingMapped + writeCursor, matSrc + r.Offset, r.Size);
            cmdBuffer.CopyBuffer(*m_MaterialHeapBuffer.GetNative(), r.Offset,
                                 *m_HeapStagingBuffer.GetNative(), writeCursor, r.Size);
            writeCursor += r.Size;
        }
        const auto* relSrc = reinterpret_cast<const uint8_t*>(m_MaterialReliefShadow.data());
        for (const auto& r : m_DirtyReliefRanges) {
            std::memcpy(m_HeapStagingMapped + writeCursor, relSrc + r.Offset, r.Size);
            cmdBuffer.CopyBuffer(*m_MaterialReliefHeapBuffer.GetNative(), r.Offset,
                                 *m_HeapStagingBuffer.GetNative(), writeCursor, r.Size);
            writeCursor += r.Size;
        }
        const auto* paramSrc = m_ParamHeapShadow.data();
        for (const auto& r : m_DirtyParamRanges) {
            std::memcpy(m_HeapStagingMapped + writeCursor, paramSrc + r.Offset, r.Size);
            cmdBuffer.CopyBuffer(*m_MaterialGraphParamHeapBuffer.GetNative(), r.Offset,
                                 *m_HeapStagingBuffer.GetNative(), writeCursor, r.Size);
            writeCursor += r.Size;
        }

        if (anyMat) {
            cmdBuffer.TransitionBuffer(m_MaterialHeapBuffer.GetNative(), RHIAccess::None,
                                       RHIAccess::ShaderResourceRead, RHIPipelineStage::None,
                                       RHIPipelineStage::AllShaders);
        }
        if (anyRel) {
            cmdBuffer.TransitionBuffer(m_MaterialReliefHeapBuffer.GetNative(), RHIAccess::None,
                                       RHIAccess::ShaderResourceRead, RHIPipelineStage::None,
                                       RHIPipelineStage::AllShaders);
        }
        if (anyParam) {
            cmdBuffer.TransitionBuffer(m_MaterialGraphParamHeapBuffer.GetNative(), RHIAccess::None,
                                       RHIAccess::ShaderResourceRead, RHIPipelineStage::None,
                                       RHIPipelineStage::AllShaders);
        }

        const uint32_t slotIdx = (m_StagingInFlightHead + m_StagingInFlightCount) %
                                 static_cast<uint32_t>(m_StagingInFlight.size());
        m_StagingInFlight[slotIdx] = {
            stagingBase,
            (totalNeeded + 15u) & ~15u,
            outTokenForSlice ? *outTokenForSlice : RHICompletionToken{},
            cmdBuffer.AcquireLease()
        };
        ++m_StagingInFlightCount;

        m_Diagnostics.LastMaterialUploadBytes = matBytes + relBytes;
        m_Diagnostics.LastParamUploadBytes = paramBytes;
        m_Diagnostics.TotalMaterialUploadBytes += (matBytes + relBytes);
        m_Diagnostics.TotalParamUploadBytes += paramBytes;
        if (anyMat || anyRel) {
            ++m_Diagnostics.MaterialHeapUploads;
        }
        if (anyParam) {
            ++m_Diagnostics.ParamHeapUploads;
        }
        ++m_Diagnostics.DirtyCopyBatches;

        m_DirtyMaterialRanges.clear();
        m_DirtyReliefRanges.clear();
        m_DirtyParamRanges.clear();
        m_MaterialHeapDirty = false;
        m_ParamHeapDirty = false;
        return true;
    }

    bool RHIBindlessRegistry::RecordMaterialHeapUploads(RHICommandBuffer& cmdBuffer) {
        if (!IsInitialized()) return false;
        std::lock_guard<std::mutex> lock(m_Mutex);
        ReclaimRetiredSlotsLocked();
        return RecordMaterialHeapUploadsLocked(cmdBuffer, nullptr);
    }

    bool RHIBindlessRegistry::FlushMaterialHeapLocked() {
        const bool anyMat = !m_DirtyMaterialRanges.empty();
        const bool anyRel = !m_DirtyReliefRanges.empty();
        const bool anyParam = !m_DirtyParamRanges.empty();
        if (!anyMat && !anyRel && !anyParam) {
            m_MaterialHeapDirty = false;
            m_ParamHeapDirty = false;
            return true;
        }

        auto& device = RHIDevice::Get();
        if (!device.CanSubmit()) return false;
        device.PollCompletedSubmissions();

        FlushCmdSlot* chosen = nullptr;
        for (uint32_t i = 0u; i < static_cast<uint32_t>(m_FlushCmdSlots.size()); ++i) {
            const uint32_t idx = (m_FlushCmdCursor + i) % static_cast<uint32_t>(m_FlushCmdSlots.size());
            auto& slot = m_FlushCmdSlots[idx];
            if (!slot.Token || device.IsCompleted(slot.Token)) {
                chosen = &slot;
                m_FlushCmdCursor = (idx + 1u) % static_cast<uint32_t>(m_FlushCmdSlots.size());
                break;
            }
        }
        if (!chosen) {
            chosen = &m_FlushCmdSlots[m_FlushCmdCursor];
            m_FlushCmdCursor = (m_FlushCmdCursor + 1u) % static_cast<uint32_t>(m_FlushCmdSlots.size());
            if (chosen->Token) {
                device.WaitForCompletion(chosen->Token, 2000u);
            }
        }

        if (!chosen->Cmd) {
            chosen->Cmd = std::make_unique<RHICommandBuffer>();
        }
        if (!chosen->Cmd->IsValid()) {
            if (!chosen->Cmd->Init(device.GetGraphicsQueue())) {
                return false;
            }
        } else if (!chosen->Cmd->Reset(false)) {
            if (!chosen->Cmd->Init(device.GetGraphicsQueue())) {
                return false;
            }
        }

        if (!chosen->Cmd->Begin()) {
            return false;
        }
        if (!RecordMaterialHeapUploadsLocked(*chosen->Cmd, nullptr)) {
            (void)chosen->Cmd->End();
            return false;
        }
        if (!chosen->Cmd->End()) {
            return false;
        }
        RHICompletionToken submitToken{};
        if (!chosen->Cmd->SubmitAsync(submitToken, device.GetGraphicsQueue())) {
            return false;
        }
        chosen->Token = submitToken;
        if (m_StagingInFlightCount > 0u) {
            const uint32_t lastIdx = (m_StagingInFlightHead + m_StagingInFlightCount - 1u) %
                                     static_cast<uint32_t>(m_StagingInFlight.size());
            m_StagingInFlight[lastIdx].Token = submitToken;
        }
        return true;
    }

    bool RHIBindlessRegistry::FlushMaterialHeap() {
        if (!IsInitialized()) return false;
        std::lock_guard<std::mutex> lock(m_Mutex);
        ReclaimRetiredSlotsLocked();
        return FlushMaterialHeapLocked();
    }

} // namespace Kite::RHI
