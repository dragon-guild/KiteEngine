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
#include <Kite/Types.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    enum class WeatherPresetKind : uint32_t {
        Clear = 0,
        PartlyCloudy = 1,
        Overcast = 2,
        LightRain = 3,
        Storm = 4,
        Snow = 5,
        Blizzard = 6,
        DenseFog = 7
    };

    inline constexpr uint32_t kWeatherPresetCount = 8u;

    KITE_API const char* WeatherPresetToString(WeatherPresetKind preset) noexcept;
    KITE_API bool WeatherPresetFromString(std::string_view text, WeatherPresetKind& outPreset) noexcept;

    struct WeatherProfileData {
        std::string Name = "Clear";
        WeatherPresetKind Preset = WeatherPresetKind::Clear;
        float TransitionSeconds = 8.0f;

        // Atmosphere & Clouds
        float CloudCoverage = 0.25f;
        float CloudDensity = 0.03f;
        float CloudDetailErosion = 0.35f;
        float CloudWindSpeedScale = 1.0f;
        float AtmosphericTurbidity = 1.0f;

        // Fog
        float FogDensity = 0.008f;
        float FogHeightFalloff = 0.10f;
        glm::vec3 FogColor{ 0.78f, 0.85f, 0.94f };

        // Wind (M32 WindField override)
        glm::vec3 WindDirection{ 1.0f, 0.0f, 0.0f };
        float WindBaseSpeed = 2.0f;
        float WindGustStrength = 1.0f;
        float WindGustFrequency = 0.20f;
        float WindTurbulenceStrength = 0.35f;

        // Precipitation & Surface Accumulation
        float RainIntensity = 0.0f;
        float SnowIntensity = 0.0f;
        float WetnessTarget = 0.0f;
        float WetnessAccumulateRate = 0.15f;
        float WetnessDryRate = 0.04f;
        float PuddleTarget = 0.0f;
        float SnowTarget = 0.0f;
        float SnowAccumulateRate = 0.05f;
        float SnowMeltRate = 0.02f;

        // Lightning & Tint
        float LightningProbability = 0.0f;
        float LightningMinIntervalSec = 4.0f;
        float LightningMaxIntervalSec = 14.0f;
        glm::vec4 WeatherTint{ 1.0f, 1.0f, 1.0f, 1.0f };

        // Optional Asset References (Audio / VFX)
        std::string RainSoundCuePath;
        std::string WindSoundCuePath;
        std::string ThunderSoundCuePath;
        std::string PrecipitationVfxPath;

        bool operator==(const WeatherProfileData&) const = default;
    };

    struct WeatherAstroSample {
        float SunAzimuthDeg = 45.0f;
        float SunElevationDeg = 45.0f;
        float SunIntensityScale = 1.0f;
        float SunTemperatureK = 6500.0f;
        float MoonAzimuthDeg = 225.0f;
        float MoonElevationDeg = -45.0f;
        float MoonIntensityScale = 0.0f;
        bool IsNight = false;
    };

    class WeatherAstronomicalSolver {
    public:
        // Pure-CPU solar/lunar elevation & azimuth solver from (TimeOfDay [0..24), LatitudeDeg [-90..90], DayOfYear [1..366]).
        KITE_API static WeatherAstroSample EvaluateSunAndMoon(float timeOfDayHours,
                                                              float latitudeDeg = 35.0f,
                                                              uint32_t dayOfYear = 172u) noexcept;
    };

    class WeatherProfilePresets {
    public:
        KITE_API static WeatherProfileData CreatePreset(WeatherPresetKind preset);
        KITE_API static WeatherProfileData BlendWeatherProfiles(const WeatherProfileData& a,
                                                                const WeatherProfileData& b,
                                                                float alpha) noexcept;
    };

    class WeatherProfileCodec {
    public:
        static constexpr uint32_t kBinaryVersion = 1u;

        KITE_API static bool Validate(const WeatherProfileData& data, std::string* outError = nullptr);
        KITE_API static std::string SerializeText(const WeatherProfileData& data);
        KITE_API static bool ParseText(std::string_view source,
                                       WeatherProfileData& outData,
                                       std::string* outError = nullptr);

        KITE_API static bool SaveText(const std::filesystem::path& filepath,
                                      const WeatherProfileData& data,
                                      std::string* outError = nullptr);
        KITE_API static bool LoadText(const std::filesystem::path& filepath,
                                      WeatherProfileData& outData,
                                      std::string* outError = nullptr);

        KITE_API static bool EncodeBinary(const WeatherProfileData& data,
                                          std::vector<u8>& outBytes,
                                          std::string* outError = nullptr);
        KITE_API static bool DecodeBinary(const u8* bytes,
                                          size_t byteCount,
                                          WeatherProfileData& outData,
                                          std::string* outError = nullptr);

        // Transparently loads KTDC WTHR binary or text .kiteasset from VFS or loose disk path.
        KITE_API static bool LoadFromVFS(std::string_view vfsOrPath,
                                         WeatherProfileData& outData,
                                         std::string* outError = nullptr);
    };

} // namespace Kite
