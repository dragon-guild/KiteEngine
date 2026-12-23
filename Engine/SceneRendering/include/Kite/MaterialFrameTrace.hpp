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
#include <Kite/Profiler.hpp>
#include <Kite/RenderDiagnostics.hpp>
#include <filesystem>
#include <map>
#include <vector>

#if KITE_ENABLE_PROFILER
namespace Kite {
    // Keep I/O and GPU draining outside the timed interval. A frame takes its GPU
    // samples from the profiler's original frame ID, never the most recent result.
    class MaterialFrameTrace {
    public:
        KITE_API MaterialFrameTrace(uint32_t count, uint32_t width, uint32_t height, bool vsync = false);
        KITE_API ~MaterialFrameTrace();
        MaterialFrameTrace(const MaterialFrameTrace&) = delete;
        MaterialFrameTrace& operator=(const MaterialFrameTrace&) = delete;
        KITE_API void Record(uint64_t id, const RenderFrameDiagnostics& render, double wallMs = 0);
        KITE_API bool Save(const std::filesystem::path& folder);
        // Called on the render owner. Secondary views must never overwrite the
        // main GPU timing attached to the same profiler frame.
        KITE_API static bool WantsPreview();
        static void RecordPreview(ProfilerGPUTimingFrame&& timing);
        bool Full() const { return m_Samples.size() == m_Count; }
    private:
        struct Sample {
            uint64_t Id, RenderId, Resident, Pending;
            uint32_t Waits;
            double WallMs;
            ProfilerFrameRecord Frame;
        };
        void Collect(size_t end);
        uint32_t m_Count, m_Width, m_Height;
        bool m_VSync, m_WasEnabled;
        uint64_t m_DroppedBefore;
        size_t m_Collected = 0;
        std::vector<Sample> m_Samples;
        std::map<uint64_t, std::vector<ProfilerGPUTimingFrame>> m_Previews;
    };
}
#endif
