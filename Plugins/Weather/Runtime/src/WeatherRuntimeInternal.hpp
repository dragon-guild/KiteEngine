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
#include <Kite/Contracts/WorldPluginContracts.hpp>
#include <KiteWeather/WeatherRuntimeTypes.hpp>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace KiteWeather::Runtime {

struct SceneEntityKey {
    std::uint64_t Scene = 0u;
    std::uint64_t Entity = 0u;
    bool operator==(const SceneEntityKey&) const = default;
};

struct SceneEntityKeyHash {
    std::size_t operator()(const SceneEntityKey& k) const noexcept {
        return std::hash<std::uint64_t>{}(k.Scene) ^ (std::hash<std::uint64_t>{}(k.Entity) * 0x9e3779b97f4a7c15ull);
    }
};

struct PresetParams {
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
    float WetnessTarget = 0.0f;
    float WetnessAccumRate = 0.15f;
    float WetnessDryRate = 0.04f;
    float PuddleTarget = 0.0f;
    float SnowTarget = 0.0f;
    float SnowAccumRate = 0.05f;
    float SnowMeltRate = 0.02f;
    float LightningProbability = 0.0f;
    float WeatherTint[4]{ 1.0f, 1.0f, 1.0f, 1.0f };
};

struct WeatherControllerData {
    std::uint64_t SceneId = 0u;
    std::uint64_t EntityId = 0u;
    float TimeOfDayHours = 12.0f;
    float TimeScale = 60.0f; // 60 = 1 real sec = 1 sim minute
    float LatitudeDeg = 35.0f;
    std::uint32_t DayOfYear = 172u;
    PresetKind ActivePreset = PresetKind::Clear;
    PresetKind TargetPreset = PresetKind::Clear;
    ForecastMode Mode = ForecastMode::Locked;
    std::uint32_t ForecastSeed = 1337u;
    float ForecastHoldSec = 90.0f;
    float ForecastTimerSec = 0.0f;
    float TransitionSeconds = 8.0f;
    float BlendAlpha = 1.0f;
    std::int32_t Priority = 0;
    std::uint8_t Enabled = 1u;
    std::string ProfilePath;
    std::string TargetProfilePath;
    std::string RainSoundCuePath;
    std::string WindSoundCuePath;
    std::string ThunderSoundCuePath;
    std::string PrecipitationVfxPath;
    std::uint32_t RngState = 1337u;
    WeatherSnapshot Snapshot{};
    float Wetness = 0.0f;
    float PuddleAmount = 0.0f;
    float SnowCoverage = 0.0f;
    float LightningFlash = 0.0f;
    float ShelterFactor = 0.0f;
    std::uint64_t LastUpdatedTick = 0u;
};

struct WeatherVolumeData {
    std::uint64_t SceneId = 0u;
    std::uint64_t EntityId = 0u;
    VolumeShape Shape = VolumeShape::Box;
    float HalfExtents[3]{ 10.0f, 5.0f, 10.0f };
    float Radius = 10.0f;
    float FadeDistance = 2.0f;
    std::int32_t Priority = 0;
    std::uint8_t ShelterMode = 0u;
    float OcclusionFactor = 1.0f;
    std::uint8_t HasPresetOverride = 0u;
    PresetKind OverridePreset = PresetKind::Clear;
    std::uint8_t Enabled = 1u;
    std::string OverrideProfilePath;
    float CachedCenter[3]{ 0.0f, 0.0f, 0.0f };
};

struct LightningEmitterData {
    std::uint64_t SceneId = 0u;
    std::uint64_t EntityId = 0u;
    float MinIntervalSec = 4.0f;
    float MaxIntervalSec = 12.0f;
    float MinDistanceMeters = 120.0f;
    float MaxDistanceMeters = 900.0f;
    float FlashIntensity = 3.5f;
    float FlashDecaySec = 0.35f;
    float TimerSec = 4.0f;
    std::uint32_t RngState = 4242u;
    std::uint8_t Enabled = 1u;
    std::uint8_t PendingManualStrike = 0u;
    std::string ThunderSoundCuePath;
};

extern const Kite::SDK::RuntimeServices* Services;
extern const Kite::SDK::EnvironmentService* EnvService;
extern const Kite::SDK::PluginBusService* BusService;
extern const Kite::SDK::AssetIOService* AssetIOService;
extern std::uint64_t Owner;
extern bool DebugOverlayEnabled;

extern std::unordered_map<SceneEntityKey, WeatherControllerData*, SceneEntityKeyHash> Controllers;
extern std::unordered_map<SceneEntityKey, WeatherVolumeData*, SceneEntityKeyHash> Volumes;
extern std::unordered_map<SceneEntityKey, LightningEmitterData*, SceneEntityKeyHash> LightningEmitters;
extern std::uint32_t TotalLightningStrikes;

PresetParams GetPresetParams(PresetKind kind) noexcept;
const char* PresetName(PresetKind kind) noexcept;
bool ParsePresetName(const std::string& name, PresetKind& outKind) noexcept;
float Smoothstep01(float x) noexcept;
float NextRand01(std::uint32_t& state) noexcept;

void EvaluateSunMoon(float timeOfDayHours, float latitudeDeg, std::uint32_t dayOfYear, WeatherSnapshot& out) noexcept;
void StepController(WeatherControllerData& ctrl, float dt);
void PushControllerToEngine(const WeatherControllerData& ctrl, bool emitEvent, bool isLightning);

WeatherControllerData* FindPrimaryController(std::uint64_t sceneId);
bool EvaluateShelterAt(std::uint64_t sceneId, const float pos3[3], float& outShelterFactor);
bool EvaluateStateAt(std::uint64_t sceneId, const float pos3[3], WeatherSnapshot& outSnapshot);
void StepLightningEmitter(LightningEmitterData& emitter, float dt);
void TriggerLightningStrike(std::uint64_t sceneId, const LightningEmitterData* emitterOpt);

void RegisterControllerComponent(Kite::SDK::ComponentType& outType);
void RegisterVolumeComponent(Kite::SDK::ComponentType& outType);
void RegisterLightningComponent(Kite::SDK::ComponentType& outType);

void RegisterWeatherBusInterface();
void UnregisterWeatherBusInterface();

// Minimal key-value serialization helpers (zero Engine/Scene headers).
std::string ReadStringField(const std::string& text, const char* key, const std::string& fallback = {});
float ReadFloatField(const std::string& text, const char* key, float fallback);
std::int32_t ReadIntField(const std::string& text, const char* key, std::int32_t fallback);
std::uint32_t ReadUIntField(const std::string& text, const char* key, std::uint32_t fallback);
void ReadFloat3Field(const std::string& text, const char* key, float out3[3]);
void AppendText(Kite::SDK::TextSink sink, void* sinkUser, const std::string& line);

} // namespace KiteWeather::Runtime
