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

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Kite {

    struct SoundCueEvalContext {
        uint64_t Seed = 0ull; // 0 = use evaluator internal rolling PRNG
        std::unordered_map<std::string, std::string> SwitchParams;
        float Distance = 0.0f;
        float VolumeScale = 1.0f;
        float PitchScale = 1.0f;
    };

    struct SoundCuePlayLayer {
        std::string ClipPath;
        bool Streaming = false;
        bool Looping = false;
        float Gain = 1.0f;
        float Pitch = 1.0f;
        float LpfCutoffHz = 20000.0f;
    };

    struct SoundCueEvalResult {
        std::vector<SoundCuePlayLayer> Layers;
        float AttenuationGain = 1.0f;
        float AttenuationLpfHz = 20000.0f;
        std::string Bus = "SFX";
        bool Spatialized = true;
        bool Virtualize = true;
        float NoiseRadius = 0.0f;
        float NoiseLoudness = 0.0f;
    };

    class SoundCueEvaluator {
    public:
        KITE_API SoundCueEvaluator() = default;
        KITE_API explicit SoundCueEvaluator(uint64_t seed);

        KITE_API void SetSeed(uint64_t seed) noexcept;
        KITE_API uint64_t GetSeed() const noexcept { return m_RngState; }
        KITE_API void ResetHistory();

        KITE_API bool Evaluate(const SoundCueAsset& cue,
                               const SoundCueEvalContext& context,
                               SoundCueEvalResult& outResult);

        KITE_API static float SampleAttenuationGain(const SoundCueAttenuation& atten, float distance) noexcept;
        KITE_API static float SampleAttenuationLpfHz(const SoundCueAttenuation& atten, float distance) noexcept;

    private:
        struct NodeHistory {
            int32_t LastRandomIndex = -1;
            uint32_t NextSequenceIndex = 0u;
        };

        uint64_t NextRandomU64(uint64_t& rng) noexcept;
        float NextRandomFloat01(uint64_t& rng) noexcept;

        void EvaluateNode(const SoundCueAsset& cue,
                          uint64_t cueHash,
                          uint32_t nodeId,
                          float accumGain,
                          float accumPitch,
                          const SoundCueEvalContext& context,
                          uint64_t& rng,
                          uint32_t depth,
                          SoundCueEvalResult& outResult);

        uint64_t m_RngState = 0x9E3779B97F4A7C15ull;
        std::unordered_map<uint64_t, NodeHistory> m_History;
    };

} // namespace Kite
