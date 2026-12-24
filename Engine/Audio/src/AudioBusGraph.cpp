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

#include <Kite/AudioBusGraph.hpp>
#include <Kite/Log.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <miniaudio.h>

#include <algorithm>
#include <cctype>
#include <cmath>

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
    } // namespace

    struct AudioBusGraph::NativeBusNodes {
        ma_sound_group Group{};
        ma_lpf_node Lpf{};
        ma_hpf_node Hpf{};
        ma_delay_node Delay{};
        bool GroupReady = false;
        bool LpfReady = false;
        bool HpfReady = false;
        bool DelayReady = false;
        bool DelayAttached = false;
        float LastLpfHz = 20000.0f;
        float LastHpfHz = 20.0f;
        float LastWet = -1.0f;
        float LastDecay = -1.0f;
    };

    AudioBusGraph::AudioBusGraph() {
        ResetBuiltInBuses();
    }

    AudioBusGraph::~AudioBusGraph() {
        Shutdown();
    }

    void AudioBusGraph::ResetBuiltInBuses() {
        m_Buses.clear();
        auto push = [&](const char* name, int32_t parent) {
            AudioBusState s{};
            s.Name = name;
            s.ParentIndex = parent;
            m_Buses.push_back(std::move(s));
        };
        push("Master", -1);
        push("SFX", 0);
        push("Music", 0);
        push("Voice", 0);
        push("Ambience", 0);
    }

    void AudioBusGraph::Initialize(ma_engine* engine, uint32_t sampleRate, uint32_t channels) {
        Shutdown();
        m_Engine = engine;
        m_SampleRate = std::max(8000u, sampleRate);
        m_Channels = std::max(1u, channels);
        if (m_Buses.empty()) {
            ResetBuiltInBuses();
        }
        m_NativeNodes.resize(m_Buses.size());
        if (m_Engine) {
            m_SampleRate = ma_engine_get_sample_rate(m_Engine);
            m_Channels = ma_engine_get_channels(m_Engine);
            for (size_t i = 0; i < m_Buses.size(); ++i) {
                InitNativeBus(i);
            }
        }
        m_Initialized = true;
        RecomputeAndSync(0.0f);
    }

    void AudioBusGraph::InitNativeBus(size_t index) {
        if (!m_Engine || index >= m_Buses.size()) return;
        if (index >= m_NativeNodes.size()) m_NativeNodes.resize(m_Buses.size());
        auto& holder = m_NativeNodes[index];
        if (!holder) holder = std::make_unique<NativeBusNodes>();
        if (holder->GroupReady) return;

        const AudioBusState& bus = m_Buses[index];
        ma_sound_group* parentGroup = nullptr;
        if (bus.ParentIndex >= 0 && static_cast<size_t>(bus.ParentIndex) < m_NativeNodes.size() &&
            m_NativeNodes[bus.ParentIndex] && m_NativeNodes[bus.ParentIndex]->GroupReady) {
            parentGroup = &m_NativeNodes[bus.ParentIndex]->Group;
        }

        if (ma_sound_group_init(m_Engine, 0, parentGroup, &holder->Group) != MA_SUCCESS) {
            KITE_CORE_WARN("AudioBusGraph: failed to initialize ma_sound_group for bus '{}'", bus.Name);
            return;
        }
        holder->GroupReady = true;

        ma_node_graph* graph = ma_engine_get_node_graph(m_Engine);
        ma_node* parentNode = parentGroup ? static_cast<ma_node*>(parentGroup) : ma_engine_get_endpoint(m_Engine);
        if (!graph || !parentNode) return;

        // Initialize DSP chain: Group -> LPF -> HPF -> Delay -> Parent/Endpoint
        ma_lpf_node_config lpfCfg = ma_lpf_node_config_init(m_Channels, m_SampleRate, 20000.0, 2);
        if (ma_lpf_node_init(graph, &lpfCfg, nullptr, &holder->Lpf) == MA_SUCCESS) {
            holder->LpfReady = true;
            holder->LastLpfHz = 20000.0f;
        }

        ma_hpf_node_config hpfCfg = ma_hpf_node_config_init(m_Channels, m_SampleRate, 20.0, 2);
        if (ma_hpf_node_init(graph, &hpfCfg, nullptr, &holder->Hpf) == MA_SUCCESS) {
            holder->HpfReady = true;
            holder->LastHpfHz = 20.0f;
        }

        const ma_uint32 delayFrames = std::max<ma_uint32>(1u, static_cast<ma_uint32>(m_SampleRate * 0.15f));
        ma_delay_node_config delayCfg = ma_delay_node_config_init(m_Channels, m_SampleRate, delayFrames, 0.0f);
        delayCfg.delay.delayStart = MA_FALSE;
        delayCfg.delay.wet = 1.0f;
        delayCfg.delay.dry = 1.0f;
        if (ma_delay_node_init(graph, &delayCfg, nullptr, &holder->Delay) == MA_SUCCESS) {
            holder->DelayReady = true;
            holder->DelayAttached = false;
            holder->LastWet = 0.0f;
            holder->LastDecay = 0.0f;
        }

        // Wire chain in order: Group -> LPF -> HPF -> Parent/Endpoint.
        // Delay node stays bypassed when wet == 0 because ma_delay multiplies its entire output by wet.
        ma_node* cur = static_cast<ma_node*>(&holder->Group);
        if (holder->LpfReady) {
            ma_node_attach_output_bus(cur, 0, &holder->Lpf, 0);
            cur = &holder->Lpf;
        }
        if (holder->HpfReady) {
            ma_node_attach_output_bus(cur, 0, &holder->Hpf, 0);
            cur = &holder->Hpf;
        }
        ma_node_attach_output_bus(cur, 0, parentNode, 0);
    }

    void AudioBusGraph::Shutdown() {
        // Tear down in reverse topological order (children before parents).
        for (size_t i = m_NativeNodes.size(); i > 0; --i) {
            auto& holder = m_NativeNodes[i - 1];
            if (!holder) continue;
            if (holder->DelayReady) { ma_delay_node_uninit(&holder->Delay, nullptr); holder->DelayReady = false; }
            if (holder->HpfReady) { ma_hpf_node_uninit(&holder->Hpf, nullptr); holder->HpfReady = false; }
            if (holder->LpfReady) { ma_lpf_node_uninit(&holder->Lpf, nullptr); holder->LpfReady = false; }
            if (holder->GroupReady) { ma_sound_group_uninit(&holder->Group); holder->GroupReady = false; }
        }
        m_NativeNodes.clear();
        m_Engine = nullptr;
        m_Initialized = false;
    }

    int32_t AudioBusGraph::AddBus(const std::string& name, const std::string& parentName) {
        if (name.empty()) return -1;
        const int32_t existing = FindBusIndex(name);
        if (existing >= 0) return existing;

        int32_t parentIdx = FindBusIndex(parentName);
        if (parentIdx < 0) parentIdx = 0; // Fallback to Master

        AudioBusState state{};
        state.Name = name;
        state.ParentIndex = parentIdx;
        const int32_t newIdx = static_cast<int32_t>(m_Buses.size());
        m_Buses.push_back(std::move(state));
        m_NativeNodes.resize(m_Buses.size());
        if (m_Initialized && m_Engine) {
            InitNativeBus(static_cast<size_t>(newIdx));
        }
        RecomputeAndSync(0.0f);
        return newIdx;
    }

    void AudioBusGraph::ApplyDefaults(const std::vector<AudioBusDefaultConfig>& defaults) {
        for (const auto& d : defaults) {
            if (d.Name.empty()) continue;
            int32_t idx = FindBusIndex(d.Name);
            if (idx < 0) {
                idx = AddBus(d.Name, d.Parent.empty() ? "Master" : d.Parent);
            }
            if (idx >= 0) {
                m_Buses[idx].Volume = std::clamp(d.Volume, 0.0f, 4.0f);
            }
        }
        RecomputeAndSync(0.0f);
    }

    int32_t AudioBusGraph::FindBusIndex(std::string_view name) const noexcept {
        for (size_t i = 0; i < m_Buses.size(); ++i) {
            if (EqNoCase(m_Buses[i].Name, name)) {
                return static_cast<int32_t>(i);
            }
        }
        return -1;
    }

    AudioBusState* AudioBusGraph::GetBus(int32_t index) noexcept {
        return (index >= 0 && static_cast<size_t>(index) < m_Buses.size()) ? &m_Buses[index] : nullptr;
    }

    const AudioBusState* AudioBusGraph::GetBus(int32_t index) const noexcept {
        return (index >= 0 && static_cast<size_t>(index) < m_Buses.size()) ? &m_Buses[index] : nullptr;
    }

    AudioBusState* AudioBusGraph::GetBus(std::string_view name) noexcept {
        return GetBus(FindBusIndex(name));
    }

    const AudioBusState* AudioBusGraph::GetBus(std::string_view name) const noexcept {
        return GetBus(FindBusIndex(name));
    }

    bool AudioBusGraph::SetBusVolume(std::string_view name, float volume) {
        auto* bus = GetBus(name);
        if (!bus) return false;
        bus->Volume = std::clamp(volume, 0.0f, 4.0f);
        RecomputeAndSync(0.0f);
        return true;
    }

    float AudioBusGraph::GetBusVolume(std::string_view name) const {
        if (const auto* bus = GetBus(name)) return bus->Volume;
        return 0.0f;
    }

    bool AudioBusGraph::SetBusMuted(std::string_view name, bool muted) {
        auto* bus = GetBus(name);
        if (!bus) return false;
        bus->Muted = muted;
        RecomputeAndSync(0.0f);
        return true;
    }

    bool AudioBusGraph::SetBusSolo(std::string_view name, bool solo) {
        auto* bus = GetBus(name);
        if (!bus) return false;
        bus->Solo = solo;
        RecomputeAndSync(0.0f);
        return true;
    }

    bool AudioBusGraph::SetBusDSP(std::string_view name, const AudioBusDSPSettings& dsp) {
        auto* bus = GetBus(name);
        if (!bus) return false;
        bus->Dsp = dsp;
        RecomputeAndSync(0.0f);
        return true;
    }

    bool AudioBusGraph::SetBusReverb(std::string_view name, float wetMix, float decaySeconds, float hfDamping) {
        auto* bus = GetBus(name);
        if (!bus) return false;
        bus->Dsp.ReverbWetMix = std::clamp(wetMix, 0.0f, 1.0f);
        bus->Dsp.ReverbDecaySeconds = std::clamp(decaySeconds, 0.1f, 10.0f);
        bus->Dsp.ReverbHfDamping = std::clamp(hfDamping, 0.0f, 1.0f);
        RecomputeAndSync(0.0f);
        return true;
    }

    bool AudioBusGraph::SetBusActivityLevel(std::string_view name, float levelLinear) {
        auto* bus = GetBus(name);
        if (!bus) return false;
        bus->ActivityLevel = std::max(0.0f, levelLinear);
        bus->PeakMeterLinear = std::max(bus->PeakMeterLinear, bus->ActivityLevel);
        return true;
    }

    void AudioBusGraph::InjectPeakLevel(std::string_view name, float peakLinear) {
        if (auto* bus = GetBus(name)) {
            bus->PeakMeterLinear = std::clamp(std::max(bus->PeakMeterLinear, peakLinear), 0.0f, 4.0f);
        }
    }

    void AudioBusGraph::RecomputeAndSync(float dt) {
        bool anySolo = false;
        for (const auto& b : m_Buses) {
            if (b.Solo) { anySolo = true; break; }
        }

        const float decayFactor = (dt > 0.0f) ? std::exp(-6.0f * dt) : 1.0f;

        for (size_t i = 0; i < m_Buses.size(); ++i) {
            auto& b = m_Buses[i];
            const bool isMaster = (b.ParentIndex < 0);
            const bool soloBlocked = anySolo && !isMaster && !b.Solo;
            const bool muted = b.Muted || soloBlocked;

            const float localGain = muted
                ? 0.0f
                : std::max(0.0f, b.Volume * b.SnapshotGainMultiplier * b.DuckGain);
            b.EffectiveLocalGain = localGain;

            const float parentEff = (!isMaster && static_cast<size_t>(b.ParentIndex) < i)
                ? m_Buses[b.ParentIndex].EffectiveGain
                : 1.0f;
            b.EffectiveGain = parentEff * localGain;

            float targetLpf = b.Dsp.LpfEnabled ? std::clamp(b.Dsp.LpfCutoffHz, 80.0f, 20000.0f) : 20000.0f;
            if (b.SnapshotOverrideLpf) {
                targetLpf = std::min(targetLpf, std::clamp(b.SnapshotLpfCutoffHz, 80.0f, 20000.0f));
            }
            if (b.Dsp.ReverbWetMix > 0.01f && b.Dsp.ReverbHfDamping > 0.01f) {
                const float dampLpf = 20000.0f * std::pow(0.15f, b.Dsp.ReverbHfDamping * b.Dsp.ReverbWetMix);
                targetLpf = std::min(targetLpf, std::clamp(dampLpf, 400.0f, 20000.0f));
            }
            b.EffectiveLpfCutoffHz = targetLpf;

            float targetHpf = b.Dsp.HpfEnabled ? std::clamp(b.Dsp.HpfCutoffHz, 20.0f, 8000.0f) : 20.0f;
            if (b.SnapshotOverrideHpf) {
                targetHpf = std::max(targetHpf, std::clamp(b.SnapshotHpfCutoffHz, 20.0f, 8000.0f));
            }
            b.EffectiveHpfCutoffHz = targetHpf;

            if (dt > 0.0f) {
                b.PeakMeterLinear = std::max(b.ActivityLevel, b.PeakMeterLinear * decayFactor);
            }

            SyncNativeBus(i);
        }
    }

    void AudioBusGraph::SyncNativeBus(size_t index) {
        if (index >= m_NativeNodes.size() || !m_NativeNodes[index]) return;
        auto& n = *m_NativeNodes[index];
        const auto& b = m_Buses[index];
        if (!n.GroupReady) return;

        ma_sound_group_set_volume(&n.Group, b.EffectiveLocalGain);

        if (n.LpfReady && std::fabs(n.LastLpfHz - b.EffectiveLpfCutoffHz) > 5.0f) {
            ma_lpf_config cfg = ma_lpf_config_init(ma_format_f32, m_Channels, m_SampleRate,
                                                   static_cast<double>(b.EffectiveLpfCutoffHz), 2);
            ma_lpf_node_reinit(&cfg, &n.Lpf);
            n.LastLpfHz = b.EffectiveLpfCutoffHz;
        }
        if (n.HpfReady && std::fabs(n.LastHpfHz - b.EffectiveHpfCutoffHz) > 5.0f) {
            ma_hpf_config cfg = ma_hpf_config_init(ma_format_f32, m_Channels, m_SampleRate,
                                                   static_cast<double>(b.EffectiveHpfCutoffHz), 2);
            ma_hpf_node_reinit(&cfg, &n.Hpf);
            n.LastHpfHz = b.EffectiveHpfCutoffHz;
        }
        if (n.DelayReady) {
            const float delayWet = b.Dsp.DelayEnabled ? std::clamp(b.Dsp.DelayWetMix, 0.0f, 1.0f) : 0.0f;
            const float reverbWet = std::clamp(b.Dsp.ReverbWetMix * 0.65f, 0.0f, 0.85f);
            const float wet = std::max(delayWet, reverbWet);
            const float decay = b.Dsp.DelayEnabled
                ? std::clamp(b.Dsp.DelayDecay, 0.0f, 0.9f)
                : std::clamp(b.Dsp.ReverbDecaySeconds / 4.0f, 0.0f, 0.85f);

            const bool wantDelay = (wet > 1e-3f);
            ma_node* preDelay = n.HpfReady
                ? static_cast<ma_node*>(&n.Hpf)
                : (n.LpfReady ? static_cast<ma_node*>(&n.Lpf) : static_cast<ma_node*>(&n.Group));
            ma_node* parentNode = nullptr;
            if (b.ParentIndex >= 0 && static_cast<size_t>(b.ParentIndex) < m_NativeNodes.size() &&
                m_NativeNodes[b.ParentIndex] && m_NativeNodes[b.ParentIndex]->GroupReady) {
                parentNode = static_cast<ma_node*>(&m_NativeNodes[b.ParentIndex]->Group);
            } else if (m_Engine) {
                parentNode = ma_engine_get_endpoint(m_Engine);
            }

            if (m_Engine && parentNode && wantDelay != n.DelayAttached) {
                if (wantDelay) {
                    ma_node_attach_output_bus(preDelay, 0, &n.Delay, 0);
                    ma_node_attach_output_bus(&n.Delay, 0, parentNode, 0);
                    n.DelayAttached = true;
                } else {
                    ma_node_detach_output_bus(&n.Delay, 0);
                    ma_node_attach_output_bus(preDelay, 0, parentNode, 0);
                    n.DelayAttached = false;
                }
            }

            if (wantDelay) {
                // ma_delay multiplies its entire output by wet, so keep dry=wet=1 (with delayStart=false)
                // to pass unity dry signal plus feedback tail scaled by decay * wet.
                const float effDecay = std::clamp(decay * wet, 0.0f, 0.85f);
                if (std::fabs(n.LastWet - wet) > 1e-3f || std::fabs(n.LastDecay - effDecay) > 1e-3f) {
                    ma_delay_node_set_dry(&n.Delay, 1.0f);
                    ma_delay_node_set_wet(&n.Delay, 1.0f);
                    ma_delay_node_set_decay(&n.Delay, effDecay);
                    n.LastWet = wet;
                    n.LastDecay = effDecay;
                }
            } else {
                n.LastWet = 0.0f;
            }
        }
    }

    void* AudioBusGraph::GetNativeSoundGroup(std::string_view name) const noexcept {
        return GetNativeSoundGroup(FindBusIndex(name));
    }

    void* AudioBusGraph::GetNativeSoundGroup(int32_t index) const noexcept {
        if (index < 0 || static_cast<size_t>(index) >= m_NativeNodes.size()) return nullptr;
        const auto& n = m_NativeNodes[index];
        return (n && n->GroupReady) ? &n->Group : nullptr;
    }

} // namespace Kite
