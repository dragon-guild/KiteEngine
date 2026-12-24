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

#include <Kite/VoicePool.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace Kite {

    uint64_t HashAudioName(std::string_view name) noexcept {
        uint64_t h = 14695981039346656037ull;
        for (unsigned char c : name) {
            h ^= c;
            h *= 1099511628211ull;
        }
        return h;
    }

    VoicePool::VoicePool(uint32_t capacity) {
        Initialize(capacity);
    }

    void VoicePool::Initialize(uint32_t capacity) {
        const uint32_t cap = std::max(1u, capacity);
        m_Slots.assign(cap, VoiceSlotState{});
        for (auto& s : m_Slots) {
            s.Generation = 1u;
        }
        m_NextSpawnSeq = 1ull;
        m_ActiveCount = 0u;
        m_PhysicalCount = 0u;
        m_VirtualizedCount = 0u;
        m_TotalAcquired = 0ull;
        m_TotalStolen = 0ull;
        m_TotalRejected = 0ull;
    }

    void VoicePool::Clear() noexcept {
        for (auto& s : m_Slots) {
            if (s.Active) {
                s.Active = false;
                s.Virtualized = false;
                s.Generation = (s.Generation + 1u == 0u) ? 1u : (s.Generation + 1u);
            }
        }
        m_ActiveCount = 0u;
        m_PhysicalCount = 0u;
        m_VirtualizedCount = 0u;
    }

    VoiceHandle VoicePool::PackHandle(uint32_t index, uint32_t generation) noexcept {
        return (static_cast<uint64_t>(generation) << 32) | static_cast<uint64_t>(index);
    }

    uint32_t VoicePool::UnpackIndex(VoiceHandle handle) noexcept {
        return static_cast<uint32_t>(handle & 0xFFFFFFFFull);
    }

    uint32_t VoicePool::UnpackGeneration(VoiceHandle handle) noexcept {
        return static_cast<uint32_t>((handle >> 32) & 0xFFFFFFFFull);
    }

    uint32_t VoicePool::GetGroupActiveCount(uint64_t groupHash) const noexcept {
        uint32_t count = 0u;
        for (const auto& s : m_Slots) {
            if (s.Active && s.Desc.ConcurrencyGroupHash == groupHash) {
                ++count;
            }
        }
        return count;
    }

    bool VoicePool::CanCandidateSteal(const VoiceDescriptor& candidate,
                                      const VoiceSlotState& victim,
                                      VoiceStealPolicy policy) const noexcept {
        switch (policy) {
            case VoiceStealPolicy::RejectNew:
                return false;
            case VoiceStealPolicy::Quietest:
                if (candidate.Priority != victim.Desc.Priority) {
                    return candidate.Priority > victim.Desc.Priority;
                }
                return candidate.EffectiveGain >= victim.CurrentGain;
            case VoiceStealPolicy::Furthest:
                return candidate.DistanceToListener <= victim.Desc.DistanceToListener;
            case VoiceStealPolicy::Oldest:
                return true;
            default:
                return true;
        }
    }

    uint32_t VoicePool::PickVictimSlot(uint64_t groupFilter,
                                       VoiceStealPolicy policy,
                                       bool filterByGroup) const noexcept {
        constexpr uint32_t kNone = std::numeric_limits<uint32_t>::max();
        if (policy == VoiceStealPolicy::RejectNew) {
            return kNone;
        }

        uint32_t bestIdx = kNone;
        for (uint32_t i = 0; i < static_cast<uint32_t>(m_Slots.size()); ++i) {
            const auto& s = m_Slots[i];
            if (!s.Active) continue;
            if (filterByGroup && s.Desc.ConcurrencyGroupHash != groupFilter) continue;

            if (bestIdx == kNone) {
                bestIdx = i;
                continue;
            }
            const auto& best = m_Slots[bestIdx];
            bool replace = false;
            if (policy == VoiceStealPolicy::Quietest) {
                if (s.Desc.Priority != best.Desc.Priority) {
                    replace = s.Desc.Priority < best.Desc.Priority;
                } else if (s.CurrentGain != best.CurrentGain) {
                    replace = s.CurrentGain < best.CurrentGain;
                } else {
                    replace = s.SpawnSequence < best.SpawnSequence;
                }
            } else if (policy == VoiceStealPolicy::Oldest) {
                replace = s.SpawnSequence < best.SpawnSequence;
            } else if (policy == VoiceStealPolicy::Furthest) {
                if (s.Desc.DistanceToListener != best.Desc.DistanceToListener) {
                    replace = s.Desc.DistanceToListener > best.Desc.DistanceToListener;
                } else {
                    replace = s.SpawnSequence < best.SpawnSequence;
                }
            }
            if (replace) bestIdx = i;
        }
        return bestIdx;
    }

    bool VoicePool::Acquire(const VoiceDescriptor& desc,
                            VoiceHandle& outHandle,
                            uint32_t* outStolenSlotIndex) noexcept {
        outHandle = kInvalidVoiceHandle;
        if (outStolenSlotIndex) *outStolenSlotIndex = std::numeric_limits<uint32_t>::max();
        if (m_Slots.empty()) return false;

        constexpr uint32_t kNone = std::numeric_limits<uint32_t>::max();
        uint32_t slotIdx = kNone;
        bool stolen = false;

        // 1. Enforce per-concurrency-group cap if configured.
        const uint32_t groupMax = desc.GroupMaxVoices;
        if (groupMax > 0u) {
            const uint32_t groupActive = GetGroupActiveCount(desc.ConcurrencyGroupHash);
            if (groupActive >= groupMax) {
                const uint32_t victimIdx = PickVictimSlot(desc.ConcurrencyGroupHash, desc.StealPolicy, true);
                if (victimIdx == kNone || !CanCandidateSteal(desc, m_Slots[victimIdx], desc.StealPolicy)) {
                    ++m_TotalRejected;
                    return false;
                }
                slotIdx = victimIdx;
                stolen = true;
            }
        }

        // 2. Find free slot if we didn't already pick a group victim.
        if (slotIdx == kNone) {
            for (uint32_t i = 0; i < static_cast<uint32_t>(m_Slots.size()); ++i) {
                if (!m_Slots[i].Active) {
                    slotIdx = i;
                    break;
                }
            }
        }

        // 3. Global pool full -> steal according to policy.
        if (slotIdx == kNone) {
            const uint32_t victimIdx = PickVictimSlot(0ull, desc.StealPolicy, false);
            if (victimIdx == kNone || !CanCandidateSteal(desc, m_Slots[victimIdx], desc.StealPolicy)) {
                ++m_TotalRejected;
                return false;
            }
            slotIdx = victimIdx;
            stolen = true;
        }

        VoiceSlotState& slot = m_Slots[slotIdx];
        if (stolen) {
            slot.Generation = (slot.Generation + 1u == 0u) ? 1u : (slot.Generation + 1u);
            ++m_TotalStolen;
            if (outStolenSlotIndex) *outStolenSlotIndex = slotIdx;
        } else if (slot.Generation == 0u) {
            slot.Generation = 1u;
        }

        slot.Active = true;
        slot.Virtualized = desc.Virtualize && desc.Spatialized && (desc.DistanceToListener > desc.MaxDistance * 1.05f);
        slot.SpawnSequence = m_NextSpawnSeq++;
        slot.PlayheadSeconds = 0.0f;
        slot.Pitch = 1.0f;
        slot.CurrentGain = desc.EffectiveGain;
        slot.CurrentLpfHz = 20000.0f;
        slot.Desc = desc;

        ++m_TotalAcquired;
        outHandle = PackHandle(slotIdx, slot.Generation);
        RecomputeCounts();
        return true;
    }

    bool VoicePool::Release(VoiceHandle handle) noexcept {
        if (handle == kInvalidVoiceHandle) return false;
        const uint32_t idx = UnpackIndex(handle);
        const uint32_t gen = UnpackGeneration(handle);
        if (idx >= m_Slots.size()) return false;
        auto& slot = m_Slots[idx];
        if (!slot.Active || slot.Generation != gen) return false;

        slot.Active = false;
        slot.Virtualized = false;
        slot.Generation = (slot.Generation + 1u == 0u) ? 1u : (slot.Generation + 1u);
        RecomputeCounts();
        return true;
    }

    bool VoicePool::IsValid(VoiceHandle handle) const noexcept {
        if (handle == kInvalidVoiceHandle) return false;
        const uint32_t idx = UnpackIndex(handle);
        const uint32_t gen = UnpackGeneration(handle);
        if (idx >= m_Slots.size()) return false;
        const auto& slot = m_Slots[idx];
        return slot.Active && slot.Generation == gen;
    }

    VoiceSlotState* VoicePool::GetSlot(VoiceHandle handle) noexcept {
        if (!IsValid(handle)) return nullptr;
        return &m_Slots[UnpackIndex(handle)];
    }

    const VoiceSlotState* VoicePool::GetSlot(VoiceHandle handle) const noexcept {
        if (!IsValid(handle)) return nullptr;
        return &m_Slots[UnpackIndex(handle)];
    }

    VoiceSlotState* VoicePool::GetSlotByIndex(uint32_t index) noexcept {
        return index < m_Slots.size() ? &m_Slots[index] : nullptr;
    }

    const VoiceSlotState* VoicePool::GetSlotByIndex(uint32_t index) const noexcept {
        return index < m_Slots.size() ? &m_Slots[index] : nullptr;
    }

    void VoicePool::Update(float dt, const glm::vec3& listenerPos) noexcept {
        const float safeDt = std::max(0.0f, dt);
        bool changed = false;
        for (auto& slot : m_Slots) {
            if (!slot.Active) continue;

            if (slot.Desc.Spatialized) {
                slot.Desc.DistanceToListener = glm::length(slot.Desc.Position - listenerPos);
                if (slot.Desc.Virtualize) {
                    if (!slot.Virtualized && slot.Desc.DistanceToListener > slot.Desc.MaxDistance * 1.05f) {
                        slot.Virtualized = true;
                        changed = true;
                    } else if (slot.Virtualized && slot.Desc.DistanceToListener <= slot.Desc.MaxDistance) {
                        slot.Virtualized = false;
                        changed = true;
                    }
                }
            }

            slot.PlayheadSeconds += safeDt * std::max(0.05f, slot.Pitch);
            if (slot.Desc.DurationSeconds > 0.0f && slot.PlayheadSeconds >= slot.Desc.DurationSeconds) {
                if (slot.Desc.Looping) {
                    slot.PlayheadSeconds = std::fmod(slot.PlayheadSeconds, slot.Desc.DurationSeconds);
                } else {
                    slot.Active = false;
                    slot.Virtualized = false;
                    slot.Generation = (slot.Generation + 1u == 0u) ? 1u : (slot.Generation + 1u);
                    changed = true;
                }
            }
        }
        if (changed) RecomputeCounts();
    }

    void VoicePool::RecomputeCounts() noexcept {
        uint32_t active = 0u;
        uint32_t virt = 0u;
        for (const auto& s : m_Slots) {
            if (s.Active) {
                ++active;
                if (s.Virtualized) ++virt;
            }
        }
        m_ActiveCount = active;
        m_VirtualizedCount = virt;
        m_PhysicalCount = active - virt;
    }

} // namespace Kite
