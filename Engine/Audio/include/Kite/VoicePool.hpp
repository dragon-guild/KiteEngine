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
#include <Kite/SoundCue.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <string_view>
#include <vector>

namespace Kite {

    using VoiceHandle = uint64_t;
    inline constexpr VoiceHandle kInvalidVoiceHandle = 0ull;

    KITE_API uint64_t HashAudioName(std::string_view name) noexcept;

    struct VoiceDescriptor {
        uint64_t ConcurrencyGroupHash = 0ull;
        uint32_t GroupMaxVoices = 8u;
        VoiceStealPolicy StealPolicy = VoiceStealPolicy::Quietest;
        float Priority = 1.0f;
        float EffectiveGain = 1.0f;
        float DistanceToListener = 0.0f;
        float DurationSeconds = 0.0f; // 0 = manual release / infinite
        float MaxDistance = 50.0f;
        float DopplerFactor = 1.0f;
        bool Looping = false;
        bool Virtualize = true;
        bool Spatialized = true;
        uint32_t BusIndex = 1u; // SFX
        glm::vec3 Position{ 0.0f };
        glm::vec3 Velocity{ 0.0f };
    };

    struct VoiceSlotState {
        bool Active = false;
        bool Virtualized = false;
        uint32_t Generation = 1u;
        uint64_t SpawnSequence = 0ull;
        float PlayheadSeconds = 0.0f;
        float Pitch = 1.0f;
        float CurrentGain = 1.0f;
        float CurrentLpfHz = 20000.0f;
        VoiceDescriptor Desc{};
    };

    // Zero-steady-state-allocation concurrency & virtualization voice pool.
    class VoicePool {
    public:
        KITE_API explicit VoicePool(uint32_t capacity = 64u);

        KITE_API void Initialize(uint32_t capacity);
        KITE_API void Clear() noexcept;

        KITE_API bool Acquire(const VoiceDescriptor& desc, VoiceHandle& outHandle, uint32_t* outStolenSlotIndex = nullptr) noexcept;
        KITE_API bool Release(VoiceHandle handle) noexcept;
        KITE_API bool IsValid(VoiceHandle handle) const noexcept;

        KITE_API VoiceSlotState* GetSlot(VoiceHandle handle) noexcept;
        KITE_API const VoiceSlotState* GetSlot(VoiceHandle handle) const noexcept;
        KITE_API VoiceSlotState* GetSlotByIndex(uint32_t index) noexcept;
        KITE_API const VoiceSlotState* GetSlotByIndex(uint32_t index) const noexcept;

        // Advances playheads, updates virtualization hysteresis against listener position, and retires finished voices.
        KITE_API void Update(float dt, const glm::vec3& listenerPos) noexcept;

        KITE_API uint32_t GetCapacity() const noexcept { return static_cast<uint32_t>(m_Slots.size()); }
        KITE_API uint32_t GetActiveVoiceCount() const noexcept { return m_ActiveCount; }
        KITE_API uint32_t GetPhysicalVoiceCount() const noexcept { return m_PhysicalCount; }
        KITE_API uint32_t GetVirtualizedVoiceCount() const noexcept { return m_VirtualizedCount; }
        KITE_API uint32_t GetGroupActiveCount(uint64_t groupHash) const noexcept;
        KITE_API uint64_t GetTotalStolenCount() const noexcept { return m_TotalStolen; }
        KITE_API uint64_t GetTotalRejectedCount() const noexcept { return m_TotalRejected; }
        KITE_API uint64_t GetTotalAcquiredCount() const noexcept { return m_TotalAcquired; }

    private:
        uint32_t PickVictimSlot(uint64_t groupFilter, VoiceStealPolicy policy, bool filterByGroup) const noexcept;
        bool CanCandidateSteal(const VoiceDescriptor& candidate, const VoiceSlotState& victim, VoiceStealPolicy policy) const noexcept;
        static VoiceHandle PackHandle(uint32_t index, uint32_t generation) noexcept;
        static uint32_t UnpackIndex(VoiceHandle handle) noexcept;
        static uint32_t UnpackGeneration(VoiceHandle handle) noexcept;
        void RecomputeCounts() noexcept;

        std::vector<VoiceSlotState> m_Slots;
        uint64_t m_NextSpawnSeq = 1ull;
        uint32_t m_ActiveCount = 0u;
        uint32_t m_PhysicalCount = 0u;
        uint32_t m_VirtualizedCount = 0u;
        uint64_t m_TotalAcquired = 0ull;
        uint64_t m_TotalStolen = 0ull;
        uint64_t m_TotalRejected = 0ull;
    };

} // namespace Kite
