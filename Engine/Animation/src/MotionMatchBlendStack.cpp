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

#include <Kite/MotionMatchBlendStack.hpp>
#include <algorithm>
#include <cmath>

namespace Kite {

    void MotionMatchBlendStack::Reset() noexcept {
        m_Layers.fill(MotionMatchBlendLayer{});
        m_ActiveCount = 0u;
        m_OverflowCount = 0u;
        m_NextGeneration = 1u;
    }

    void MotionMatchBlendStack::SetMaxProfileTimeScale(float maxScale) noexcept {
        m_MaxProfileTimeScale = (std::isfinite(maxScale) && maxScale > 1.0f)
            ? std::clamp(maxScale, 1.0f, 3.0f)
            : 1.0f;
        RecomputeWeightsAndPrune();
    }

    void MotionMatchBlendStack::ComputeWeightsForTimeScale(float timeScale, float* outWeights, uint32_t maxCount) const noexcept {
        if (!outWeights || maxCount == 0u) return;
        const uint32_t count = std::min(m_ActiveCount, maxCount);
        for (uint32_t i = 0u; i < maxCount; ++i) {
            outWeights[i] = 0.0f;
        }
        if (count == 0u) return;
        const float scale = (std::isfinite(timeScale) && timeScale > 0.0f)
            ? std::clamp(timeScale, 0.15f, 3.0f)
            : 1.0f;
        float remaining = 1.0f;
        for (int32_t i = static_cast<int32_t>(count) - 1; i >= 0; --i) {
            if (i == 0) {
                outWeights[0] = remaining;
                remaining = 0.0f;
            } else {
                const auto& layer = m_Layers[static_cast<size_t>(i)];
                const float effDur = layer.BlendDuration * scale;
                const float alpha = (effDur > 1e-5f)
                    ? EvaluateCurve(layer.BlendElapsed / effDur)
                    : 1.0f;
                const float effW = remaining * alpha;
                outWeights[static_cast<size_t>(i)] = effW;
                remaining = std::max(0.0f, remaining - effW);
            }
        }
        float sum = 0.0f;
        for (uint32_t i = 0u; i < count; ++i) sum += outWeights[i];
        if (sum > 1e-6f) {
            const float inv = 1.0f / sum;
            for (uint32_t i = 0u; i < count; ++i) outWeights[i] *= inv;
        } else {
            outWeights[count - 1u] = 1.0f;
        }
    }

    void MotionMatchBlendStack::Configure(uint32_t maxLayers, BlendStackCurveMode curveMode) noexcept {
        m_MaxActiveLayers = std::clamp(maxLayers, 4u, kMaxMotionMatchBlendStackLayers);
        m_CurveMode = curveMode;
        while (m_ActiveCount > m_MaxActiveLayers) {
            for (uint32_t i = 0u; i + 1u < m_ActiveCount; ++i) {
                m_Layers[i] = m_Layers[i + 1u];
            }
            m_Layers[m_ActiveCount - 1u] = MotionMatchBlendLayer{};
            --m_ActiveCount;
        }
        RecomputeWeightsAndPrune();
    }

    float MotionMatchBlendStack::EvaluateCurve(float u) const noexcept {
        const float x = std::clamp(u, 0.0f, 1.0f);
        if (m_CurveMode == BlendStackCurveMode::SmoothStep) {
            return x * x * (3.0f - 2.0f * x);
        }
        // C2 quintic Hermite curve.
        return x * x * x * (x * (x * 6.0f - 15.0f) + 10.0f);
    }

    bool MotionMatchBlendStack::PushLayer(int32_t dbClipIndex,
                                          int32_t programClipIndex,
                                          double startTime,
                                          float blendSeconds,
                                          bool loop,
                                          bool mirrored,
                                          uint32_t entryFlags,
                                          bool& outOverflowed) noexcept {
        outOverflowed = false;
        const bool wasEmpty = (m_ActiveCount == 0u);
        if (m_ActiveCount >= m_MaxActiveLayers) {
            // Evict the oldest (or lowest-weight non-top) layer to make room.
            uint32_t evictIdx = 0u;
            float lowestWeight = m_Layers[0].Weight;
            for (uint32_t i = 1u; i + 1u < m_ActiveCount; ++i) {
                if (m_Layers[i].Weight < lowestWeight) {
                    lowestWeight = m_Layers[i].Weight;
                    evictIdx = i;
                }
            }
            for (uint32_t i = evictIdx; i + 1u < m_ActiveCount; ++i) {
                m_Layers[i] = m_Layers[i + 1u];
            }
            m_Layers[m_ActiveCount - 1u] = MotionMatchBlendLayer{};
            --m_ActiveCount;
            ++m_OverflowCount;
            outOverflowed = true;
        }

        MotionMatchBlendLayer layer;
        layer.Active = true;
        layer.DbClipIndex = dbClipIndex;
        layer.ProgramClipIndex = programClipIndex;
        layer.Time = std::max(0.0, startTime);
        layer.Speed = 1.0f;
        layer.BlendDuration = wasEmpty ? 0.0f : std::max(0.0f, blendSeconds);
        layer.BlendElapsed = 0.0f;
        layer.Weight = wasEmpty ? 1.0f : 0.0f;
        layer.Loop = loop;
        layer.Mirrored = mirrored;
        layer.EntryFlags = entryFlags;
        layer.Generation = m_NextGeneration++;

        m_Layers[m_ActiveCount++] = layer;
        RecomputeWeightsAndPrune();
        return outOverflowed;
    }

    bool MotionMatchBlendStack::PushBlendSpaceLayer(int32_t dbBlendSpaceIndex,
                                                    float paramX,
                                                    float paramY,
                                                    double startTime,
                                                    float blendSeconds,
                                                    bool loop,
                                                    bool mirrored,
                                                    uint32_t entryFlags,
                                                    bool& outOverflowed) noexcept {
        const bool ov = PushLayer(dbBlendSpaceIndex, -1, startTime, blendSeconds,
                                  loop, mirrored, entryFlags, outOverflowed);
        if (auto* top = GetTopLayerMutable()) {
            top->IsBlendSpace = true;
            top->DbBlendSpaceIndex = dbBlendSpaceIndex;
            top->ParamX = paramX;
            top->ParamY = paramY;
        }
        return ov;
    }

    void MotionMatchBlendStack::Step(float dt,
                                     float speedMultiplier,
                                     const void* userData,
                                     ClipDurationFn getClipDuration) noexcept {
        if (m_ActiveCount == 0u) return;
        const float safeDt = (std::isfinite(dt) && dt > 0.0f) ? dt : 0.0f;
        const float safeSpeed = (std::isfinite(speedMultiplier) && speedMultiplier >= 0.0f) ? speedMultiplier : 0.0f;

        for (uint32_t i = 0u; i < m_ActiveCount; ++i) {
            auto& layer = m_Layers[i];
            if (!layer.Active) continue;
            layer.Time += static_cast<double>(safeDt) * static_cast<double>(safeSpeed * layer.Speed);
            if (getClipDuration && layer.ProgramClipIndex >= 0) {
                const float dur = getClipDuration(userData, layer.ProgramClipIndex);
                if (dur > 1e-4f) {
                    if (layer.Loop) {
                        layer.Time = std::fmod(layer.Time, static_cast<double>(dur));
                        if (layer.Time < 0.0) layer.Time += static_cast<double>(dur);
                    } else {
                        layer.Time = std::clamp(layer.Time, 0.0, static_cast<double>(dur));
                    }
                }
            }
            const float maxElapsed = layer.BlendDuration * m_MaxProfileTimeScale;
            if (layer.BlendDuration > 1e-5f && layer.BlendElapsed < maxElapsed) {
                layer.BlendElapsed = std::min(maxElapsed, layer.BlendElapsed + safeDt);
            } else if (layer.BlendDuration <= 1e-5f) {
                layer.BlendElapsed = 0.0f;
            }
        }
        RecomputeWeightsAndPrune();
    }

    void MotionMatchBlendStack::RecomputeWeightsAndPrune() noexcept {
        if (m_ActiveCount == 0u) return;

        // Walk newest -> oldest: each layer claims alpha = Curve(elapsed / dur) of the remaining weight.
        float remaining = 1.0f;
        int32_t cutoffIndex = -1;
        for (int32_t i = static_cast<int32_t>(m_ActiveCount) - 1; i >= 0; --i) {
            auto& layer = m_Layers[static_cast<size_t>(i)];
            if (i == 0) {
                layer.Weight = remaining;
                remaining = 0.0f;
            } else {
                const float alpha = (layer.BlendDuration > 1e-5f)
                    ? EvaluateCurve(layer.BlendElapsed / layer.BlendDuration)
                    : 1.0f;
                const float effW = remaining * alpha;
                layer.Weight = effW;
                remaining = std::max(0.0f, remaining - effW);
                const float maxLayerDur = layer.BlendDuration * m_MaxProfileTimeScale;
                const bool profileFinished = (layer.BlendDuration <= 1e-5f) ||
                                             (layer.BlendElapsed >= maxLayerDur - 1e-5f);
                if (profileFinished && (alpha >= 1.0f - 1e-5f || remaining < 1e-4f)) {
                    cutoffIndex = i;
                    layer.Weight += remaining;
                    remaining = 0.0f;
                    break;
                }
            }
        }

        if (cutoffIndex > 0) {
            const uint32_t keepCount = m_ActiveCount - static_cast<uint32_t>(cutoffIndex);
            for (uint32_t i = 0u; i < keepCount; ++i) {
                m_Layers[i] = m_Layers[static_cast<uint32_t>(cutoffIndex) + i];
            }
            for (uint32_t i = keepCount; i < m_ActiveCount; ++i) {
                m_Layers[i] = MotionMatchBlendLayer{};
            }
            m_ActiveCount = keepCount;
        }

        // Normalize strictly to 1.0 across retained active layers.
        float sum = 0.0f;
        for (uint32_t i = 0u; i < m_ActiveCount; ++i) {
            sum += m_Layers[i].Weight;
        }
        if (sum > 1e-6f) {
            const float inv = 1.0f / sum;
            for (uint32_t i = 0u; i < m_ActiveCount; ++i) {
                m_Layers[i].Weight *= inv;
            }
        } else if (m_ActiveCount > 0u) {
            m_Layers[m_ActiveCount - 1u].Weight = 1.0f;
        }
    }

} // namespace Kite
