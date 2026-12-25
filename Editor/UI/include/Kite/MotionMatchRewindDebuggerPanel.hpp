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

#include <Kite/CompiledControllerProgram.hpp>
#include <cstdint>

namespace Kite {

    /// M64B-C1.1: Motion Matching Rewind Debugger UI panel (timeline scrub, Top-8 candidate table,
    /// Chooser DB badges, BlendStack weight bars, PlayRate meter & PoseHistory foot telemetry).
    class MotionMatchRewindDebuggerPanel {
    public:
        MotionMatchRewindDebuggerPanel() = default;

        void Render(AnimatorInstanceState* targetInstance, bool* pOpen = nullptr);
        void RenderEmbedded(AnimatorInstanceState* targetInstance);

        int32_t GetSelectedCandidateIndex() const noexcept { return m_LastSelectedCandidate; }
        int32_t GetCurrentScrubIndex() const noexcept { return m_LastScrubIndex; }
        void SetAutoFollowLive(bool follow) noexcept { m_AutoFollowLive = follow; }
        void SetSelectedCandidateIndex(int32_t idx) noexcept { m_LastSelectedCandidate = idx; }

    private:
        void RenderContents(AnimatorInstanceState* targetInstance);

        bool m_AutoFollowLive = true;
        bool m_ShowOnlySearchedFrames = false;
        int32_t m_LastSelectedCandidate = 0;
        int32_t m_LastScrubIndex = -1;
    };

} // namespace Kite
