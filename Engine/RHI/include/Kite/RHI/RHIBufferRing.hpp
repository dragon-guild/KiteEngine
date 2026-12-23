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

#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Kite::RHI {

    struct RHIBufferRingDesc {
        RHIBufferDesc BufferDesc;
        uint32_t MinSlots = 3;
        uint32_t MaxSlots = 8;
    };

    /**
     * Frame-token-indexed ring of host-upload / constant buffers.
     * Prevents CPU writes for frame N+1 from aliasing GPU reads of frame N.
     */
    class RHIBufferRing {
    public:
        RHIBufferRing() = default;
        ~RHIBufferRing() { Shutdown(); }

        RHIBufferRing(const RHIBufferRing&) = delete;
        RHIBufferRing& operator=(const RHIBufferRing&) = delete;
        RHIBufferRing(RHIBufferRing&&) noexcept = default;
        RHIBufferRing& operator=(RHIBufferRing&&) noexcept = default;

        bool Init(const RHIBufferRingDesc& desc, const void* initialData = nullptr);
        void Shutdown();

        bool IsValid() const;

        // Acquires an idle slot holding a buffer of at least requiredBytes.
        // Grows lazily up to MaxSlots or waits on the oldest completion token.
        RHIBuffer* AcquireIdle(uint64_t requiredBytes = 0, const void* initialData = nullptr);
        bool UpdateActiveData(const void* data, uint64_t size, uint64_t offset = 0);

        RHIBuffer* GetActiveBuffer();
        const RHIBuffer* GetActiveBuffer() const;
        RHIBuffer& GetActiveRef();
        const RHIBuffer& GetActiveRef() const;

        void StampActive(RHICompletionToken token);
        void StampAllActiveInUse(RHICompletionToken token);

        uint32_t GetSlotCount() const { return static_cast<uint32_t>(m_Slots.size()); }
        size_t GetActiveSlotIndex() const { return m_ActiveSlot; }
        const RHIBufferRingDesc& GetDesc() const { return m_Desc; }

    private:
        struct Slot {
            RHIBuffer Buffer;
            RHICompletionToken LastUsedToken{};
            bool NeedsCompletionStamp = false;
        };

        bool InitSlot(size_t slotIndex, uint64_t bytes, const void* initialData, Slot& outSlot);
        static bool IsSlotBusy(RHIDevice& device, const Slot& slot);

        RHIBufferRingDesc m_Desc{};
        std::vector<Slot> m_Slots;
        size_t m_ActiveSlot = 0;
        bool m_Initialized = false;
    };

}
