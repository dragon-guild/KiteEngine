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

#include <Kite/PluginSDK.hpp>
#include <KiteWeather/WeatherRuntimeExports.hpp>
#include <cstdint>

namespace KiteWeather::Editor {

inline constexpr const char* kWeatherPanelId = "kite.weather/StudioPanel";
inline constexpr const char* kWeatherOverlayToolId = "kite.weather/DebugOverlay";
inline constexpr const char* kWeatherControllerTemplateId = "kite.weather/WeatherController";
inline constexpr const char* kWeatherIconName = "weather";

extern const Kite::SDK::EditorServices* EditorSvc;
extern const Kite::SDK::RuntimeServices* RuntimeSvc;
extern const Kite::SDK::EditorPanelService* PanelSvc;
extern const Kite::SDK::EditorViewportToolService* ViewportToolsSvc;
extern std::uint64_t EditorOwner;

void DrawWeatherStudioPanel(void*, const Kite::SDK::EditorPanelContextPOD* ctx);

bool WeatherOverlayIsActive(void*, std::uint64_t, std::uint64_t);
bool WeatherOverlayWantsCapture(void*, std::uint64_t, const Kite::SDK::ViewportMouseStatePOD*);
bool WeatherOverlayOnEvent(void*, std::uint64_t, std::uint64_t, const Kite::SDK::ViewportMouseStatePOD*);
void WeatherOverlayOnDraw(void*, std::uint64_t sceneId, std::uint64_t selectedEntityUUID,
                          const Kite::SDK::ViewportMouseStatePOD*);

} // namespace KiteWeather::Editor
