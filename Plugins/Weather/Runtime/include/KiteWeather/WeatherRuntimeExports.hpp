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

#include "WeatherRuntimeTypes.hpp"
#include <cstdint>

#if defined(_WIN32)
#if defined(KITE_STATIC_RUNTIME)
#define KITE_WEATHER_API
#elif defined(WeatherRuntime_EXPORTS) || defined(KiteTestWeatherRuntimeDll_EXPORTS)
#define KITE_WEATHER_API __declspec(dllexport)
#else
#define KITE_WEATHER_API __declspec(dllimport)
#endif
#else
#define KITE_WEATHER_API __attribute__((visibility("default")))
#endif

extern "C" {
KITE_WEATHER_API bool KiteWeather_GetTelemetry(std::uint64_t sceneId, KiteWeather::WeatherRuntimeTelemetry* outTelemetry);
KITE_WEATHER_API bool KiteWeather_SetTimeOfDay(std::uint64_t sceneId, float hours);
KITE_WEATHER_API bool KiteWeather_SetPreset(std::uint64_t sceneId, std::uint32_t presetIndex, float transitionSeconds);
KITE_WEATHER_API bool KiteWeather_SetTimeScale(std::uint64_t sceneId, float timeScale);
KITE_WEATHER_API bool KiteWeather_SetLatitude(std::uint64_t sceneId, float latitudeDeg);
KITE_WEATHER_API bool KiteWeather_SetForecastMode(std::uint64_t sceneId, std::uint32_t mode);
KITE_WEATHER_API bool KiteWeather_TriggerLightning(std::uint64_t sceneId);
KITE_WEATHER_API std::uint32_t KiteWeather_GetVolumes(std::uint64_t sceneId, KiteWeather::WeatherVolumeInfo* outVolumes, std::uint32_t maxCount);
KITE_WEATHER_API bool KiteWeather_IsDebugOverlayEnabled();
KITE_WEATHER_API void KiteWeather_SetDebugOverlayEnabled(bool enabled);
}
