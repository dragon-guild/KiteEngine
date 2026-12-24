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
#include <array>
#include <cstdint>
#include <string_view>

namespace Kite {

    inline constexpr uint16_t kMotionMatchRepFlagMirrored     = 1u << 0;
    inline constexpr uint16_t kMotionMatchRepFlagLoop         = 1u << 1;
    inline constexpr uint16_t kMotionMatchRepFlagIsBlendSpace = 1u << 2;
    inline constexpr uint16_t kMotionMatchRepFlagValid        = 1u << 3;
    inline constexpr uint16_t kMotionMatchRepNoClip           = 0xFFFFu;

    /// Compact 12-byte replicated Motion Matching state for M63 network synchronization.
    /// Replicating (database, clip, quantizedTime, blendDuration, flags, seq) eliminates
    /// redundant PoseSearchDatabase::Query() calls on simulated proxies (< 120 B/s at 10 Hz).
    struct alignas(4) ReplicatedMotionMatchState {
        uint16_t DatabaseHash16 = 0u;
        uint16_t ClipIndex = kMotionMatchRepNoClip;
        uint16_t QuantizedTimeMs = 0u;
        uint16_t BlendDurationMs = 200u;
        uint16_t Flags = 0u;
        uint16_t Sequence = 0u;

        bool IsValid() const noexcept {
            return (Flags & kMotionMatchRepFlagValid) != 0u && ClipIndex != kMotionMatchRepNoClip;
        }
        bool IsMirrored() const noexcept { return (Flags & kMotionMatchRepFlagMirrored) != 0u; }
        bool IsLoop() const noexcept { return (Flags & kMotionMatchRepFlagLoop) != 0u; }
        bool IsBlendSpace() const noexcept { return (Flags & kMotionMatchRepFlagIsBlendSpace) != 0u; }
    };

    static_assert(sizeof(ReplicatedMotionMatchState) == 12u, "ReplicatedMotionMatchState must be exactly 12 bytes");

    KITE_API uint16_t HashPoseSearchDatabaseName16(std::string_view dbName) noexcept;

    /// Wrapping uint16 half-space sequence comparison (returns true if incoming is strictly newer than last).
    KITE_API bool IsMotionMatchSequenceNewer(uint16_t incoming, uint16_t last) noexcept;

    KITE_API ReplicatedMotionMatchState PackReplicatedMotionMatchState(
        std::string_view dbName,
        int32_t clipIndex,
        float timeSeconds,
        float blendDurationSeconds,
        bool mirrored,
        bool loop,
        bool isBlendSpace,
        uint16_t sequence) noexcept;

    KITE_API std::array<uint32_t, 3> PackMotionMatchStateToWords(const ReplicatedMotionMatchState& state) noexcept;
    KITE_API ReplicatedMotionMatchState UnpackMotionMatchStateFromWords(const std::array<uint32_t, 3>& words) noexcept;

} // namespace Kite
