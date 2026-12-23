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

#include <Kite/SyncGroupRuntime.hpp>
#include <algorithm>
#include <array>
#include <cmath>

namespace Kite {
namespace {

    double WrapPositiveTime(double value, double period) {
        if (period <= 1e-6 || !std::isfinite(value)) return 0.0;
        double r = std::fmod(value, period);
        if (r < 0.0) r += period;
        return r;
    }

    size_t GatherSortedMarkers(const AnimationClip& clip,
                               double dur,
                               std::array<const SyncMarkerDefinition*, SyncGroupRuntime::MaxStackMarkers>& outMarkers) {
        size_t count = 0;
        for (const auto& m : clip.GetSyncMarkers()) {
            if (m.Name.empty() || !std::isfinite(m.Time)) continue;
            if (count >= SyncGroupRuntime::MaxStackMarkers) break;
            outMarkers[count++] = &m;
        }
        std::stable_sort(outMarkers.begin(), outMarkers.begin() + static_cast<std::ptrdiff_t>(count),
            [dur](const SyncMarkerDefinition* a, const SyncMarkerDefinition* b) {
                const double ta = std::clamp(static_cast<double>(a->Time), 0.0, dur);
                const double tb = std::clamp(static_cast<double>(b->Time), 0.0, dur);
                return ta < tb;
            });
        return count;
    }

} // namespace

    SyncMarkerPosition SyncGroupRuntime::ExtractMarkerPosition(const AnimationClip& clip,
                                                               double timeSeconds,
                                                               bool loop) {
        SyncMarkerPosition pos;
        const double dur = std::max(0.0, static_cast<double>(clip.GetDuration()));
        if (dur <= 1e-6 || !std::isfinite(timeSeconds)) {
            return pos;
        }

        const double localT = loop ? WrapPositiveTime(timeSeconds, dur) : std::clamp(timeSeconds, 0.0, dur);
        pos.NormalizedPhase = static_cast<float>(std::clamp(localT / dur, 0.0, 1.0));

        std::array<const SyncMarkerDefinition*, MaxStackMarkers> markers{};
        const size_t count = GatherSortedMarkers(clip, dur, markers);
        if (count == 0u) {
            return pos;
        }

        pos.HasMarkers = true;
        if (count == 1u) {
            pos.PrevMarkerName = markers[0]->Name;
            pos.NextMarkerName = markers[0]->Name;
            const double mTime = std::clamp(static_cast<double>(markers[0]->Time), 0.0, dur);
            const double offset = loop ? WrapPositiveTime(localT - mTime, dur) : std::clamp(localT - mTime, 0.0, dur);
            pos.FractionBetween = static_cast<float>(std::clamp(offset / dur, 0.0, 1.0));
            return pos;
        }

        if (loop) {
            const double firstT = std::clamp(static_cast<double>(markers[0]->Time), 0.0, dur);
            const double unwrappedT = (localT < firstT) ? (localT + dur) : localT;
            for (size_t i = 0; i < count; ++i) {
                const double t0 = std::clamp(static_cast<double>(markers[i]->Time), 0.0, dur);
                const double t1 = (i + 1u < count)
                    ? std::clamp(static_cast<double>(markers[i + 1u]->Time), 0.0, dur)
                    : (firstT + dur);
                if (unwrappedT >= t0 && (unwrappedT <= t1 || i + 1u == count)) {
                    const double span = std::max(1e-6, t1 - t0);
                    pos.PrevMarkerName = markers[i]->Name;
                    pos.NextMarkerName = markers[(i + 1u) % count]->Name;
                    pos.FractionBetween = static_cast<float>(std::clamp((unwrappedT - t0) / span, 0.0, 1.0));
                    return pos;
                }
            }
        } else {
            const double firstT = std::clamp(static_cast<double>(markers[0]->Time), 0.0, dur);
            const double lastT = std::clamp(static_cast<double>(markers[count - 1u]->Time), 0.0, dur);
            if (localT <= firstT) {
                pos.PrevMarkerName = markers[0]->Name;
                pos.NextMarkerName = markers[0]->Name;
                pos.FractionBetween = (firstT > 1e-6) ? static_cast<float>(std::clamp(localT / firstT, 0.0, 1.0)) : 0.0f;
                return pos;
            }
            if (localT >= lastT) {
                pos.PrevMarkerName = markers[count - 1u]->Name;
                pos.NextMarkerName = markers[count - 1u]->Name;
                const double tail = dur - lastT;
                pos.FractionBetween = (tail > 1e-6) ? static_cast<float>(std::clamp((localT - lastT) / tail, 0.0, 1.0)) : 0.0f;
                return pos;
            }
            for (size_t i = 0; i + 1u < count; ++i) {
                const double t0 = std::clamp(static_cast<double>(markers[i]->Time), 0.0, dur);
                const double t1 = std::clamp(static_cast<double>(markers[i + 1u]->Time), 0.0, dur);
                if (localT >= t0 && (localT <= t1 || i + 2u == count)) {
                    const double span = std::max(1e-6, t1 - t0);
                    pos.PrevMarkerName = markers[i]->Name;
                    pos.NextMarkerName = markers[i + 1u]->Name;
                    pos.FractionBetween = static_cast<float>(std::clamp((localT - t0) / span, 0.0, 1.0));
                    return pos;
                }
            }
        }
        return pos;
    }

    float SyncGroupRuntime::ResolveTimeForMarkerPosition(const AnimationClip& clip,
                                                         const SyncMarkerPosition& targetPos,
                                                         bool loop) {
        const double dur = std::max(0.0, static_cast<double>(clip.GetDuration()));
        if (dur <= 1e-6) {
            return 0.0f;
        }
        const double fallbackTime = static_cast<double>(std::clamp(targetPos.NormalizedPhase, 0.0f, 1.0f)) * dur;
        if (!targetPos.HasMarkers || targetPos.PrevMarkerName.empty()) {
            return static_cast<float>(loop ? WrapPositiveTime(fallbackTime, dur) : fallbackTime);
        }

        std::array<const SyncMarkerDefinition*, MaxStackMarkers> markers{};
        const size_t count = GatherSortedMarkers(clip, dur, markers);
        if (count == 0u) {
            return static_cast<float>(loop ? WrapPositiveTime(fallbackTime, dur) : fallbackTime);
        }

        const double frac = static_cast<double>(std::clamp(targetPos.FractionBetween, 0.0f, 1.0f));

        // 1. Exact ordered pair match (PrevMarkerName -> NextMarkerName).
        if (!targetPos.NextMarkerName.empty() && count >= 2u) {
            for (size_t i = 0; i < count; ++i) {
                const size_t nextIdx = (i + 1u) % count;
                if (!loop && nextIdx == 0u) continue;
                if (markers[i]->Name == targetPos.PrevMarkerName &&
                    markers[nextIdx]->Name == targetPos.NextMarkerName) {
                    const double t0 = std::clamp(static_cast<double>(markers[i]->Time), 0.0, dur);
                    double t1 = std::clamp(static_cast<double>(markers[nextIdx]->Time), 0.0, dur);
                    if (t1 < t0 || nextIdx == 0u) {
                        t1 += dur;
                    }
                    const double tResolved = t0 + frac * std::max(0.0, t1 - t0);
                    return static_cast<float>(loop ? WrapPositiveTime(tResolved, dur) : std::clamp(tResolved, 0.0, dur));
                }
            }
        }

        // 2. Same-name single marker match.
        for (size_t i = 0; i < count; ++i) {
            if (markers[i]->Name == targetPos.PrevMarkerName) {
                const double t0 = std::clamp(static_cast<double>(markers[i]->Time), 0.0, dur);
                const double tNext = (count > 1u && (loop || i + 1u < count))
                    ? (std::clamp(static_cast<double>(markers[(i + 1u) % count]->Time), 0.0, dur) +
                       ((i + 1u == count) ? dur : 0.0))
                    : (t0 + dur);
                const double tResolved = t0 + frac * std::max(0.0, tNext - t0);
                return static_cast<float>(loop ? WrapPositiveTime(tResolved, dur) : std::clamp(tResolved, 0.0, dur));
            }
        }

        // 3. Fallback when follower clip does not contain matching marker names.
        return static_cast<float>(loop ? WrapPositiveTime(fallbackTime, dur) : fallbackTime);
    }

    size_t SyncGroupRuntime::SelectLeaderIndex(std::span<const SyncGroupSampleInput> inputs) {
        size_t bestIdx = 0u;
        int bestTier = -1; // Follower=0, Auto=1, Leader=2
        float bestWeight = -1.0f;

        for (size_t i = 0; i < inputs.size(); ++i) {
            if (!inputs[i].Clip) continue;
            const float w = std::max(0.0f, inputs[i].Weight);
            if (w <= 1e-5f) continue;

            int tier = 1;
            if (inputs[i].Role == SyncGroupRole::Leader) tier = 2;
            else if (inputs[i].Role == SyncGroupRole::Follower) tier = 0;

            if (tier > bestTier || (tier == bestTier && w > bestWeight)) {
                bestTier = tier;
                bestWeight = w;
                bestIdx = i;
            }
        }
        return bestIdx;
    }

    void SyncGroupRuntime::ComputeAlignedSampleTimes(std::span<const SyncGroupSampleInput> inputs,
                                                     double phaseOrTime,
                                                     bool inputIsPhase,
                                                     bool loop,
                                                     std::span<float> outTimes,
                                                     float& outBlendedDuration,
                                                     size_t* outLeaderIndex,
                                                     SyncMarkerPosition* outLeaderPos) {
        outBlendedDuration = 1.0f;
        const size_t n = std::min(inputs.size(), outTimes.size());
        if (n == 0u) {
            if (outLeaderIndex) *outLeaderIndex = 0u;
            if (outLeaderPos) *outLeaderPos = SyncMarkerPosition{};
            return;
        }

        double durAcc = 0.0;
        double weightSum = 0.0;
        for (size_t i = 0; i < n; ++i) {
            outTimes[i] = 0.0f;
            if (!inputs[i].Clip) continue;
            const float w = std::max(0.0f, inputs[i].Weight);
            const float dur = std::max(0.0f, inputs[i].Clip->GetDuration());
            durAcc += static_cast<double>(w) * static_cast<double>(dur);
            weightSum += static_cast<double>(w);
        }
        outBlendedDuration = (weightSum > 1e-6) ? static_cast<float>(durAcc / weightSum) : 1.0f;
        if (outBlendedDuration <= 1e-6f) outBlendedDuration = 1.0f;

        const size_t leaderIdx = SelectLeaderIndex(inputs.subspan(0, n));
        if (outLeaderIndex) *outLeaderIndex = leaderIdx;

        const AnimationClip* leaderClip = inputs[leaderIdx].Clip;
        if (!leaderClip) {
            if (outLeaderPos) *outLeaderPos = SyncMarkerPosition{};
            return;
        }

        const double leaderDur = std::max(0.0, static_cast<double>(leaderClip->GetDuration()));
        double leaderTime = 0.0;
        if (inputIsPhase) {
            const double p = loop ? WrapPositiveTime(phaseOrTime, 1.0) : std::clamp(phaseOrTime, 0.0, 1.0);
            leaderTime = p * leaderDur;
        } else {
            leaderTime = loop ? WrapPositiveTime(phaseOrTime, leaderDur) : std::clamp(phaseOrTime, 0.0, leaderDur);
        }

        const SyncMarkerPosition leaderPos = ExtractMarkerPosition(*leaderClip, leaderTime, loop);
        if (outLeaderPos) *outLeaderPos = leaderPos;

        for (size_t i = 0; i < n; ++i) {
            if (!inputs[i].Clip) continue;
            if (i == leaderIdx) {
                outTimes[i] = static_cast<float>(leaderTime);
            } else {
                outTimes[i] = ResolveTimeForMarkerPosition(*inputs[i].Clip, leaderPos, loop);
            }
        }
    }

} // namespace Kite
