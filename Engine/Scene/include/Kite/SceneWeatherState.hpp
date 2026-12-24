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
#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace Kite {

    struct WeatherSkyAndSunOverride {
        uint64_t OwnerId = 0u;
        bool Enabled = false;
        float SunAzimuthDeg = 45.0f;
        float SunElevationDeg = 50.0f;
        float SunIntensityScale = 1.0f;
        float SunTemperatureK = 6500.0f;
        bool UseTemperature = true;
        float AtmosphericWeatherTurbidity = 1.0f;
    };

    struct WeatherCloudOverride {
        uint64_t OwnerId = 0u;
        bool Enabled = false;
        float Coverage = 0.52f;
        float Density = 0.045f;
        float DetailErosion = 0.35f;
        float WindSpeedScale = 1.0f;
    };

    struct WeatherFogOverride {
        uint64_t OwnerId = 0u;
        bool Enabled = false;
        float Density = 0.02f;
        float HeightFalloff = 0.10f;
        glm::vec3 Color{ 0.8f, 0.85f, 0.9f };
        float Intensity = 1.0f;
    };

    struct WeatherMaterialParams {
        uint64_t OwnerId = 0u;
        bool Enabled = false;
        float Wetness = 0.0f;
        float PuddleAmount = 0.0f;
        float SnowCoverage = 0.0f;
        float RainRippleStrength = 0.0f;
        float RainIntensity = 0.0f;
        float WindSpeed = 0.0f;
        glm::vec4 WeatherTint{ 1.0f, 1.0f, 1.0f, 1.0f };
    };

    struct WeatherPrecipitationState {
        uint64_t OwnerId = 0u;
        bool Enabled = false;
        float RainIntensity = 0.0f;
        float SnowIntensity = 0.0f;
        float DropletScale = 1.0f;
        float ShelterFactor = 0.0f; // 0 = fully exposed, 1 = fully sheltered indoors
        std::string VfxAssetPath;
    };

    struct WeatherAudioState {
        uint64_t OwnerId = 0u;
        bool Enabled = false;
        float RainGain = 0.0f;
        float WindGain = 0.0f;
        float ShelterFactor = 0.0f;
        std::string RainSoundCuePath;
        std::string WindSoundCuePath;
        std::string AmbienceSnapshotName;
    };

    struct PendingWeatherSoundCue {
        uint64_t OwnerId = 0u;
        std::string SoundCuePath;
        glm::vec3 WorldPosition{ 0.0f };
        float Gain = 1.0f;
        float DelayRemainingSec = 0.0f;
        bool Spatialized = true;
    };

    class KITE_API SceneWeatherState {
    public:
        void SetSkyAndSunOverride(const WeatherSkyAndSunOverride& ov);
        void SetCloudOverride(const WeatherCloudOverride& ov);
        void SetFogOverride(const WeatherFogOverride& ov);
        void SetMaterialParams(const WeatherMaterialParams& ov);
        void SetPrecipitationState(const WeatherPrecipitationState& ov);
        void SetAudioState(const WeatherAudioState& ov);

        void TriggerLightningFlash(uint64_t ownerId, float intensity, float decaySeconds);
        void QueueSoundCue(const PendingWeatherSoundCue& cue);

        void ClearOwner(uint64_t ownerId);
        void ClearAll();

        void Step(float dt);
        void PopReadySoundCues(std::vector<PendingWeatherSoundCue>& outReady);
        void SyncToMaterialCollection() const;

        [[nodiscard]] const WeatherSkyAndSunOverride* GetActiveSkyAndSun() const noexcept;
        [[nodiscard]] const WeatherCloudOverride* GetActiveCloud() const noexcept;
        [[nodiscard]] const WeatherFogOverride* GetActiveFog() const noexcept;
        [[nodiscard]] const WeatherMaterialParams* GetActiveMaterialParams() const noexcept;
        [[nodiscard]] const WeatherPrecipitationState* GetActivePrecipitation() const noexcept;
        [[nodiscard]] const WeatherAudioState* GetActiveAudio() const noexcept;
        [[nodiscard]] float GetLightningFlashIntensity() const noexcept { return m_LightningFlash; }
        [[nodiscard]] size_t GetPendingSoundCueCount() const noexcept { return m_PendingCues.size(); }

    private:
        std::vector<WeatherSkyAndSunOverride> m_SkyOverrides;
        std::vector<WeatherCloudOverride> m_CloudOverrides;
        std::vector<WeatherFogOverride> m_FogOverrides;
        std::vector<WeatherMaterialParams> m_MaterialOverrides;
        std::vector<WeatherPrecipitationState> m_PrecipitationOverrides;
        std::vector<WeatherAudioState> m_AudioOverrides;
        std::vector<PendingWeatherSoundCue> m_PendingCues;

        uint64_t m_LightningOwnerId = 0u;
        float m_LightningFlash = 0.0f;
        float m_LightningDecayRate = 4.0f;
    };

} // namespace Kite
