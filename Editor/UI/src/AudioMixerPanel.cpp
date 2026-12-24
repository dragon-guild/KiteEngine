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

#include <Kite/AudioMixerPanel.hpp>

#include <Kite/AudioBusGraph.hpp>
#include <Kite/AudioEngine.hpp>
#include <Kite/AudioMixerSnapshot.hpp>
#include <Kite/EditorTheme.hpp>
#include <Kite/VoicePool.hpp>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace Kite {
    namespace {

        void FormatDb(float linearGain, char* buf, size_t bufSize) {
            if (linearGain <= 0.0001f) {
                std::snprintf(buf, bufSize, "-inf dB");
            } else {
                const float db = 20.0f * std::log10(linearGain);
                std::snprintf(buf, bufSize, "%+.1f dB", db);
            }
        }

    } // namespace

    void AudioMixerPanel::OnImGuiRender(bool* pOpen) {
        if (!ImGui::Begin("Audio Mixer", pOpen)) {
            ImGui::End();
            return;
        }

        if (!AudioEngine::IsInitialized()) {
            ImGui::TextDisabled("AudioEngine is not initialized.");
            ImGui::End();
            return;
        }

        auto& busGraph = AudioEngine::GetBusGraph();
        auto& mixer = AudioEngine::GetMixerController();
        auto& voices = AudioEngine::GetVoicePool();

        // Top voice telemetry strip
        ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorTheme::BgElevated);
        ImGui::BeginChild("##AudioMixerStats", ImVec2(0.0f, 32.0f), true, ImGuiWindowFlags_NoScrollbar);
        ImGui::Text("Voices: %u / %u  |  Physical: %u  |  Virtual: %u  |  Stolen: %llu  |  Rejected: %llu",
                    voices.GetActiveVoiceCount(),
                    voices.GetCapacity(),
                    voices.GetPhysicalVoiceCount(),
                    voices.GetVirtualizedVoiceCount(),
                    static_cast<unsigned long long>(voices.GetTotalStolenCount()),
                    static_cast<unsigned long long>(voices.GetTotalRejectedCount()));
        ImGui::EndChild();
        ImGui::PopStyleColor();

        ImGui::Spacing();

        // Snapshot switcher bar
        ImGui::Text("Active Snapshot: %s", mixer.GetActiveSnapshotName().c_str());
        ImGui::SameLine();
        ImGui::SetNextItemWidth(100.0f);
        ImGui::SliderFloat("Fade##SnapFade", &m_SnapshotFadeSeconds, 0.0f, 2.0f, "%.2fs");
        for (const auto& snap : mixer.GetSnapshots()) {
            const bool isActive = (mixer.GetActiveSnapshotName() == snap.Name);
            if (isActive) {
                ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::AccentPrimary);
                ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::BgVoid);
            }
            if (ImGui::Button(snap.Name.c_str())) {
                mixer.PushSnapshot(snap.Name, m_SnapshotFadeSeconds);
            }
            if (isActive) {
                ImGui::PopStyleColor(2);
            }
            ImGui::SameLine();
        }
        if (ImGui::Button("Pop##SnapPop")) {
            mixer.PopSnapshot(m_SnapshotFadeSeconds);
        }

        ImGui::Separator();

        // Bus strips
        const uint32_t busCount = busGraph.GetBusCount();
        for (uint32_t i = 0; i < busCount; ++i) {
            auto* bus = busGraph.GetBus(static_cast<int32_t>(i));
            if (!bus) continue;

            ImGui::PushID(static_cast<int>(i));
            if (i > 0) ImGui::SameLine();

            ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorTheme::BgElevated);
            ImGui::BeginChild("##BusStrip", ImVec2(118.0f, 260.0f), true);

            ImGui::TextUnformatted(bus->Name.c_str());
            char dbBuf[32]{};
            FormatDb(bus->EffectiveGain, dbBuf, sizeof(dbBuf));
            ImGui::TextDisabled("%s", dbBuf);

            // Peak meter + Vertical fader
            const float meterNorm = std::clamp(bus->PeakMeterLinear, 0.0f, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram,
                                  meterNorm > 0.85f ? EditorTheme::ErrorRed : EditorTheme::AccentPrimary);
            ImGui::ProgressBar(meterNorm, ImVec2(16.0f, 120.0f), "");
            ImGui::PopStyleColor();

            ImGui::SameLine();
            float vol = bus->Volume;
            if (ImGui::VSliderFloat("##Fader", ImVec2(32.0f, 120.0f), &vol, 0.0f, 2.0f, "")) {
                AudioEngine::SetBusVolume(bus->Name, vol);
            }

            // Mute / Solo pills
            if (bus->Muted) ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::ErrorRed);
            if (ImGui::Button("M", ImVec2(46.0f, 22.0f))) {
                busGraph.SetBusMuted(bus->Name, !bus->Muted);
            }
            if (bus->Muted) ImGui::PopStyleColor();

            ImGui::SameLine();
            if (bus->Solo) ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::AccentPrimary);
            if (ImGui::Button("S", ImVec2(46.0f, 22.0f))) {
                busGraph.SetBusSolo(bus->Name, !bus->Solo);
            }
            if (bus->Solo) ImGui::PopStyleColor();

            // DSP quick controls
            ImGui::SetNextItemWidth(-1.0f);
            float lpf = bus->Dsp.LpfCutoffHz;
            if (ImGui::SliderFloat("##LPF", &lpf, 200.0f, 20000.0f, "LP %.0f", ImGuiSliderFlags_Logarithmic)) {
                AudioBusDSPSettings dsp = bus->Dsp;
                dsp.LpfEnabled = (lpf < 19900.0f);
                dsp.LpfCutoffHz = lpf;
                busGraph.SetBusDSP(bus->Name, dsp);
            }
            ImGui::SetNextItemWidth(-1.0f);
            float hpf = bus->Dsp.HpfCutoffHz;
            if (ImGui::SliderFloat("##HPF", &hpf, 20.0f, 4000.0f, "HP %.0f", ImGuiSliderFlags_Logarithmic)) {
                AudioBusDSPSettings dsp = bus->Dsp;
                dsp.HpfEnabled = (hpf > 25.0f);
                dsp.HpfCutoffHz = hpf;
                busGraph.SetBusDSP(bus->Name, dsp);
            }
            if (bus->DuckGain < 0.99f) {
                ImGui::TextColored(EditorTheme::AccentPrimary, "Duck: %.2f", bus->DuckGain);
            } else {
                ImGui::TextDisabled("Rev: %.0f%%", bus->Dsp.ReverbWetMix * 100.0f);
            }

            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::PopID();
        }

        ImGui::End();
    }

} // namespace Kite
