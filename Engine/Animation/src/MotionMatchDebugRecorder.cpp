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

#include <Kite/MotionMatchDebugRecorder.hpp>
#include <algorithm>
#include <cstring>

namespace Kite {

    void MotionMatchDebugFrame::CopyName(char (&dst)[kMotionMatchDebugNameCap], std::string_view src) noexcept {
        const size_t n = std::min(src.size(), static_cast<size_t>(kMotionMatchDebugNameCap - 1u));
        if (n > 0u) {
            std::memcpy(dst, src.data(), n);
        }
        dst[n] = '\0';
    }

    void MotionMatchDebugRecorder::Record(const MotionMatchDebugFrame& frame) noexcept {
        m_Frames[m_WriteIdx] = frame;
        m_WriteIdx = (m_WriteIdx + 1u) % kMotionMatchDebugMaxFrames;
        if (m_Count < kMotionMatchDebugMaxFrames) {
            ++m_Count;
        }
    }

    void MotionMatchDebugRecorder::Clear() noexcept {
        m_WriteIdx = 0u;
        m_Count = 0u;
        SelectedCandidateIndex = 0;
        ScrubFrameIndex = -1;
        IsScrubPaused = false;
    }

    const MotionMatchDebugFrame* MotionMatchDebugRecorder::GetFrameByOffset(uint32_t indexFromOldest) const noexcept {
        if (m_Count == 0u || indexFromOldest >= m_Count) return nullptr;
        const uint32_t oldest = (m_WriteIdx + kMotionMatchDebugMaxFrames - m_Count) % kMotionMatchDebugMaxFrames;
        return &m_Frames[(oldest + indexFromOldest) % kMotionMatchDebugMaxFrames];
    }

    const MotionMatchDebugFrame* MotionMatchDebugRecorder::GetLatestFrame() const noexcept {
        if (m_Count == 0u) return nullptr;
        const uint32_t latest = (m_WriteIdx + kMotionMatchDebugMaxFrames - 1u) % kMotionMatchDebugMaxFrames;
        return &m_Frames[latest];
    }

    const MotionMatchDebugFrame* MotionMatchDebugRecorder::GetScrubbedOrLatestFrame() const noexcept {
        if (m_Count == 0u) return nullptr;
        if (ScrubFrameIndex >= 0 && static_cast<uint32_t>(ScrubFrameIndex) < m_Count) {
            return GetFrameByOffset(static_cast<uint32_t>(ScrubFrameIndex));
        }
        return GetLatestFrame();
    }

    int32_t MotionMatchDebugRecorder::FindPrevSwitchFrame(int32_t currentIndexFromOldest) const noexcept {
        if (m_Count == 0u) return -1;
        int32_t start = (currentIndexFromOldest >= 0 && static_cast<uint32_t>(currentIndexFromOldest) < m_Count)
            ? (currentIndexFromOldest - 1)
            : static_cast<int32_t>(m_Count) - 1;
        for (int32_t i = start; i >= 0; --i) {
            const auto* f = GetFrameByOffset(static_cast<uint32_t>(i));
            if (f && (f->Jumped || f->DatabaseChanged)) return i;
        }
        return -1;
    }

    int32_t MotionMatchDebugRecorder::FindNextSwitchFrame(int32_t currentIndexFromOldest) const noexcept {
        if (m_Count == 0u) return -1;
        int32_t start = (currentIndexFromOldest >= 0) ? (currentIndexFromOldest + 1) : 0;
        for (int32_t i = start; static_cast<uint32_t>(i) < m_Count; ++i) {
            const auto* f = GetFrameByOffset(static_cast<uint32_t>(i));
            if (f && (f->Jumped || f->DatabaseChanged)) return i;
        }
        return -1;
    }

} // namespace Kite
