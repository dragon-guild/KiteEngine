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

#include <Kite/AudioAcoustics.hpp>

#include <algorithm>
#include <cmath>

namespace Kite {

    float AudioAcoustics::ComputeReverbZoneWeight(const ReverbZoneSampleInput& zone) noexcept {
        const float fade = std::max(0.0f, zone.FadeDistance);
        float signedDistOut = 0.0f; // <= 0 means inside core, > 0 means in fade band / outside

        if (zone.IsSphere) {
            const float r = std::max(0.0f, zone.Radius);
            signedDistOut = glm::length(zone.LocalPoint) - r;
        } else {
            const glm::vec3 ext = glm::max(zone.HalfExtents, glm::vec3(0.0f));
            const glm::vec3 q = glm::abs(zone.LocalPoint) - ext;
            const glm::vec3 outside = glm::max(q, glm::vec3(0.0f));
            const float outDist = glm::length(outside);
            const float inDist = std::min(std::max(q.x, std::max(q.y, q.z)), 0.0f);
            signedDistOut = outDist + inDist;
        }

        if (signedDistOut <= 0.0f) return 1.0f;
        if (fade <= 1e-4f || signedDistOut >= fade) return 0.0f;

        const float t = 1.0f - (signedDistOut / fade);
        return t * t * (3.0f - 2.0f * t); // smoothstep
    }

    BlendedReverbState AudioAcoustics::BlendReverbZones(const std::vector<ReverbZoneSampleInput>& zones) {
        struct WeightedZone {
            const ReverbZoneSampleInput* Zone;
            float Weight;
        };
        std::vector<WeightedZone> active;
        active.reserve(zones.size());
        for (const auto& z : zones) {
            const float w = ComputeReverbZoneWeight(z);
            if (w > 1e-4f) {
                active.push_back({ &z, w });
            }
        }
        BlendedReverbState result{};
        if (active.empty()) return result;

        // Sort highest priority first.
        std::sort(active.begin(), active.end(), [](const WeightedZone& a, const WeightedZone& b) {
            if (a.Zone->Priority != b.Zone->Priority) return a.Zone->Priority > b.Zone->Priority;
            return a.Weight > b.Weight;
        });

        float remaining = 1.0f;
        float accumW = 0.0f;
        float wet = 0.0f;
        float decay = 0.0f;
        float damp = 0.0f;
        result.TargetBus = active.front().Zone->TargetBus.empty() ? std::string("SFX") : active.front().Zone->TargetBus;

        for (const auto& wz : active) {
            if (remaining <= 1e-4f) break;
            const float contrib = std::min(remaining, wz.Weight);
            wet += wz.Zone->WetMix * contrib;
            decay += wz.Zone->DecaySeconds * contrib;
            damp += wz.Zone->HfDamping * contrib;
            accumW += contrib;
            remaining -= contrib;
        }

        if (accumW > 1e-4f) {
            result.Active = true;
            result.Weight = std::clamp(accumW, 0.0f, 1.0f);
            result.WetMix = std::clamp(wet, 0.0f, 1.0f);
            result.DecaySeconds = std::clamp(decay / accumW, 0.1f, 10.0f);
            result.HfDamping = std::clamp(damp / accumW, 0.0f, 1.0f);
        }
        return result;
    }

    void AudioAcoustics::SmoothOcclusion(float occlusionAmount01,
                                         float occludedGain,
                                         float occludedLpfHz,
                                         float smoothingSpeed,
                                         float dt,
                                         float& ioCurrentGain,
                                         float& ioCurrentLpfHz) noexcept {
        const float occ = std::clamp(occlusionAmount01, 0.0f, 1.0f);
        const float targetGain = 1.0f + (std::clamp(occludedGain, 0.0f, 1.0f) - 1.0f) * occ;
        const float targetLpf = std::exp(std::log(20000.0f) +
            (std::log(std::clamp(occludedLpfHz, 80.0f, 20000.0f)) - std::log(20000.0f)) * occ);

        if (dt > 0.0f && smoothingSpeed > 0.0f) {
            const float alpha = 1.0f - std::exp(-smoothingSpeed * dt);
            ioCurrentGain = ioCurrentGain + (targetGain - ioCurrentGain) * alpha;
            const float curLog = std::log(std::clamp(ioCurrentLpfHz, 80.0f, 20000.0f));
            ioCurrentLpfHz = std::exp(curLog + (std::log(targetLpf) - curLog) * alpha);
        } else {
            ioCurrentGain = targetGain;
            ioCurrentLpfHz = targetLpf;
        }
        ioCurrentGain = std::clamp(ioCurrentGain, 0.0f, 1.0f);
        ioCurrentLpfHz = std::clamp(ioCurrentLpfHz, 80.0f, 20000.0f);
    }

    float AudioAcoustics::ComputeDopplerPitch(const glm::vec3& listenerPos,
                                              const glm::vec3& listenerVel,
                                              const glm::vec3& sourcePos,
                                              const glm::vec3& sourceVel,
                                              float dopplerFactor,
                                              float speedOfSound) noexcept {
        if (dopplerFactor <= 0.0f || speedOfSound <= 1.0f) return 1.0f;
        const glm::vec3 delta = sourcePos - listenerPos;
        const float dist = glm::length(delta);
        if (dist <= 1e-4f) return 1.0f;

        const glm::vec3 dirLtoS = delta / dist;
        // Positive vL = listener moving toward source; positive vS = source moving away from listener.
        const float vL = glm::dot(listenerVel, dirLtoS) * dopplerFactor;
        const float vS = glm::dot(sourceVel, dirLtoS) * dopplerFactor;

        const float num = std::max(speedOfSound * 0.25f, speedOfSound + vL);
        const float den = std::max(speedOfSound * 0.25f, speedOfSound + vS);
        return std::clamp(num / den, 0.5f, 2.0f);
    }

    bool AudioAcoustics::AdvanceVirtualPlayhead(float dt,
                                                float pitch,
                                                float durationSeconds,
                                                bool looping,
                                                float& ioPlayheadSeconds) noexcept {
        const float safeDt = std::max(0.0f, dt);
        const float safePitch = std::clamp(pitch, 0.05f, 5.0f);
        ioPlayheadSeconds = std::max(0.0f, ioPlayheadSeconds) + safeDt * safePitch;

        if (durationSeconds > 1e-4f && ioPlayheadSeconds >= durationSeconds) {
            if (looping) {
                ioPlayheadSeconds = std::fmod(ioPlayheadSeconds, durationSeconds);
                return true;
            }
            ioPlayheadSeconds = durationSeconds;
            return false;
        }
        return true;
    }

} // namespace Kite
