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

#include <Kite/AudioBusGraph.hpp>
#include <Kite/Export.hpp>

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Kite {

    struct BusSnapshotTarget {
        std::string BusName;
        float GainMultiplier = 1.0f;
        bool OverrideLpf = false;
        float LpfCutoffHz = 20000.0f;
        bool OverrideHpf = false;
        float HpfCutoffHz = 20.0f;
    };

    struct AudioMixerSnapshot {
        std::string Name;
        std::vector<BusSnapshotTarget> BusTargets;
    };

    struct SidechainDuckRule {
        std::string TriggerBus = "Voice";
        std::string TargetBus = "Music";
        float ThresholdLinear = 0.05f;
        float DuckGain = 0.35f;
        float AttackSeconds = 0.05f;
        float HoldSeconds = 0.15f;
        float ReleaseSeconds = 0.35f;
    };

    class AudioMixerController {
    public:
        KITE_API AudioMixerController();

        KITE_API void RegisterDefaultSnapshots();
        KITE_API void RegisterSnapshot(AudioMixerSnapshot snapshot);
        KITE_API const AudioMixerSnapshot* FindSnapshot(std::string_view name) const noexcept;
        const std::vector<AudioMixerSnapshot>& GetSnapshots() const noexcept { return m_Snapshots; }

        KITE_API bool PushSnapshot(std::string_view name, float fadeSeconds = 0.25f);
        KITE_API bool PopSnapshot(float fadeSeconds = 0.25f);
        KITE_API std::string GetActiveSnapshotName() const;
        KITE_API float GetFadeProgress01() const noexcept;

        KITE_API void AddSidechainRule(const SidechainDuckRule& rule);
        KITE_API void ClearSidechainRules();
        const std::vector<SidechainDuckRule>& GetSidechainRules() const noexcept { return m_DuckRules; }

        KITE_API void Tick(float dt, AudioBusGraph& graph);

    private:
        struct BusBlendPose {
            float Gain = 1.0f;
            float LpfHz = 20000.0f;
            float HpfHz = 20.0f;
            bool OverrideLpf = false;
            bool OverrideHpf = false;
        };

        struct DuckRuntimeState {
            float CurrentGain = 1.0f;
            float HoldTimer = 0.0f;
        };

        void BeginTransitionTo(const AudioMixerSnapshot& target, float fadeSeconds, const AudioBusGraph* graph);
        void CaptureCurrentPoseFromSnapshot(const AudioMixerSnapshot* snap);

        std::vector<AudioMixerSnapshot> m_Snapshots;
        std::vector<std::string> m_SnapshotStack;

        std::unordered_map<std::string, BusBlendPose> m_FromPose;
        std::unordered_map<std::string, BusBlendPose> m_TargetPose;
        std::unordered_map<std::string, BusBlendPose> m_CurrentPose;

        float m_FadeDuration = 0.0f;
        float m_FadeElapsed = 0.0f;
        bool m_Transitioning = false;

        std::vector<SidechainDuckRule> m_DuckRules;
        std::vector<DuckRuntimeState> m_DuckStates;
    };

} // namespace Kite
