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

#include "WeatherRuntimeInternal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace KiteWeather::Runtime {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

float Lerp(float a, float b, float t) noexcept { return a + (b - a) * t; }

float MoveToward(float current, float target, float maxDelta) noexcept {
    if (current < target) return std::min(current + maxDelta, target);
    if (current > target) return std::max(current - maxDelta, target);
    return target;
}

void ApplyBlend(const PresetParams& a, const PresetParams& b, float alpha, WeatherSnapshot& out) noexcept {
    const float s = Smoothstep01(alpha);
    out.CloudCoverage = Lerp(a.CloudCoverage, b.CloudCoverage, s);
    out.CloudDensity = Lerp(a.CloudDensity, b.CloudDensity, s);
    out.CloudDetailErosion = Lerp(a.CloudDetailErosion, b.CloudDetailErosion, s);
    out.CloudWindSpeedScale = Lerp(a.CloudWindSpeedScale, b.CloudWindSpeedScale, s);
    out.AtmosphericTurbidity = Lerp(a.AtmosphericTurbidity, b.AtmosphericTurbidity, s);
    out.FogDensity = Lerp(a.FogDensity, b.FogDensity, s);
    out.FogHeightFalloff = Lerp(a.FogHeightFalloff, b.FogHeightFalloff, s);
    for (int i = 0; i < 3; ++i) {
        out.FogColor[i] = Lerp(a.FogColor[i], b.FogColor[i], s);
        out.WindDirection[i] = Lerp(a.WindDirection[i], b.WindDirection[i], s);
    }
    const float lenSq = out.WindDirection[0] * out.WindDirection[0] +
                        out.WindDirection[1] * out.WindDirection[1] +
                        out.WindDirection[2] * out.WindDirection[2];
    if (lenSq > 1e-6f) {
        const float inv = 1.0f / std::sqrt(lenSq);
        out.WindDirection[0] *= inv;
        out.WindDirection[1] *= inv;
        out.WindDirection[2] *= inv;
    } else {
        out.WindDirection[0] = 1.0f; out.WindDirection[1] = 0.0f; out.WindDirection[2] = 0.0f;
    }
    out.WindBaseSpeed = Lerp(a.WindBaseSpeed, b.WindBaseSpeed, s);
    out.WindGustStrength = Lerp(a.WindGustStrength, b.WindGustStrength, s);
    out.WindGustFrequency = Lerp(a.WindGustFrequency, b.WindGustFrequency, s);
    out.WindTurbulenceStrength = Lerp(a.WindTurbulenceStrength, b.WindTurbulenceStrength, s);
    out.RainIntensity = Lerp(a.RainIntensity, b.RainIntensity, s);
    out.SnowIntensity = Lerp(a.SnowIntensity, b.SnowIntensity, s);
    out.LightningProbability = Lerp(a.LightningProbability, b.LightningProbability, s);
    for (int i = 0; i < 4; ++i) {
        out.WeatherTint[i] = Lerp(a.WeatherTint[i], b.WeatherTint[i], s);
    }
}

} // namespace

float Smoothstep01(float x) noexcept {
    const float c = std::clamp(x, 0.0f, 1.0f);
    return c * c * (3.0f - 2.0f * c);
}

float NextRand01(std::uint32_t& state) noexcept {
    // Deterministic xorshift32 (identical across platforms for M63 net sync).
    std::uint32_t x = (state == 0u) ? 0x6d2b79f5u : state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return static_cast<float>(x & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

const char* PresetName(PresetKind kind) noexcept {
    switch (kind) {
        case PresetKind::Clear:        return "Clear";
        case PresetKind::PartlyCloudy: return "PartlyCloudy";
        case PresetKind::Overcast:     return "Overcast";
        case PresetKind::LightRain:    return "LightRain";
        case PresetKind::Storm:        return "Storm";
        case PresetKind::Snow:         return "Snow";
        case PresetKind::Blizzard:     return "Blizzard";
        case PresetKind::DenseFog:     return "DenseFog";
        default:                       return "Clear";
    }
}

bool ParsePresetName(const std::string& name, PresetKind& outKind) noexcept {
    for (std::uint32_t i = 0u; i < kPresetCount; ++i) {
        const auto k = static_cast<PresetKind>(i);
        if (name == PresetName(k)) { outKind = k; return true; }
    }
    return false;
}

PresetParams GetPresetParams(PresetKind kind) noexcept {
    PresetParams p{};
    switch (kind) {
        case PresetKind::Clear:
            p.CloudCoverage = 0.18f; p.CloudDensity = 0.025f; p.AtmosphericTurbidity = 0.95f;
            p.FogDensity = 0.004f; p.WindBaseSpeed = 1.8f; p.WindGustStrength = 0.8f;
            break;
        case PresetKind::PartlyCloudy:
            p.CloudCoverage = 0.45f; p.CloudDensity = 0.042f; p.AtmosphericTurbidity = 1.05f;
            p.FogDensity = 0.008f; p.WindBaseSpeed = 3.2f; p.WindGustStrength = 1.4f;
            break;
        case PresetKind::Overcast:
            p.CloudCoverage = 0.82f; p.CloudDensity = 0.068f; p.AtmosphericTurbidity = 1.45f;
            p.FogDensity = 0.015f; p.FogColor[0] = 0.65f; p.FogColor[1] = 0.70f; p.FogColor[2] = 0.76f;
            p.WindBaseSpeed = 4.5f; p.WindGustStrength = 2.0f;
            p.WeatherTint[0] = 0.88f; p.WeatherTint[1] = 0.90f; p.WeatherTint[2] = 0.94f;
            break;
        case PresetKind::LightRain:
            p.CloudCoverage = 0.85f; p.CloudDensity = 0.075f; p.AtmosphericTurbidity = 1.65f;
            p.FogDensity = 0.022f; p.FogColor[0] = 0.56f; p.FogColor[1] = 0.62f; p.FogColor[2] = 0.70f;
            p.WindBaseSpeed = 5.5f; p.WindGustStrength = 2.8f; p.WindTurbulenceStrength = 0.60f;
            p.RainIntensity = 0.42f; p.WetnessTarget = 0.75f; p.PuddleTarget = 0.45f;
            p.WeatherTint[0] = 0.80f; p.WeatherTint[1] = 0.84f; p.WeatherTint[2] = 0.90f;
            break;
        case PresetKind::Storm:
            p.CloudCoverage = 0.96f; p.CloudDensity = 0.115f; p.AtmosphericTurbidity = 2.25f;
            p.FogDensity = 0.036f; p.FogColor[0] = 0.36f; p.FogColor[1] = 0.40f; p.FogColor[2] = 0.48f;
            p.WindBaseSpeed = 12.5f; p.WindGustStrength = 8.0f; p.WindGustFrequency = 0.45f; p.WindTurbulenceStrength = 1.25f;
            p.RainIntensity = 1.0f; p.WetnessTarget = 1.0f; p.WetnessAccumRate = 0.35f; p.PuddleTarget = 0.95f;
            p.LightningProbability = 0.85f;
            p.WeatherTint[0] = 0.62f; p.WeatherTint[1] = 0.67f; p.WeatherTint[2] = 0.76f;
            break;
        case PresetKind::Snow:
            p.CloudCoverage = 0.78f; p.CloudDensity = 0.062f; p.AtmosphericTurbidity = 1.35f;
            p.FogDensity = 0.025f; p.FogColor[0] = 0.84f; p.FogColor[1] = 0.88f; p.FogColor[2] = 0.94f;
            p.WindBaseSpeed = 3.5f; p.WindGustStrength = 1.6f;
            p.SnowIntensity = 0.55f; p.SnowTarget = 0.70f; p.SnowAccumRate = 0.10f;
            p.WeatherTint[0] = 0.90f; p.WeatherTint[1] = 0.94f; p.WeatherTint[2] = 1.0f;
            break;
        case PresetKind::Blizzard:
            p.CloudCoverage = 0.95f; p.CloudDensity = 0.105f; p.AtmosphericTurbidity = 2.40f;
            p.FogDensity = 0.065f; p.FogColor[0] = 0.78f; p.FogColor[1] = 0.83f; p.FogColor[2] = 0.90f;
            p.WindBaseSpeed = 15.0f; p.WindGustStrength = 9.5f; p.WindGustFrequency = 0.55f; p.WindTurbulenceStrength = 1.4f;
            p.SnowIntensity = 1.0f; p.SnowTarget = 1.0f; p.SnowAccumRate = 0.25f;
            p.WeatherTint[0] = 0.82f; p.WeatherTint[1] = 0.88f; p.WeatherTint[2] = 0.98f;
            break;
        case PresetKind::DenseFog:
            p.CloudCoverage = 0.70f; p.CloudDensity = 0.055f; p.AtmosphericTurbidity = 2.10f;
            p.FogDensity = 0.095f; p.FogHeightFalloff = 0.06f; p.FogColor[0] = 0.72f; p.FogColor[1] = 0.76f; p.FogColor[2] = 0.80f;
            p.WindBaseSpeed = 0.9f; p.WindGustStrength = 0.3f; p.WetnessTarget = 0.20f;
            p.WeatherTint[0] = 0.85f; p.WeatherTint[1] = 0.87f; p.WeatherTint[2] = 0.89f;
            break;
        default: break;
    }
    return p;
}

void EvaluateSunMoon(float timeOfDayHours, float latitudeDeg, std::uint32_t dayOfYear, WeatherSnapshot& out) noexcept {
    float hours = std::fmod(timeOfDayHours, 24.0f);
    if (hours < 0.0f) hours += 24.0f;
    const float latRad = std::clamp(latitudeDeg, -89.0f, 89.0f) * kDegToRad;
    const float day = static_cast<float>(std::clamp<std::uint32_t>(dayOfYear, 1u, 366u));
    const float declRad = 23.44f * kDegToRad * std::sin(2.0f * kPi * (284.0f + day) / 365.0f);
    const float hourAngleRad = (hours - 12.0f) * 15.0f * kDegToRad;
    const float sinEl = std::clamp(
        std::sin(latRad) * std::sin(declRad) + std::cos(latRad) * std::cos(declRad) * std::cos(hourAngleRad),
        -1.0f, 1.0f);
    const float elRad = std::asin(sinEl);
    const float cosEl = std::max(std::cos(elRad), 1e-4f);
    const float sinAz = -std::cos(declRad) * std::sin(hourAngleRad) / cosEl;
    const float cosAz = (std::sin(declRad) - std::sin(latRad) * sinEl) / (std::max(std::cos(latRad), 1e-4f) * cosEl);
    float azDeg = std::atan2(sinAz, cosAz) * kRadToDeg;
    if (azDeg < 0.0f) azDeg += 360.0f;

    out.SunAzimuthDeg = azDeg;
    out.SunElevationDeg = elRad * kRadToDeg;
    out.SunIntensityScale = Smoothstep01((out.SunElevationDeg + 6.0f) / 22.0f);
    out.SunTemperatureK = 2400.0f + (6500.0f - 2400.0f) * Smoothstep01(out.SunElevationDeg / 28.0f);
}

void StepController(WeatherControllerData& ctrl, float dt) {
    if (!ctrl.Enabled || dt < 0.0f) return;

    // 1. Fixed-tick Time-of-Day clock.
    if (dt > 0.0f) {
        ctrl.TimeOfDayHours = std::fmod(ctrl.TimeOfDayHours + (dt * ctrl.TimeScale) / 3600.0f, 24.0f);
        if (ctrl.TimeOfDayHours < 0.0f) ctrl.TimeOfDayHours += 24.0f;
    }

    // 2. Deterministic Forecast Scheduler.
    if (ctrl.Mode != ForecastMode::Locked && ctrl.BlendAlpha >= 1.0f) {
        ctrl.ForecastTimerSec += dt;
        if (ctrl.ForecastTimerSec >= std::max(1.0f, ctrl.ForecastHoldSec)) {
            ctrl.ForecastTimerSec = 0.0f;
            if (ctrl.Mode == ForecastMode::Cycle) {
                const auto next = static_cast<PresetKind>((static_cast<std::uint32_t>(ctrl.TargetPreset) + 1u) % kPresetCount);
                ctrl.ActivePreset = ctrl.TargetPreset;
                ctrl.TargetPreset = next;
            } else {
                const auto next = static_cast<PresetKind>(static_cast<std::uint32_t>(NextRand01(ctrl.RngState) * kPresetCount) % kPresetCount);
                ctrl.ActivePreset = ctrl.TargetPreset;
                ctrl.TargetPreset = next;
            }
            ctrl.BlendAlpha = 0.0f;
        }
    }

    // 3. Preset Transition Crossfade.
    if (ctrl.BlendAlpha < 1.0f) {
        const float dur = std::max(0.01f, ctrl.TransitionSeconds);
        ctrl.BlendAlpha = std::min(1.0f, ctrl.BlendAlpha + dt / dur);
        if (ctrl.BlendAlpha >= 1.0f) {
            ctrl.ActivePreset = ctrl.TargetPreset;
        }
    }

    const PresetParams a = GetPresetParams(ctrl.ActivePreset);
    const PresetParams b = GetPresetParams(ctrl.TargetPreset);
    ApplyBlend(a, b, ctrl.BlendAlpha, ctrl.Snapshot);
    ctrl.Snapshot.ActivePreset = ctrl.ActivePreset;
    ctrl.Snapshot.TargetPreset = ctrl.TargetPreset;
    ctrl.Snapshot.TimeOfDayHours = ctrl.TimeOfDayHours;
    ctrl.Snapshot.BlendAlpha = ctrl.BlendAlpha;
    EvaluateSunMoon(ctrl.TimeOfDayHours, ctrl.LatitudeDeg, ctrl.DayOfYear, ctrl.Snapshot);

    // 4. Surface Wetness, Puddle & Snow accumulation/drying.
    const float s = Smoothstep01(ctrl.BlendAlpha);
    const float targetWet = Lerp(a.WetnessTarget, b.WetnessTarget, s);
    const float wetRate = (targetWet >= ctrl.Wetness) ? Lerp(a.WetnessAccumRate, b.WetnessAccumRate, s)
                                                      : Lerp(a.WetnessDryRate, b.WetnessDryRate, s);
    ctrl.Wetness = MoveToward(ctrl.Wetness, targetWet, wetRate * dt);
    const float targetPuddle = Lerp(a.PuddleTarget, b.PuddleTarget, s);
    ctrl.PuddleAmount = MoveToward(ctrl.PuddleAmount, targetPuddle, wetRate * 0.7f * dt);

    const float targetSnow = Lerp(a.SnowTarget, b.SnowTarget, s);
    const float snowRate = (targetSnow >= ctrl.SnowCoverage) ? Lerp(a.SnowAccumRate, b.SnowAccumRate, s)
                                                             : Lerp(a.SnowMeltRate, b.SnowMeltRate, s);
    ctrl.SnowCoverage = MoveToward(ctrl.SnowCoverage, targetSnow, snowRate * dt);

    if (ctrl.LightningFlash > 0.0f) {
        ctrl.LightningFlash = std::max(0.0f, ctrl.LightningFlash - dt * 4.0f);
    }

    ctrl.Snapshot.Wetness = ctrl.Wetness;
    ctrl.Snapshot.PuddleAmount = ctrl.PuddleAmount;
    ctrl.Snapshot.SnowCoverage = ctrl.SnowCoverage;
    ctrl.Snapshot.ShelterFactor = ctrl.ShelterFactor;
    ctrl.Snapshot.LightningFlash = ctrl.LightningFlash;
}

void PushControllerToEngine(const WeatherControllerData& ctrl, bool emitEvent, bool isLightning) {
    if (!EnvService || Owner == 0u || ctrl.SceneId == 0u) return;
    const auto& s = ctrl.Snapshot;

    if (EnvService->SetWeatherWindOverride) {
        Kite::SDK::WeatherWindOverridePOD wind{};
        wind.StructSize = sizeof(wind);
        wind.Version = Kite::SDK::Version;
        wind.Direction[0] = s.WindDirection[0];
        wind.Direction[1] = s.WindDirection[1];
        wind.Direction[2] = s.WindDirection[2];
        wind.BaseSpeed = s.WindBaseSpeed;
        wind.GustStrength = s.WindGustStrength;
        wind.GustFrequency = s.WindGustFrequency;
        wind.TurbulenceStrength = s.WindTurbulenceStrength;
        wind.TurbulenceFrequency = 0.75f;
        wind.Enabled = ctrl.Enabled;
        (void)EnvService->SetWeatherWindOverride(EnvService->User, Owner, ctrl.SceneId, &wind);
    }
    if (EnvService->StructSize >= sizeof(Kite::SDK::EnvironmentService)) {
        if (EnvService->SetSkyAndSunOverride) {
            Kite::SDK::WeatherSkyAndSunOverridePOD sky{};
            sky.StructSize = sizeof(sky);
            sky.Version = Kite::SDK::Version;
            sky.SunAzimuthDeg = s.SunAzimuthDeg;
            sky.SunElevationDeg = s.SunElevationDeg;
            sky.SunIntensityScale = s.SunIntensityScale;
            sky.SunTemperatureK = s.SunTemperatureK;
            sky.AtmosphericWeatherTurbidity = s.AtmosphericTurbidity;
            sky.UseTemperature = 1u;
            sky.Enabled = ctrl.Enabled;
            (void)EnvService->SetSkyAndSunOverride(EnvService->User, Owner, ctrl.SceneId, &sky);
        }
        if (EnvService->SetCloudOverride) {
            Kite::SDK::WeatherCloudOverridePOD cl{};
            cl.StructSize = sizeof(cl);
            cl.Version = Kite::SDK::Version;
            cl.Coverage = s.CloudCoverage;
            cl.Density = s.CloudDensity;
            cl.DetailErosion = s.CloudDetailErosion;
            cl.WindSpeedScale = s.CloudWindSpeedScale;
            cl.Enabled = ctrl.Enabled;
            (void)EnvService->SetCloudOverride(EnvService->User, Owner, ctrl.SceneId, &cl);
        }
        if (EnvService->SetFogOverride) {
            Kite::SDK::WeatherFogOverridePOD fg{};
            fg.StructSize = sizeof(fg);
            fg.Version = Kite::SDK::Version;
            fg.Density = s.FogDensity;
            fg.HeightFalloff = s.FogHeightFalloff;
            fg.Color[0] = s.FogColor[0];
            fg.Color[1] = s.FogColor[1];
            fg.Color[2] = s.FogColor[2];
            fg.Intensity = 1.0f;
            fg.Enabled = ctrl.Enabled;
            (void)EnvService->SetFogOverride(EnvService->User, Owner, ctrl.SceneId, &fg);
        }
        if (EnvService->SetWeatherMaterialParams) {
            Kite::SDK::WeatherMaterialParamsPOD mp{};
            mp.StructSize = sizeof(mp);
            mp.Version = Kite::SDK::Version;
            mp.Wetness = s.Wetness * (1.0f - s.ShelterFactor);
            mp.PuddleAmount = s.PuddleAmount * (1.0f - s.ShelterFactor);
            mp.SnowCoverage = s.SnowCoverage * (1.0f - s.ShelterFactor);
            mp.RainRippleStrength = s.RainIntensity * (1.0f - s.ShelterFactor);
            mp.RainIntensity = s.RainIntensity;
            mp.WindSpeed = s.WindBaseSpeed;
            mp.WeatherTint[0] = s.WeatherTint[0];
            mp.WeatherTint[1] = s.WeatherTint[1];
            mp.WeatherTint[2] = s.WeatherTint[2];
            mp.WeatherTint[3] = s.WeatherTint[3];
            mp.Enabled = ctrl.Enabled;
            (void)EnvService->SetWeatherMaterialParams(EnvService->User, Owner, ctrl.SceneId, &mp);
        }
        if (EnvService->SetPrecipitationState) {
            Kite::SDK::WeatherPrecipitationStatePOD pr{};
            pr.StructSize = sizeof(pr);
            pr.Version = Kite::SDK::Version;
            pr.RainIntensity = s.RainIntensity;
            pr.SnowIntensity = s.SnowIntensity;
            pr.DropletScale = 1.0f;
            pr.ShelterFactor = s.ShelterFactor;
            pr.VfxAssetPath = ctrl.PrecipitationVfxPath.empty() ? nullptr : ctrl.PrecipitationVfxPath.c_str();
            pr.Enabled = ctrl.Enabled;
            (void)EnvService->SetPrecipitationState(EnvService->User, Owner, ctrl.SceneId, &pr);
        }
        if (EnvService->SetWeatherAudioState) {
            Kite::SDK::WeatherAudioStatePOD au{};
            au.StructSize = sizeof(au);
            au.Version = Kite::SDK::Version;
            au.RainGain = s.RainIntensity * (1.0f - 0.65f * s.ShelterFactor);
            au.WindGain = std::clamp(s.WindBaseSpeed / 15.0f, 0.0f, 1.0f) * (1.0f - 0.45f * s.ShelterFactor);
            au.ShelterFactor = s.ShelterFactor;
            au.RainSoundCuePath = ctrl.RainSoundCuePath.empty() ? nullptr : ctrl.RainSoundCuePath.c_str();
            au.WindSoundCuePath = ctrl.WindSoundCuePath.empty() ? nullptr : ctrl.WindSoundCuePath.c_str();
            au.AmbienceSnapshotName = (s.ShelterFactor > 0.5f) ? "IndoorSheltered" : "Gameplay";
            au.Enabled = ctrl.Enabled;
            (void)EnvService->SetWeatherAudioState(EnvService->User, Owner, ctrl.SceneId, &au);
        }
    }

    if (emitEvent && BusService && BusService->PublishPluginEvent) {
        Kite::SDK::Contracts::WeatherStateChangedEventV1 evt{};
        evt.StructSize = sizeof(evt);
        evt.Version = Kite::SDK::Version;
        evt.SceneId = ctrl.SceneId;
        evt.ActivePreset = static_cast<std::uint32_t>(ctrl.ActivePreset);
        evt.TargetPreset = static_cast<std::uint32_t>(ctrl.TargetPreset);
        evt.TimeOfDayHours = s.TimeOfDayHours;
        evt.RainIntensity = s.RainIntensity;
        evt.SnowIntensity = s.SnowIntensity;
        evt.WindSpeed = s.WindBaseSpeed;
        evt.LightningFlash = s.LightningFlash;
        evt.IsLightningStrike = isLightning ? 1u : 0u;
        (void)BusService->PublishPluginEvent(
            BusService->User, Owner, ctrl.SceneId,
            Kite::SDK::Contracts::kWeatherStateChangedTopic, &evt, sizeof(evt));
    }
}

std::string ReadStringField(const std::string& text, const char* key, const std::string& fallback) {
    const std::string prefix = std::string(key) + "=";
    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(pos, end - pos);
        if (line.rfind(prefix, 0) == 0) {
            std::string val = line.substr(prefix.size());
            while (!val.empty() && (val.back() == '\r' || val.back() == ' ')) val.pop_back();
            return val;
        }
        pos = end + 1;
    }
    return fallback;
}

float ReadFloatField(const std::string& text, const char* key, float fallback) {
    const std::string s = ReadStringField(text, key);
    if (s.empty()) return fallback;
    char* endp = nullptr;
    const float v = std::strtof(s.c_str(), &endp);
    return (endp != s.c_str() && std::isfinite(v)) ? v : fallback;
}

std::int32_t ReadIntField(const std::string& text, const char* key, std::int32_t fallback) {
    const std::string s = ReadStringField(text, key);
    if (s.empty()) return fallback;
    char* endp = nullptr;
    const long v = std::strtol(s.c_str(), &endp, 10);
    return (endp != s.c_str()) ? static_cast<std::int32_t>(v) : fallback;
}

std::uint32_t ReadUIntField(const std::string& text, const char* key, std::uint32_t fallback) {
    const std::string s = ReadStringField(text, key);
    if (s.empty()) return fallback;
    char* endp = nullptr;
    const unsigned long v = std::strtoul(s.c_str(), &endp, 10);
    return (endp != s.c_str()) ? static_cast<std::uint32_t>(v) : fallback;
}

void ReadFloat3Field(const std::string& text, const char* key, float out3[3]) {
    const std::string s = ReadStringField(text, key);
    if (s.empty()) return;
    float a = out3[0], b = out3[1], c = out3[2];
    if (std::sscanf(s.c_str(), "%f,%f,%f", &a, &b, &c) == 3 &&
        std::isfinite(a) && std::isfinite(b) && std::isfinite(c)) {
        out3[0] = a; out3[1] = b; out3[2] = c;
    }
}

void AppendText(Kite::SDK::TextSink sink, void* sinkUser, const std::string& line) {
    if (sink && !line.empty()) {
        (void)sink(sinkUser, line.data(), static_cast<std::uint32_t>(line.size()));
    }
}

} // namespace KiteWeather::Runtime
