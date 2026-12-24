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

#include "WeatherEditorInternal.hpp"

#include <cstdio>

namespace KiteWeather::Editor {
namespace {

const char* PresetLabel(std::uint32_t idx) noexcept {
    static constexpr const char* kLabels[KiteWeather::kPresetCount] = {
        "Clear", "PartlyCloudy", "Overcast", "LightRain",
        "Storm", "Snow", "Blizzard", "DenseFog"
    };
    return (idx < KiteWeather::kPresetCount) ? kLabels[idx] : "Clear";
}

} // namespace

void DrawWeatherStudioPanel(void*, const Kite::SDK::EditorPanelContextPOD* ctx) {
    if (!PanelSvc || !ctx) return;
    const std::uint64_t sceneId = ctx->ActiveSceneId;

    KiteWeather::WeatherRuntimeTelemetry tel{};
    const bool hasTel = KiteWeather_GetTelemetry(sceneId, &tel);

    if (PanelSvc->SectionHeader &&
        PanelSvc->SectionHeader(PanelSvc->User, EditorOwner, "Time of Day & Sun", true)) {
        float timeHours = hasTel ? tel.GlobalSnapshot.TimeOfDayHours : 12.0f;
        const int hh = static_cast<int>(timeHours) % 24;
        const int mm = static_cast<int>((timeHours - static_cast<int>(timeHours)) * 60.0f) % 60;
        char clockBuf[64]{};
        std::snprintf(clockBuf, sizeof(clockBuf), "Clock: %02d:%02d  (Sun El: %.1f deg)",
                      hh, mm, hasTel ? tel.GlobalSnapshot.SunElevationDeg : 0.0f);
        if (PanelSvc->Text) PanelSvc->Text(PanelSvc->User, EditorOwner, clockBuf);
        if (PanelSvc->SliderFloat &&
            PanelSvc->SliderFloat(PanelSvc->User, EditorOwner, "Hour (0-24)", &timeHours, 0.0f, 24.0f)) {
            (void)KiteWeather_SetTimeOfDay(sceneId, timeHours);
        }
    }

    if (PanelSvc->Separator) PanelSvc->Separator(PanelSvc->User, EditorOwner);

    if (PanelSvc->SectionHeader &&
        PanelSvc->SectionHeader(PanelSvc->User, EditorOwner, "Weather Presets", true)) {
        if (PanelSvc->Button) {
            for (std::uint32_t i = 0u; i < KiteWeather::kPresetCount; ++i) {
                if (PanelSvc->Button(PanelSvc->User, EditorOwner, PresetLabel(i))) {
                    (void)KiteWeather_SetPreset(sceneId, i, 4.0f);
                }
            }
        }
    }

    if (PanelSvc->Separator) PanelSvc->Separator(PanelSvc->User, EditorOwner);

    if (PanelSvc->SectionHeader &&
        PanelSvc->SectionHeader(PanelSvc->User, EditorOwner, "Live Telemetry & Actions", true)) {
        if (hasTel && PanelSvc->Text) {
            char line1[128]{}, line2[128]{};
            std::snprintf(line1, sizeof(line1), "Rain: %.2f | Snow: %.2f | Wind: %.1f m/s",
                          tel.GlobalSnapshot.RainIntensity, tel.GlobalSnapshot.SnowIntensity,
                          tel.GlobalSnapshot.WindBaseSpeed);
            std::snprintf(line2, sizeof(line2), "Wetness: %.2f | Puddles: %.2f | SnowCov: %.2f",
                          tel.GlobalSnapshot.Wetness, tel.GlobalSnapshot.PuddleAmount,
                          tel.GlobalSnapshot.SnowCoverage);
            PanelSvc->Text(PanelSvc->User, EditorOwner, line1);
            PanelSvc->Text(PanelSvc->User, EditorOwner, line2);
        } else if (PanelSvc->TextColored) {
            PanelSvc->TextColored(PanelSvc->User, EditorOwner,
                                  Kite::SDK::EditorPanelTone::Muted,
                                  "No active WeatherController in scene");
        }
        if (PanelSvc->Button &&
            PanelSvc->Button(PanelSvc->User, EditorOwner, "Trigger Lightning")) {
            (void)KiteWeather_TriggerLightning(sceneId);
        }
    }

    if (PanelSvc->Separator) PanelSvc->Separator(PanelSvc->User, EditorOwner);

    if (PanelSvc->SectionHeader &&
        PanelSvc->SectionHeader(PanelSvc->User, EditorOwner, "Viewport Debug Overlay", false)) {
        std::uint8_t overlayOn = KiteWeather_IsDebugOverlayEnabled() ? 1u : 0u;
        if (PanelSvc->Checkbox &&
            PanelSvc->Checkbox(PanelSvc->User, EditorOwner, "Show Weather & Shelter Volumes", &overlayOn)) {
            KiteWeather_SetDebugOverlayEnabled(overlayOn != 0u);
        }
    }
}

} // namespace KiteWeather::Editor
