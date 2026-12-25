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

#include <Kite/AirfoilProfile.hpp>
#include <Kite/CryptoHash.hpp>
#include <Kite/VehicleBlueprint.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    struct VehicleInspectSummary {
        float TotalMassKg = 0.0f;
        glm::vec3 CenterOfMass{ 0.0f };
        uint32_t PartCount = 0u;
        uint32_t SocketLinkCount = 0u;
        uint32_t ShaftLinkCount = 0u;
        uint32_t WireLinkCount = 0u;
        uint32_t PipeLinkCount = 0u;
        std::vector<float> TheoreticalGearSpeedsKmh;
        bool HasAero = false;
        float TotalWingAreaM2 = 0.0f;
        float StaticPitchMargin = 0.0f;
        float EstimatedStallSpeedMps = 0.0f;
        float RotorDiskLoadingKgM2 = 0.0f;
    };

    class VehicleCooker {
    public:
        static SHA256Digest ComputeVehicleBlueprintProductKey(std::string_view normalizedText,
                                                              const SHA256Digest& profileHash);

        static bool CookVehicleBlueprintTextToBinary(std::string_view text,
                                                     const SHA256Digest& productKey,
                                                     std::vector<uint8_t>& outBytes,
                                                     std::string& outError);

        static SHA256Digest ComputeAirfoilProfileProductKey(std::string_view normalizedText,
                                                            const SHA256Digest& profileHash);

        static bool CookAirfoilProfileTextToBinary(std::string_view text,
                                                   const SHA256Digest& productKey,
                                                   std::vector<uint8_t>& outBytes,
                                                   std::string& outError);

        static std::vector<std::string> CollectReferencedAssetPaths(const VehicleBlueprintData& blueprint);

        static VehicleInspectSummary BuildVehicleInspectSummary(const VehicleBlueprintData& blueprint);
    };

} // namespace Kite
