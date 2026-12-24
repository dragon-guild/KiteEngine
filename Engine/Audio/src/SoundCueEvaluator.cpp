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

#include <Kite/SoundCueEvaluator.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace Kite {
    namespace {

        uint64_t Fnv1a64(std::string_view sv) noexcept {
            uint64_t h = 14695981039346656037ull;
            for (unsigned char c : sv) {
                h ^= c;
                h *= 1099511628211ull;
            }
            return h;
        }

        uint64_t SplitMix64(uint64_t& x) noexcept {
            uint64_t z = (x += 0x9E3779B97F4A7C15ull);
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            return z ^ (z >> 31);
        }

        bool EqualsIgnoreCase(std::string_view a, std::string_view b) noexcept {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i) {
                if (std::tolower(static_cast<unsigned char>(a[i])) !=
                    std::tolower(static_cast<unsigned char>(b[i]))) {
                    return false;
                }
            }
            return true;
        }

        float SamplePiecewiseLinear(const std::vector<SoundCueCurvePoint>& pts, float t01, float fallback) noexcept {
            if (pts.empty()) return fallback;
            if (pts.size() == 1) return pts.front().Value;

            // Handle unsorted points cleanly without heap allocation in common sorted case.
            float bestLoDist = -1.0f;
            float bestLoVal = pts.front().Value;
            float bestHiDist = 2.0f;
            float bestHiVal = pts.back().Value;
            float minDist = pts.front().Distance01;
            float minVal = pts.front().Value;
            float maxDist = pts.front().Distance01;
            float maxVal = pts.front().Value;

            for (const auto& p : pts) {
                if (p.Distance01 < minDist) { minDist = p.Distance01; minVal = p.Value; }
                if (p.Distance01 > maxDist) { maxDist = p.Distance01; maxVal = p.Value; }
                if (p.Distance01 <= t01 && p.Distance01 >= bestLoDist) {
                    bestLoDist = p.Distance01;
                    bestLoVal = p.Value;
                }
                if (p.Distance01 >= t01 && p.Distance01 <= bestHiDist) {
                    bestHiDist = p.Distance01;
                    bestHiVal = p.Value;
                }
            }

            if (t01 <= minDist) return minVal;
            if (t01 >= maxDist) return maxVal;
            const float span = bestHiDist - bestLoDist;
            if (span <= 1e-6f) return bestLoVal;
            const float alpha = std::clamp((t01 - bestLoDist) / span, 0.0f, 1.0f);
            return bestLoVal + (bestHiVal - bestLoVal) * alpha;
        }

        constexpr uint32_t kMaxEvalDepth = 32u;

    } // namespace

    SoundCueEvaluator::SoundCueEvaluator(uint64_t seed) {
        SetSeed(seed);
    }

    void SoundCueEvaluator::SetSeed(uint64_t seed) noexcept {
        m_RngState = (seed == 0ull) ? 0x9E3779B97F4A7C15ull : seed;
    }

    void SoundCueEvaluator::ResetHistory() {
        m_History.clear();
    }

    uint64_t SoundCueEvaluator::NextRandomU64(uint64_t& rng) noexcept {
        return SplitMix64(rng);
    }

    float SoundCueEvaluator::NextRandomFloat01(uint64_t& rng) noexcept {
        constexpr double kInv = 1.0 / 9007199254740992.0; // 2^53
        return static_cast<float>(static_cast<double>(NextRandomU64(rng) >> 11) * kInv);
    }

    float SoundCueEvaluator::SampleAttenuationGain(const SoundCueAttenuation& atten, float distance) noexcept {
        const float d = std::max(0.0f, distance);
        const float inner = std::max(0.0f, atten.InnerRadius);
        const float outer = std::max(inner + 1e-4f, atten.MaxRadius);
        if (d <= inner) return 1.0f;
        if (d >= outer) return 0.0f;

        const float span = outer - inner;
        const float t = std::clamp((d - inner) / span, 0.0f, 1.0f);
        const float rolloff = std::max(0.05f, atten.Rolloff);

        switch (atten.Curve) {
            case AttenuationCurveKind::Linear:
                return std::clamp(1.0f - t, 0.0f, 1.0f);
            case AttenuationCurveKind::Logarithmic: {
                const float g = 1.0f - std::log1p(t * (std::exp(rolloff * 2.5f) - 1.0f)) / (rolloff * 2.5f);
                return std::clamp(g, 0.0f, 1.0f);
            }
            case AttenuationCurveKind::InverseSquare: {
                const float rel = d / std::max(inner, 0.05f);
                const float raw = 1.0f / (1.0f + rolloff * (rel * rel - 1.0f));
                const float edgeRel = outer / std::max(inner, 0.05f);
                const float edge = 1.0f / (1.0f + rolloff * (edgeRel * edgeRel - 1.0f));
                return std::clamp((raw - edge) / std::max(1e-5f, 1.0f - edge), 0.0f, 1.0f);
            }
            case AttenuationCurveKind::Custom:
                return std::clamp(SamplePiecewiseLinear(atten.GainPoints, t, 1.0f - t), 0.0f, 1.0f);
            default:
                return std::clamp(1.0f - t, 0.0f, 1.0f);
        }
    }

    float SoundCueEvaluator::SampleAttenuationLpfHz(const SoundCueAttenuation& atten, float distance) noexcept {
        if (atten.LpfPoints.empty()) return 20000.0f;
        const float d = std::max(0.0f, distance);
        const float inner = std::max(0.0f, atten.InnerRadius);
        const float outer = std::max(inner + 1e-4f, atten.MaxRadius);
        const float t = std::clamp((d - inner) / (outer - inner), 0.0f, 1.0f);
        return std::clamp(SamplePiecewiseLinear(atten.LpfPoints, t, 20000.0f), 80.0f, 20000.0f);
    }

    bool SoundCueEvaluator::Evaluate(const SoundCueAsset& cue,
                                     const SoundCueEvalContext& context,
                                     SoundCueEvalResult& outResult) {
        outResult = {};
        outResult.Bus = cue.Bus.empty() ? "SFX" : cue.Bus;
        outResult.Spatialized = cue.Spatialized;
        outResult.Virtualize = cue.Virtualize;
        outResult.NoiseRadius = cue.NoiseRadius;
        outResult.NoiseLoudness = cue.NoiseLoudness;
        outResult.AttenuationGain = cue.Spatialized
            ? SampleAttenuationGain(cue.Attenuation, context.Distance)
            : 1.0f;
        outResult.AttenuationLpfHz = cue.Spatialized
            ? SampleAttenuationLpfHz(cue.Attenuation, context.Distance)
            : 20000.0f;

        if (!cue.FindNode(cue.RootNodeId)) {
            return false;
        }

        uint64_t localRng = context.Seed;
        uint64_t& rng = (context.Seed != 0ull) ? localRng : m_RngState;
        const uint64_t cueHash = Fnv1a64(cue.Name) ^ (static_cast<uint64_t>(cue.Nodes.size()) * 0x9E3779B97F4A7C15ull);

        const float baseGain = std::max(0.0f, cue.Volume * context.VolumeScale);
        const float basePitch = std::clamp(cue.Pitch * context.PitchScale, 0.05f, 5.0f);
        EvaluateNode(cue, cueHash, cue.RootNodeId, baseGain, basePitch, context, rng, 0u, outResult);
        return !outResult.Layers.empty();
    }

    void SoundCueEvaluator::EvaluateNode(const SoundCueAsset& cue,
                                         uint64_t cueHash,
                                         uint32_t nodeId,
                                         float accumGain,
                                         float accumPitch,
                                         const SoundCueEvalContext& context,
                                         uint64_t& rng,
                                         uint32_t depth,
                                         SoundCueEvalResult& outResult) {
        if (depth >= kMaxEvalDepth) return;
        const SoundCueNode* node = cue.FindNode(nodeId);
        if (!node) return;

        const float nodeGain = accumGain * std::max(0.0f, node->Gain);
        const uint64_t histKey = cueHash ^ (static_cast<uint64_t>(nodeId) * 0xBF58476D1CE4E5B9ull);

        switch (node->Kind) {
            case SoundCueNodeKind::WavePlayer: {
                if (node->ClipPath.empty()) return;
                SoundCuePlayLayer layer{};
                layer.ClipPath = node->ClipPath;
                layer.Streaming = node->Streaming;
                layer.Looping = node->Looping;
                layer.Gain = nodeGain;
                layer.Pitch = std::clamp(accumPitch, 0.05f, 5.0f);
                layer.LpfCutoffHz = outResult.AttenuationLpfHz;
                outResult.Layers.push_back(std::move(layer));
                return;
            }
            case SoundCueNodeKind::Random: {
                if (node->Children.empty()) return;
                const size_t count = node->Children.size();
                auto& hist = m_History[histKey];

                // Compute total weight excluding last picked child when > 1 eligible children exist.
                float totalWeight = 0.0f;
                size_t eligibleCount = 0;
                for (size_t i = 0; i < count; ++i) {
                    const SoundCueNode* ch = cue.FindNode(node->Children[i]);
                    const float w = ch ? std::max(0.0f, ch->Weight) : 0.0f;
                    if (w > 0.0f && static_cast<int32_t>(i) != hist.LastRandomIndex) {
                        totalWeight += w;
                        ++eligibleCount;
                    }
                }

                const bool skipLast = (eligibleCount > 0 && count > 1);
                if (!skipLast) {
                    totalWeight = 0.0f;
                    for (size_t i = 0; i < count; ++i) {
                        const SoundCueNode* ch = cue.FindNode(node->Children[i]);
                        totalWeight += ch ? std::max(0.0f, ch->Weight) : 0.0f;
                    }
                }

                size_t chosen = 0;
                if (totalWeight <= 0.0f) {
                    chosen = static_cast<size_t>(NextRandomU64(rng) % count);
                    if (count > 1 && static_cast<int32_t>(chosen) == hist.LastRandomIndex) {
                        chosen = (chosen + 1) % count;
                    }
                } else {
                    const float pick = NextRandomFloat01(rng) * totalWeight;
                    float running = 0.0f;
                    for (size_t i = 0; i < count; ++i) {
                        if (skipLast && static_cast<int32_t>(i) == hist.LastRandomIndex) continue;
                        const SoundCueNode* ch = cue.FindNode(node->Children[i]);
                        const float w = ch ? std::max(0.0f, ch->Weight) : 0.0f;
                        if (w <= 0.0f) continue;
                        running += w;
                        chosen = i;
                        if (pick <= running) break;
                    }
                }

                hist.LastRandomIndex = static_cast<int32_t>(chosen);
                EvaluateNode(cue, cueHash, node->Children[chosen], nodeGain, accumPitch, context, rng, depth + 1u, outResult);
                return;
            }
            case SoundCueNodeKind::Sequence: {
                if (node->Children.empty()) return;
                auto& hist = m_History[histKey];
                const size_t idx = hist.NextSequenceIndex % node->Children.size();
                hist.NextSequenceIndex = static_cast<uint32_t>((idx + 1) % node->Children.size());
                EvaluateNode(cue, cueHash, node->Children[idx], nodeGain, accumPitch, context, rng, depth + 1u, outResult);
                return;
            }
            case SoundCueNodeKind::Mixer: {
                for (uint32_t cid : node->Children) {
                    EvaluateNode(cue, cueHash, cid, nodeGain, accumPitch, context, rng, depth + 1u, outResult);
                }
                return;
            }
            case SoundCueNodeKind::Switch: {
                uint32_t targetId = 0u;
                bool found = false;
                const auto paramIt = context.SwitchParams.find(node->SwitchParam);
                if (paramIt != context.SwitchParams.end()) {
                    const std::string_view val = paramIt->second;
                    for (const auto& br : node->SwitchBranches) {
                        if (EqualsIgnoreCase(br.CaseValue, val)) {
                            targetId = br.ChildNodeId;
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        for (uint32_t cid : node->Children) {
                            const SoundCueNode* ch = cue.FindNode(cid);
                            if (ch && (EqualsIgnoreCase(ch->SwitchCase, val) || EqualsIgnoreCase(ch->Name, val))) {
                                targetId = cid;
                                found = true;
                                break;
                            }
                        }
                    }
                }
                if (!found) {
                    for (const auto& br : node->SwitchBranches) {
                        if (EqualsIgnoreCase(br.CaseValue, "Default")) {
                            targetId = br.ChildNodeId;
                            found = true;
                            break;
                        }
                    }
                }
                if (!found && !node->Children.empty()) {
                    targetId = node->Children.front();
                    found = true;
                }
                if (found) {
                    EvaluateNode(cue, cueHash, targetId, nodeGain, accumPitch, context, rng, depth + 1u, outResult);
                }
                return;
            }
            case SoundCueNodeKind::Modulator: {
                const float pLo = std::min(node->PitchMin, node->PitchMax);
                const float pHi = std::max(node->PitchMin, node->PitchMax);
                const float vLo = std::min(node->VolumeMin, node->VolumeMax);
                const float vHi = std::max(node->VolumeMin, node->VolumeMax);
                const float pitchMul = (pHi > pLo) ? (pLo + (pHi - pLo) * NextRandomFloat01(rng)) : pLo;
                const float volMul = (vHi > vLo) ? (vLo + (vHi - vLo) * NextRandomFloat01(rng)) : vLo;
                const float modGain = nodeGain * std::max(0.0f, volMul);
                const float modPitch = std::clamp(accumPitch * std::max(0.05f, pitchMul), 0.05f, 5.0f);
                for (uint32_t cid : node->Children) {
                    EvaluateNode(cue, cueHash, cid, modGain, modPitch, context, rng, depth + 1u, outResult);
                }
                return;
            }
        }
    }

} // namespace Kite
