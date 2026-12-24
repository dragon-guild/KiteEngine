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

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct ma_engine;

namespace Kite {

    struct AudioBusDefaultConfig {
        std::string Name;
        std::string Parent = "Master";
        float Volume = 1.0f;
    };

    struct AudioBusDSPSettings {
        bool LpfEnabled = false;
        float LpfCutoffHz = 20000.0f;
        bool HpfEnabled = false;
        float HpfCutoffHz = 20.0f;
        bool DelayEnabled = false;
        float DelaySeconds = 0.15f;
        float DelayDecay = 0.35f;
        float DelayWetMix = 0.0f;
        float ReverbWetMix = 0.0f;
        float ReverbDecaySeconds = 1.2f;
        float ReverbHfDamping = 0.5f;
    };

    struct AudioBusState {
        std::string Name;
        int32_t ParentIndex = -1;
        float Volume = 1.0f;
        bool Muted = false;
        bool Solo = false;
        float DuckGain = 1.0f;
        float SnapshotGainMultiplier = 1.0f;
        float SnapshotLpfCutoffHz = 20000.0f;
        float SnapshotHpfCutoffHz = 20.0f;
        bool SnapshotOverrideLpf = false;
        bool SnapshotOverrideHpf = false;
        float EffectiveLocalGain = 1.0f;
        float EffectiveGain = 1.0f;
        float EffectiveLpfCutoffHz = 20000.0f;
        float EffectiveHpfCutoffHz = 20.0f;
        float PeakMeterLinear = 0.0f;
        float ActivityLevel = 0.0f;
        AudioBusDSPSettings Dsp{};
    };

    class AudioBusGraph {
    public:
        KITE_API AudioBusGraph();
        KITE_API ~AudioBusGraph();

        AudioBusGraph(const AudioBusGraph&) = delete;
        AudioBusGraph& operator=(const AudioBusGraph&) = delete;

        // Pass engine = nullptr for pure-CPU/headless mode (same hierarchy & gain/DSP state math).
        KITE_API void Initialize(ma_engine* engine, uint32_t sampleRate = 48000u, uint32_t channels = 2u);
        KITE_API void Shutdown();

        KITE_API int32_t AddBus(const std::string& name, const std::string& parentName = "Master");
        KITE_API void ApplyDefaults(const std::vector<AudioBusDefaultConfig>& defaults);

        KITE_API int32_t FindBusIndex(std::string_view name) const noexcept;
        KITE_API bool HasBus(std::string_view name) const noexcept { return FindBusIndex(name) >= 0; }
        KITE_API uint32_t GetBusCount() const noexcept { return static_cast<uint32_t>(m_Buses.size()); }

        KITE_API AudioBusState* GetBus(int32_t index) noexcept;
        KITE_API const AudioBusState* GetBus(int32_t index) const noexcept;
        KITE_API AudioBusState* GetBus(std::string_view name) noexcept;
        KITE_API const AudioBusState* GetBus(std::string_view name) const noexcept;
        const std::vector<AudioBusState>& GetAllBuses() const noexcept { return m_Buses; }

        KITE_API bool SetBusVolume(std::string_view name, float volume);
        KITE_API float GetBusVolume(std::string_view name) const;
        KITE_API bool SetBusMuted(std::string_view name, bool muted);
        KITE_API bool SetBusSolo(std::string_view name, bool solo);
        KITE_API bool SetBusDSP(std::string_view name, const AudioBusDSPSettings& dsp);
        KITE_API bool SetBusReverb(std::string_view name, float wetMix, float decaySeconds, float hfDamping);
        KITE_API bool SetBusActivityLevel(std::string_view name, float levelLinear);
        KITE_API void InjectPeakLevel(std::string_view name, float peakLinear);

        KITE_API void RecomputeAndSync(float dt = 0.0f);
        KITE_API void* GetNativeSoundGroup(std::string_view name) const noexcept;
        KITE_API void* GetNativeSoundGroup(int32_t index) const noexcept;

    private:
        struct NativeBusNodes;
        void InitNativeBus(size_t index);
        void SyncNativeBus(size_t index);
        void ResetBuiltInBuses();

        ma_engine* m_Engine = nullptr;
        uint32_t m_SampleRate = 48000u;
        uint32_t m_Channels = 2u;
        bool m_Initialized = false;
        std::vector<AudioBusState> m_Buses;
        std::vector<std::unique_ptr<NativeBusNodes>> m_NativeNodes;
    };

} // namespace Kite
