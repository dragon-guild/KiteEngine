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
#include <Kite/SDK/CoreTypes.hpp>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace Kite::SDK {
enum class EnvironmentStatus : std::uint32_t {
    Ok = 0,
    InvalidArgument = 1,
    InvalidScene = 2,
    InactiveScope = 3,
    WrongThread = 4,
    NotReady = 5
};

struct WindSamplePOD {
    float Velocity[3];
    float Direction[3];
    float Speed;
    std::uint32_t Reserved;
};

struct WeatherWindOverridePOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    float Direction[3];
    float BaseSpeed;
    float GustStrength;
    float GustFrequency;
    float TurbulenceStrength;
    float TurbulenceFrequency;
    std::uint8_t Enabled;
    std::uint8_t Reserved[3];
};

// M62 EnvironmentService v2 additive StructSize-tiered POD payloads.
struct WeatherSkyAndSunOverridePOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    float SunAzimuthDeg;
    float SunElevationDeg;
    float SunIntensityScale;
    float SunTemperatureK;
    float AtmosphericWeatherTurbidity;
    std::uint8_t UseTemperature;
    std::uint8_t Enabled;
    std::uint8_t Reserved[2];
};

struct WeatherCloudOverridePOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    float Coverage;
    float Density;
    float DetailErosion;
    float WindSpeedScale;
    std::uint8_t Enabled;
    std::uint8_t Reserved[3];
};

struct WeatherFogOverridePOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    float Density;
    float HeightFalloff;
    float Color[3];
    float Intensity;
    std::uint8_t Enabled;
    std::uint8_t Reserved[3];
};

struct WeatherMaterialParamsPOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    float Wetness;
    float PuddleAmount;
    float SnowCoverage;
    float RainRippleStrength;
    float RainIntensity;
    float WindSpeed;
    float WeatherTint[4];
    std::uint8_t Enabled;
    std::uint8_t Reserved[3];
};

struct WeatherLightningFlashPOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    float Intensity;
    float DecaySeconds;
};

struct WeatherPrecipitationStatePOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    float RainIntensity;
    float SnowIntensity;
    float DropletScale;
    float ShelterFactor;
    const char* VfxAssetPath;
    std::uint8_t Enabled;
    std::uint8_t Reserved[3];
};

struct WeatherAudioStatePOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    float RainGain;
    float WindGain;
    float ShelterFactor;
    const char* RainSoundCuePath;
    const char* WindSoundCuePath;
    const char* AmbienceSnapshotName;
    std::uint8_t Enabled;
    std::uint8_t Reserved[3];
};

struct WeatherSoundCueRequestPOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    const char* SoundCuePath;
    float WorldPosition[3];
    float Gain;
    float DelaySeconds;
    std::uint8_t Spatialized;
    std::uint8_t Reserved[3];
};

struct EnvironmentService {
    std::uint32_t StructSize;
    std::uint32_t Version;
    const char* SdkFingerprint;
    void* User;
    EnvironmentStatus (*SampleWind)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                    const float* worldPos3, std::uint32_t layerMask,
                                    WindSamplePOD* outSample);
    std::uint32_t (*BatchSampleWind)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                       const float* positionsXYZ, float* outVelocitiesXYZ,
                                       std::uint32_t count, std::uint32_t layerMask);
    EnvironmentStatus (*SetWeatherWindOverride)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                const WeatherWindOverridePOD* desc);
    EnvironmentStatus (*ClearWeatherWindOverride)(void* user, std::uint64_t owner, std::uint64_t sceneId);

    // M62 EnvironmentService v2 extensions (preserve v1 prefix layout & SDK::Version == 1).
    EnvironmentStatus (*SetSkyAndSunOverride)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                              const WeatherSkyAndSunOverridePOD* desc);
    EnvironmentStatus (*SetCloudOverride)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                          const WeatherCloudOverridePOD* desc);
    EnvironmentStatus (*SetFogOverride)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                        const WeatherFogOverridePOD* desc);
    EnvironmentStatus (*SetWeatherMaterialParams)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                  const WeatherMaterialParamsPOD* desc);
    EnvironmentStatus (*TriggerLightningFlash)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                               const WeatherLightningFlashPOD* desc);
    EnvironmentStatus (*SetPrecipitationState)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                               const WeatherPrecipitationStatePOD* desc);
    EnvironmentStatus (*SetWeatherAudioState)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                              const WeatherAudioStatePOD* desc);
    EnvironmentStatus (*PlayWeatherSoundCue)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                             const WeatherSoundCueRequestPOD* req);
    EnvironmentStatus (*ClearAllWeatherOverrides)(void* user, std::uint64_t owner, std::uint64_t sceneId);
};

inline constexpr std::uint32_t kEnvironmentServiceV1Size =
    static_cast<std::uint32_t>(offsetof(EnvironmentService, SetSkyAndSunOverride));

static_assert(std::is_standard_layout_v<WindSamplePOD> && std::is_trivially_copyable_v<WindSamplePOD>);
static_assert(std::is_standard_layout_v<WeatherWindOverridePOD> && std::is_trivially_copyable_v<WeatherWindOverridePOD>);
static_assert(std::is_standard_layout_v<WeatherSkyAndSunOverridePOD> && std::is_trivially_copyable_v<WeatherSkyAndSunOverridePOD>);
static_assert(std::is_standard_layout_v<WeatherCloudOverridePOD> && std::is_trivially_copyable_v<WeatherCloudOverridePOD>);
static_assert(std::is_standard_layout_v<WeatherFogOverridePOD> && std::is_trivially_copyable_v<WeatherFogOverridePOD>);
static_assert(std::is_standard_layout_v<WeatherMaterialParamsPOD> && std::is_trivially_copyable_v<WeatherMaterialParamsPOD>);
static_assert(std::is_standard_layout_v<WeatherLightningFlashPOD> && std::is_trivially_copyable_v<WeatherLightningFlashPOD>);
static_assert(std::is_standard_layout_v<WeatherPrecipitationStatePOD> && std::is_trivially_copyable_v<WeatherPrecipitationStatePOD>);
static_assert(std::is_standard_layout_v<WeatherAudioStatePOD> && std::is_trivially_copyable_v<WeatherAudioStatePOD>);
static_assert(std::is_standard_layout_v<WeatherSoundCueRequestPOD> && std::is_trivially_copyable_v<WeatherSoundCueRequestPOD>);
static_assert(std::is_standard_layout_v<EnvironmentService> && std::is_trivially_copyable_v<EnvironmentService>);
} // namespace Kite::SDK
