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
#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace Kite {

    struct ReverbZoneSampleInput {
        bool IsSphere = false;
        glm::vec3 LocalPoint{ 0.0f };
        glm::vec3 HalfExtents{ 10.0f, 5.0f, 10.0f };
        float Radius = 10.0f;
        float FadeDistance = 3.0f;
        int32_t Priority = 0;
        float WetMix = 0.35f;
        float DecaySeconds = 1.5f;
        float HfDamping = 0.5f;
        std::string TargetBus = "SFX";
    };

    struct BlendedReverbState {
        bool Active = false;
        float Weight = 0.0f;
        float WetMix = 0.0f;
        float DecaySeconds = 1.2f;
        float HfDamping = 0.5f;
        std::string TargetBus = "SFX";
    };

    class AudioAcoustics {
    public:
        // Returns [0..1] blend weight inside a box or sphere reverb volume with smooth edge fade.
        KITE_API static float ComputeReverbZoneWeight(const ReverbZoneSampleInput& zone) noexcept;

        // Blends reverb zones by priority and fade weight (higher priority dominates when fully inside).
        KITE_API static BlendedReverbState BlendReverbZones(const std::vector<ReverbZoneSampleInput>& zones);

        // Smooths occlusion gain linearly and LPF cutoff in log-frequency domain (zero zipper artifacts).
        KITE_API static void SmoothOcclusion(float occlusionAmount01,
                                             float occludedGain,
                                             float occludedLpfHz,
                                             float smoothingSpeed,
                                             float dt,
                                             float& ioCurrentGain,
                                             float& ioCurrentLpfHz) noexcept;

        // Velocity-based Doppler pitch multiplier safely clamped to [0.5, 2.0].
        KITE_API static float ComputeDopplerPitch(const glm::vec3& listenerPos,
                                                  const glm::vec3& listenerVel,
                                                  const glm::vec3& sourcePos,
                                                  const glm::vec3& sourceVel,
                                                  float dopplerFactor,
                                                  float speedOfSound = 343.0f) noexcept;

        // Advances a virtualized voice playhead. Returns false if a non-looping clip finished.
        KITE_API static bool AdvanceVirtualPlayhead(float dt,
                                                    float pitch,
                                                    float durationSeconds,
                                                    bool looping,
                                                    float& ioPlayheadSeconds) noexcept;
    };

} // namespace Kite
