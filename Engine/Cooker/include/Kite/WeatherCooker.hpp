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

#include <Kite/CryptoHash.hpp>
#include <Kite/WeatherProfile.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    // Hex-encoded passive plugin section names matching Plugins/Weather component TypeIds.
    inline constexpr std::string_view kWeatherControllerPassiveSection =
        "KitePlugin_6b6974652e776561746865722f57656174686572436f6e74726f6c6c6572"; // kite.weather/WeatherController
    inline constexpr std::string_view kWeatherVolumePassiveSection =
        "KitePlugin_6b6974652e776561746865722f57656174686572566f6c756d65"; // kite.weather/WeatherVolume
    inline constexpr std::string_view kLightningEmitterPassiveSection =
        "KitePlugin_6b6974652e776561746865722f4c696768746e696e67456d6974746572"; // kite.weather/LightningEmitter

    struct ParsedPassiveWeatherController {
        float TimeOfDayHours = 12.0f;
        std::string ActivePreset = "Clear";
        int32_t Priority = 0;
        bool Enabled = true;
        std::string ProfilePath;
        std::string RainSoundCuePath;
        std::string WindSoundCuePath;
        std::string ThunderSoundCuePath;
        std::string PrecipitationVfxPath;
    };

    struct ParsedPassiveWeatherVolume {
        uint32_t Shape = 0u; // 0 = Box, 1 = Sphere
        float HalfExtents[3]{ 10.0f, 5.0f, 10.0f };
        float Radius = 10.0f;
        int32_t Priority = 0;
        bool ShelterMode = false;
        bool Enabled = true;
        std::string OverrideProfilePath;
    };

    struct ParsedPassiveLightningEmitter {
        float MinIntervalSec = 4.0f;
        float MaxIntervalSec = 12.0f;
        bool Enabled = true;
        std::string ThunderSoundCuePath;
    };

    class WeatherCooker {
    public:
        static SHA256Digest ComputeWeatherProfileProductKey(std::string_view normalizedText,
                                                            const SHA256Digest& profileHash);

        static bool CookWeatherProfileTextToBinary(std::string_view text,
                                                   const SHA256Digest& productKey,
                                                   std::vector<uint8_t>& outBytes,
                                                   std::string& outError);

        static std::vector<std::string> CollectReferencedAssetPaths(const WeatherProfileData& profile);

        static bool ParsePassiveControllerPayload(std::string_view payload,
                                                    ParsedPassiveWeatherController& outData);
        static bool ParsePassiveVolumePayload(std::string_view payload,
                                                ParsedPassiveWeatherVolume& outData);
        static bool ParsePassiveLightningPayload(std::string_view payload,
                                                   ParsedPassiveLightningEmitter& outData);
    };

} // namespace Kite
