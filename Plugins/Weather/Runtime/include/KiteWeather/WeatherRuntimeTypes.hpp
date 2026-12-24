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

#include <cstdint>

namespace KiteWeather {

enum class PresetKind : std::uint32_t {
    Clear = 0,
    PartlyCloudy = 1,
    Overcast = 2,
    LightRain = 3,
    Storm = 4,
    Snow = 5,
    Blizzard = 6,
    DenseFog = 7
};

inline constexpr std::uint32_t kPresetCount = 8u;

enum class ForecastMode : std::uint32_t {
    Locked = 0,
    Cycle = 1,
    SeededRandom = 2
};

enum class VolumeShape : std::uint32_t {
    Box = 0,
    Sphere = 1
};

struct WeatherSnapshot {
    PresetKind ActivePreset = PresetKind::Clear;
    PresetKind TargetPreset = PresetKind::Clear;
    float TimeOfDayHours = 12.0f;
    float BlendAlpha = 1.0f;
    float CloudCoverage = 0.18f;
    float CloudDensity = 0.025f;
    float CloudDetailErosion = 0.35f;
    float CloudWindSpeedScale = 1.0f;
    float AtmosphericTurbidity = 0.95f;
    float FogDensity = 0.004f;
    float FogHeightFalloff = 0.10f;
    float FogColor[3]{ 0.78f, 0.85f, 0.94f };
    float WindDirection[3]{ 1.0f, 0.0f, 0.0f };
    float WindBaseSpeed = 1.8f;
    float WindGustStrength = 0.8f;
    float WindGustFrequency = 0.20f;
    float WindTurbulenceStrength = 0.35f;
    float RainIntensity = 0.0f;
    float SnowIntensity = 0.0f;
    float Wetness = 0.0f;
    float PuddleAmount = 0.0f;
    float SnowCoverage = 0.0f;
    float LightningProbability = 0.0f;
    float WeatherTint[4]{ 1.0f, 1.0f, 1.0f, 1.0f };
    float SunAzimuthDeg = 45.0f;
    float SunElevationDeg = 50.0f;
    float SunIntensityScale = 1.0f;
    float SunTemperatureK = 6500.0f;
    float ShelterFactor = 0.0f;
    float LightningFlash = 0.0f;
};

struct WeatherVolumeInfo {
    std::uint64_t SceneId = 0u;
    std::uint64_t EntityId = 0u;
    VolumeShape Shape = VolumeShape::Box;
    float Center[3]{ 0.0f, 0.0f, 0.0f };
    float HalfExtents[3]{ 10.0f, 5.0f, 10.0f };
    float Radius = 10.0f;
    float FadeDistance = 2.0f;
    std::int32_t Priority = 0;
    std::uint8_t ShelterMode = 0u;
    float OcclusionFactor = 1.0f;
    std::uint8_t HasPresetOverride = 0u;
    PresetKind OverridePreset = PresetKind::Clear;
};

struct WeatherRuntimeTelemetry {
    std::uint64_t ActiveSceneId = 0u;
    std::uint32_t ControllerCount = 0u;
    std::uint32_t VolumeCount = 0u;
    std::uint32_t LightningEmitterCount = 0u;
    std::uint32_t LightningStrikesTriggered = 0u;
    WeatherSnapshot GlobalSnapshot{};
    std::uint8_t Valid = 0u;
};

} // namespace KiteWeather
