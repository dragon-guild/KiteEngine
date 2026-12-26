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

namespace Kite {

    inline constexpr uint32_t kMaxMotionMatchBlendStackLayers = 8u;

    enum class BlendStackCurveMode : uint8_t {
        SmoothStep = 0,
        Quintic = 1
    };

    enum class MotionMatchBlendMode : uint8_t {
        CrossfadeStack = 0,
        DeadBlend = 1
    };

    /// Fixed-slot active clip layer inside MotionMatching BlendStack (ordered oldest -> newest).
    struct MotionMatchBlendLayer {
        bool Active = false;
        int32_t DbClipIndex = -1;
        int32_t ProgramClipIndex = -1;
        double Time = 0.0;
        float Speed = 1.0f;
        float BlendDuration = 0.0f;
        float BlendElapsed = 0.0f;
        float Weight = 0.0f;
        bool Loop = true;
        bool Mirrored = false;
        bool IsBlendSpace = false;
        int32_t DbBlendSpaceIndex = -1;
        float ParamX = 0.0f;
        float ParamY = 0.0f;
        uint32_t EntryFlags = 0u;
        uint32_t Generation = 0u;
    };

    /// Zero-allocation fixed-capacity BlendStack (4-8 concurrent crossfading clips)
    /// for smooth Motion Matching transitions with overflow eviction signaling.
    class MotionMatchBlendStack {
    public:
        using ClipDurationFn = float(*)(const void* userData, int32_t programClipIndex);

        MotionMatchBlendStack() = default;

        KITE_API void Reset() noexcept;
        KITE_API void Configure(uint32_t maxLayers, BlendStackCurveMode curveMode = BlendStackCurveMode::Quintic) noexcept;
        KITE_API void SetMaxProfileTimeScale(float maxScale) noexcept;
        float GetMaxProfileTimeScale() const noexcept { return m_MaxProfileTimeScale; }
        KITE_API void ComputeWeightsForTimeScale(float timeScale, float* outWeights, uint32_t maxCount) const noexcept;

        /// Pushes a new clip layer onto the top of the stack (newest).
        /// Returns true if an active layer had to be evicted due to capacity overflow.
        KITE_API bool PushLayer(int32_t dbClipIndex,
                                int32_t programClipIndex,
                                double startTime,
                                float blendSeconds,
                                bool loop,
                                bool mirrored,
                                uint32_t entryFlags,
                                bool& outOverflowed) noexcept;

        KITE_API bool PushBlendSpaceLayer(int32_t dbBlendSpaceIndex,
                                          float paramX,
                                          float paramY,
                                          double startTime,
                                          float blendSeconds,
                                          bool loop,
                                          bool mirrored,
                                          uint32_t entryFlags,
                                          bool& outOverflowed) noexcept;

        /// Advances all active layers, recomputes normalized weights from newest to oldest,
        /// and retires layers fully occluded behind a completed newer blend.
        KITE_API void Step(float dt,
                           float speedMultiplier,
                           const void* userData,
                           ClipDurationFn getClipDuration) noexcept;

        uint32_t GetActiveLayerCount() const noexcept { return m_ActiveCount; }
        uint32_t GetMaxActiveLayers() const noexcept { return m_MaxActiveLayers; }
        uint32_t GetOverflowCount() const noexcept { return m_OverflowCount; }
        BlendStackCurveMode GetCurveMode() const noexcept { return m_CurveMode; }
        bool IsEmpty() const noexcept { return m_ActiveCount == 0u; }

        /// Slot index 0 is the oldest active layer; GetActiveLayerCount() - 1 is the newest (top).
        const MotionMatchBlendLayer& GetLayer(uint32_t idx) const noexcept { return m_Layers[idx]; }
        const MotionMatchBlendLayer* GetTopLayer() const noexcept {
            return (m_ActiveCount > 0u) ? &m_Layers[m_ActiveCount - 1u] : nullptr;
        }
        MotionMatchBlendLayer* GetTopLayerMutable() noexcept {
            return (m_ActiveCount > 0u) ? &m_Layers[m_ActiveCount - 1u] : nullptr;
        }

    private:
        void RecomputeWeightsAndPrune() noexcept;
        float EvaluateCurve(float u) const noexcept;

        std::array<MotionMatchBlendLayer, kMaxMotionMatchBlendStackLayers> m_Layers{};
        uint32_t m_MaxActiveLayers = 6u;
        uint32_t m_ActiveCount = 0u;
        uint32_t m_OverflowCount = 0u;
        uint32_t m_NextGeneration = 1u;
        float m_MaxProfileTimeScale = 1.0f;
        BlendStackCurveMode m_CurveMode = BlendStackCurveMode::Quintic;
    };

} // namespace Kite
