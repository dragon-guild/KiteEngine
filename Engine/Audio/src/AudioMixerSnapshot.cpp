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

#include <Kite/AudioMixerSnapshot.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_set>

namespace Kite {
    namespace {

        bool EqNoCase(std::string_view a, std::string_view b) noexcept {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i) {
                if (std::tolower(static_cast<unsigned char>(a[i])) !=
                    std::tolower(static_cast<unsigned char>(b[i]))) {
                    return false;
                }
            }
            return true;
        }

        float LerpLogFreq(float aHz, float bHz, float t) noexcept {
            const float lo = std::clamp(aHz, 20.0f, 20000.0f);
            const float hi = std::clamp(bHz, 20.0f, 20000.0f);
            return std::exp(std::log(lo) + (std::log(hi) - std::log(lo)) * t);
        }

    } // namespace

    AudioMixerController::AudioMixerController() {
        RegisterDefaultSnapshots();
        m_SnapshotStack.push_back("Gameplay");
        // Default ducking: Voice ducks Music smoothly.
        m_DuckRules.push_back(SidechainDuckRule{ "Voice", "Music", 0.05f, 0.35f, 0.05f, 0.15f, 0.35f });
        m_DuckStates.resize(m_DuckRules.size());
    }

    void AudioMixerController::RegisterDefaultSnapshots() {
        m_Snapshots.clear();
        RegisterSnapshot(AudioMixerSnapshot{ "Gameplay", {} });
        RegisterSnapshot(AudioMixerSnapshot{ "Paused", {
            { "SFX", 0.2f, true, 1800.0f, false, 20.0f },
            { "Music", 0.5f, true, 3200.0f, false, 20.0f },
            { "Ambience", 0.25f, true, 1800.0f, false, 20.0f }
        } });
        RegisterSnapshot(AudioMixerSnapshot{ "Underwater", {
            { "SFX", 0.65f, true, 900.0f, false, 20.0f },
            { "Music", 0.75f, true, 750.0f, false, 20.0f },
            { "Voice", 0.55f, true, 1100.0f, false, 20.0f },
            { "Ambience", 0.85f, true, 650.0f, false, 20.0f }
        } });
        RegisterSnapshot(AudioMixerSnapshot{ "Cutscene", {
            { "SFX", 0.6f, false, 20000.0f, false, 20.0f },
            { "Music", 0.85f, false, 20000.0f, false, 20.0f },
            { "Voice", 1.15f, false, 20000.0f, false, 20.0f },
            { "Ambience", 0.45f, false, 20000.0f, false, 20.0f }
        } });
    }

    void AudioMixerController::RegisterSnapshot(AudioMixerSnapshot snapshot) {
        if (snapshot.Name.empty()) return;
        for (auto& s : m_Snapshots) {
            if (EqNoCase(s.Name, snapshot.Name)) {
                s = std::move(snapshot);
                return;
            }
        }
        m_Snapshots.push_back(std::move(snapshot));
    }

    const AudioMixerSnapshot* AudioMixerController::FindSnapshot(std::string_view name) const noexcept {
        for (const auto& s : m_Snapshots) {
            if (EqNoCase(s.Name, name)) return &s;
        }
        return nullptr;
    }

    void AudioMixerController::CaptureCurrentPoseFromSnapshot(const AudioMixerSnapshot* snap) {
        m_TargetPose.clear();
        if (!snap) return;
        for (const auto& t : snap->BusTargets) {
            m_TargetPose[t.BusName] = BusBlendPose{
                std::clamp(t.GainMultiplier, 0.0f, 4.0f),
                std::clamp(t.LpfCutoffHz, 80.0f, 20000.0f),
                std::clamp(t.HpfCutoffHz, 20.0f, 8000.0f),
                t.OverrideLpf,
                t.OverrideHpf
            };
        }
    }

    void AudioMixerController::BeginTransitionTo(const AudioMixerSnapshot& target, float fadeSeconds, const AudioBusGraph*) {
        m_FromPose = m_CurrentPose;
        CaptureCurrentPoseFromSnapshot(&target);
        m_FadeDuration = std::max(0.0f, fadeSeconds);
        m_FadeElapsed = 0.0f;
        m_Transitioning = (m_FadeDuration > 1e-4f);
        if (!m_Transitioning) {
            m_CurrentPose = m_TargetPose;
        }
    }

    bool AudioMixerController::PushSnapshot(std::string_view name, float fadeSeconds) {
        const AudioMixerSnapshot* snap = FindSnapshot(name);
        if (!snap) return false;
        m_SnapshotStack.push_back(snap->Name);
        BeginTransitionTo(*snap, fadeSeconds, nullptr);
        return true;
    }

    bool AudioMixerController::PopSnapshot(float fadeSeconds) {
        if (m_SnapshotStack.size() <= 1u) return false;
        m_SnapshotStack.pop_back();
        const AudioMixerSnapshot* snap = FindSnapshot(m_SnapshotStack.back());
        if (snap) {
            BeginTransitionTo(*snap, fadeSeconds, nullptr);
        }
        return true;
    }

    std::string AudioMixerController::GetActiveSnapshotName() const {
        return m_SnapshotStack.empty() ? std::string("Gameplay") : m_SnapshotStack.back();
    }

    float AudioMixerController::GetFadeProgress01() const noexcept {
        if (!m_Transitioning || m_FadeDuration <= 1e-4f) return 1.0f;
        return std::clamp(m_FadeElapsed / m_FadeDuration, 0.0f, 1.0f);
    }

    void AudioMixerController::AddSidechainRule(const SidechainDuckRule& rule) {
        m_DuckRules.push_back(rule);
        m_DuckStates.emplace_back();
    }

    void AudioMixerController::ClearSidechainRules() {
        m_DuckRules.clear();
        m_DuckStates.clear();
    }

    void AudioMixerController::Tick(float dt, AudioBusGraph& graph) {
        const float safeDt = std::max(0.0f, dt);

        // 1. Advance snapshot crossfade
        if (m_Transitioning) {
            m_FadeElapsed += safeDt;
            const float linT = std::clamp(m_FadeElapsed / std::max(1e-4f, m_FadeDuration), 0.0f, 1.0f);
            // Smoothstep for zipper-free perceptual crossfade
            const float t = linT * linT * (3.0f - 2.0f * linT);

            std::unordered_set<std::string> keys;
            for (const auto& [k, _] : m_FromPose) keys.insert(k);
            for (const auto& [k, _] : m_TargetPose) keys.insert(k);

            m_CurrentPose.clear();
            for (const auto& busName : keys) {
                const auto fromIt = m_FromPose.find(busName);
                const auto toIt = m_TargetPose.find(busName);
                const BusBlendPose from = (fromIt != m_FromPose.end()) ? fromIt->second : BusBlendPose{};
                const BusBlendPose to = (toIt != m_TargetPose.end()) ? toIt->second : BusBlendPose{};

                BusBlendPose cur{};
                cur.Gain = from.Gain + (to.Gain - from.Gain) * t;
                cur.LpfHz = LerpLogFreq(from.LpfHz, to.LpfHz, t);
                cur.HpfHz = LerpLogFreq(from.HpfHz, to.HpfHz, t);
                cur.OverrideLpf = from.OverrideLpf || to.OverrideLpf;
                cur.OverrideHpf = from.OverrideHpf || to.OverrideHpf;
                m_CurrentPose[busName] = cur;
            }

            if (linT >= 1.0f) {
                m_Transitioning = false;
                m_CurrentPose = m_TargetPose;
            }
        }

        // Apply snapshot pose onto bus graph (resetting unmentioned buses smoothly back to neutral).
        for (uint32_t i = 0; i < graph.GetBusCount(); ++i) {
            auto* bus = graph.GetBus(static_cast<int32_t>(i));
            if (!bus) continue;
            const auto it = m_CurrentPose.find(bus->Name);
            if (it != m_CurrentPose.end()) {
                bus->SnapshotGainMultiplier = it->second.Gain;
                bus->SnapshotOverrideLpf = it->second.OverrideLpf;
                bus->SnapshotLpfCutoffHz = it->second.LpfHz;
                bus->SnapshotOverrideHpf = it->second.OverrideHpf;
                bus->SnapshotHpfCutoffHz = it->second.HpfHz;
            } else {
                bus->SnapshotGainMultiplier = 1.0f;
                bus->SnapshotOverrideLpf = false;
                bus->SnapshotLpfCutoffHz = 20000.0f;
                bus->SnapshotOverrideHpf = false;
                bus->SnapshotHpfCutoffHz = 20.0f;
            }
            bus->DuckGain = 1.0f;
        }

        // 2. Sidechain envelope-follower ducking
        if (m_DuckStates.size() != m_DuckRules.size()) {
            m_DuckStates.resize(m_DuckRules.size());
        }
        for (size_t i = 0; i < m_DuckRules.size(); ++i) {
            const auto& rule = m_DuckRules[i];
            auto& st = m_DuckStates[i];
            const auto* trigBus = graph.GetBus(rule.TriggerBus);
            auto* targetBus = graph.GetBus(rule.TargetBus);
            if (!trigBus || !targetBus) continue;

            const float trigLevel = std::max(trigBus->PeakMeterLinear, trigBus->ActivityLevel);
            const bool active = trigLevel >= rule.ThresholdLinear;
            if (active) {
                st.HoldTimer = std::max(0.0f, rule.HoldSeconds);
            } else {
                st.HoldTimer = std::max(0.0f, st.HoldTimer - safeDt);
            }

            const float desiredGain = (active || st.HoldTimer > 0.0f)
                ? std::clamp(rule.DuckGain, 0.0f, 1.0f)
                : 1.0f;
            const float tau = (desiredGain < st.CurrentGain)
                ? std::max(1e-3f, rule.AttackSeconds)
                : std::max(1e-3f, rule.ReleaseSeconds);
            const float alpha = (safeDt > 0.0f) ? (1.0f - std::exp(-3.0f * safeDt / tau)) : 1.0f;
            st.CurrentGain = st.CurrentGain + (desiredGain - st.CurrentGain) * alpha;
            targetBus->DuckGain = std::min(targetBus->DuckGain, st.CurrentGain);
        }

        graph.RecomputeAndSync(safeDt);
    }

} // namespace Kite
