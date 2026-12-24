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

#include <Kite/MotionMatchReplication.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace Kite {

    uint16_t HashPoseSearchDatabaseName16(std::string_view dbName) noexcept {
        if (dbName.empty()) return 0u;
        uint32_t h = 2166136261u;
        for (char c : dbName) {
            h ^= static_cast<uint8_t>(c);
            h *= 16777619u;
        }
        return static_cast<uint16_t>((h ^ (h >> 16)) & 0xFFFFu);
    }

    bool IsMotionMatchSequenceNewer(uint16_t incoming, uint16_t last) noexcept {
        return static_cast<int16_t>(incoming - last) > 0;
    }

    ReplicatedMotionMatchState PackReplicatedMotionMatchState(
        std::string_view dbName,
        int32_t clipIndex,
        float timeSeconds,
        float blendDurationSeconds,
        bool mirrored,
        bool loop,
        bool isBlendSpace,
        uint16_t sequence) noexcept {
        ReplicatedMotionMatchState s{};
        s.DatabaseHash16 = HashPoseSearchDatabaseName16(dbName);
        s.Sequence = sequence;
        if (clipIndex >= 0 && clipIndex < static_cast<int32_t>(kMotionMatchRepNoClip)) {
            s.ClipIndex = static_cast<uint16_t>(clipIndex);
            s.Flags |= kMotionMatchRepFlagValid;
        } else {
            s.ClipIndex = kMotionMatchRepNoClip;
        }
        const float safeTime = std::isfinite(timeSeconds) ? std::max(0.0f, timeSeconds) : 0.0f;
        const float clampedTimeMs = std::clamp(safeTime * 1000.0f, 0.0f, 65535.0f);
        s.QuantizedTimeMs = static_cast<uint16_t>(std::lround(clampedTimeMs));

        const float safeBlend = std::isfinite(blendDurationSeconds) ? std::max(0.0f, blendDurationSeconds) : 0.2f;
        const float clampedBlendMs = std::clamp(safeBlend * 1000.0f, 0.0f, 65535.0f);
        s.BlendDurationMs = static_cast<uint16_t>(std::lround(clampedBlendMs));

        if (mirrored)     s.Flags |= kMotionMatchRepFlagMirrored;
        if (loop)         s.Flags |= kMotionMatchRepFlagLoop;
        if (isBlendSpace) s.Flags |= kMotionMatchRepFlagIsBlendSpace;
        return s;
    }

    std::array<uint32_t, 3> PackMotionMatchStateToWords(const ReplicatedMotionMatchState& state) noexcept {
        std::array<uint32_t, 3> w{};
        std::memcpy(w.data(), &state, sizeof(state));
        return w;
    }

    ReplicatedMotionMatchState UnpackMotionMatchStateFromWords(const std::array<uint32_t, 3>& words) noexcept {
        ReplicatedMotionMatchState state{};
        std::memcpy(&state, words.data(), sizeof(state));
        return state;
    }

} // namespace Kite
