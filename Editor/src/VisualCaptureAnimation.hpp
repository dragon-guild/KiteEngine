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

#include <Kite/Input.hpp>
#include <glm/glm.hpp>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class EditorLayer;

namespace Kite {

    struct AnimSampleFrame {
        uint32_t FrameIndex = 0u;
        std::string Mark;
        std::string ActiveDB;
        int32_t ClipIndex = -1;
        float ClipTime = 0.0f;
        float MatchCost = 0.0f;
        float PlayRate = 1.0f;
        uint32_t JumpCount = 0u;
        uint32_t SearchCount = 0u;
        uint32_t BlendLayers = 0u;
        uint32_t BlendOverflows = 0u;
        float PelvisDeltaM = 0.0f;
        float FootDeltaM = 0.0f;
        float LockedFootSlideM = 0.0f;
        glm::vec3 EntityPos{ 0.0f };
        uint32_t NanBoneCount = 0u;
    };

    /// Modular Animation & Motion Matching automation controller for Editor VisualCapture.
    /// Owns synthetic input override (RAII restored) and per-frame telemetry sampling.
    class AnimVisualCaptureController {
    public:
        AnimVisualCaptureController() = default;
        ~AnimVisualCaptureController();

        AnimVisualCaptureController(const AnimVisualCaptureController&) = delete;
        AnimVisualCaptureController& operator=(const AnimVisualCaptureController&) = delete;

        static bool IsRenderPhaseAnimCommand(std::string_view op) noexcept;

        bool TryExecuteImmediate(EditorLayer& editor,
                                 const std::string& op,
                                 const std::string& args,
                                 const std::filesystem::path& planDir,
                                 int& outWaitFrames);

        bool TryExecuteRenderPhase(EditorLayer& editor,
                                   const std::string& op,
                                   const std::string& args,
                                   const std::filesystem::path& outputBase,
                                   int& outWaitFrames);

        void OnFrameTick(EditorLayer& editor);

    private:
        void InstallSyntheticInput();
        void RestoreSyntheticInput();
        bool CaptureSampleFrame(EditorLayer& editor);
        bool WriteMetricsJson(const std::filesystem::path& outPath) const;

        bool m_InputOverrideActive = false;
        const InputContext* m_PreviousInputContext = nullptr;

        bool m_Sampling = false;
        std::string m_SampleTarget;
        std::string m_CurrentMark;
        bool m_HasPrevSample = false;
        glm::vec3 m_PrevPelvisPos{ 0.0f };
        glm::vec3 m_PrevFootLPos{ 0.0f };
        glm::vec3 m_PrevFootRPos{ 0.0f };
        int m_PelvisBoneIdx = -1;
        int m_FootLBoneIdx = -1;
        int m_FootRBoneIdx = -1;
        uint32_t m_LastNanBoneCount = 0u;
        float m_MaxPelvisDeltaM = 0.0f;
        float m_MaxFootDeltaM = 0.0f;
        float m_MaxLockedFootSlideM = 0.0f;
        float m_MinPlayRate = 1.0f;
        float m_MaxPlayRate = 1.0f;
        uint32_t m_LastRecorderFrames = 0u;
        uint32_t m_MaxJumpCount = 0u;
        uint32_t m_MaxSearchCount = 0u;
        uint32_t m_MaxBlendOverflows = 0u;
        std::unordered_set<std::string> m_ObservedDBs;
        std::vector<AnimSampleFrame> m_Frames;
    };

} // namespace Kite
