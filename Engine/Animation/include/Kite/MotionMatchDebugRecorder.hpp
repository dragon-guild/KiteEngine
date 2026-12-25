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
#include <Kite/MotionMatchBlendStack.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <array>
#include <cstdint>
#include <string_view>

namespace Kite {

    inline constexpr uint32_t kMotionMatchDebugMaxFrames = 300u;
    inline constexpr uint32_t kMotionMatchDebugTopK = 8u;
    inline constexpr uint32_t kMotionMatchDebugNameCap = 64u;
    inline constexpr uint32_t kMotionMatchDebugMaxChooserDbs = 8u;

    /// Strictly fixed-size POD frame snapshot for Motion Matching Rewind Debugger (zero heap allocs).
    struct MotionMatchDebugFrame {
        uint64_t FrameIndex = 0u;
        float TimestampSec = 0.0f;
        char ActiveDatabaseName[kMotionMatchDebugNameCap]{};
        uint32_t ActiveClipIndex = 0u;
        float ActiveTime = 0.0f;
        float ActivePlayRate = 1.0f;
        bool Jumped = false;
        bool DatabaseChanged = false;
        bool BlockedByWindow = false;
        bool SearchedThisFrame = false;

        PoseSearchQuery Query{};
        uint32_t CandidateCount = 0u;
        std::array<PoseSearchTopKCandidate, kMotionMatchDebugTopK> Candidates{};
        char CandidateClipNames[kMotionMatchDebugTopK][kMotionMatchDebugNameCap]{};

        uint32_t MatchedChooserDbCount = 0u;
        char MatchedChooserDbNames[kMotionMatchDebugMaxChooserDbs][kMotionMatchDebugNameCap]{};
        float MatchedChooserDbBiases[kMotionMatchDebugMaxChooserDbs]{};

        uint32_t BlendLayerCount = 0u;
        std::array<MotionMatchBlendLayer, kMaxMotionMatchBlendStackLayers> BlendLayers{};

        glm::vec3 LeftFootPos{ 0.0f };
        glm::vec3 RightFootPos{ 0.0f };
        glm::vec3 LeftFootVel{ 0.0f };
        glm::vec3 RightFootVel{ 0.0f };

        static void CopyName(char (&dst)[kMotionMatchDebugNameCap], std::string_view src) noexcept;
    };

    /// Opt-in zero-allocation ring buffer (300 frames) powering the Rewind Debugger & 3D diff gizmos.
    class MotionMatchDebugRecorder {
    public:
        MotionMatchDebugRecorder() = default;

        KITE_API void Record(const MotionMatchDebugFrame& frame) noexcept;
        KITE_API void Clear() noexcept;

        uint32_t GetFrameCount() const noexcept { return m_Count; }
        uint32_t GetCapacity() const noexcept { return kMotionMatchDebugMaxFrames; }
        KITE_API const MotionMatchDebugFrame* GetFrameByOffset(uint32_t indexFromOldest) const noexcept;
        KITE_API const MotionMatchDebugFrame* GetLatestFrame() const noexcept;
        KITE_API const MotionMatchDebugFrame* GetScrubbedOrLatestFrame() const noexcept;

        KITE_API int32_t FindPrevSwitchFrame(int32_t currentIndexFromOldest) const noexcept;
        KITE_API int32_t FindNextSwitchFrame(int32_t currentIndexFromOldest) const noexcept;

        int32_t SelectedCandidateIndex = 0;
        int32_t ScrubFrameIndex = -1; // -1 = follow live latest frame
        bool IsScrubPaused = false;

    private:
        std::array<MotionMatchDebugFrame, kMotionMatchDebugMaxFrames> m_Frames{};
        uint32_t m_WriteIdx = 0u;
        uint32_t m_Count = 0u;
    };

} // namespace Kite
