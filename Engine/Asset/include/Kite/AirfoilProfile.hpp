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

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    enum class AirfoilPresetId : uint8_t {
        Custom = 0,
        NACA_0012 = 1,
        NACA_2412 = 2,
        Clark_Y = 3,
        Delta_Supersonic = 4,
        Rotor_NACA_23012 = 5
    };

    struct AirfoilPolarPoint {
        float AlphaDeg = 0.0f;
        float Cl = 0.0f;
        float Cd = 0.01f;
        float Cm = 0.0f;

        bool operator==(const AirfoilPolarPoint&) const = default;
    };

    struct AirfoilProfileData {
        std::string Name = "NACA_2412";
        uint32_t SchemaVersion = 1u;
        AirfoilPresetId PresetKind = AirfoilPresetId::Custom;
        float StallAngleDeg = 15.0f;
        float FlapClSlope = 1.15f;      // dCl / d(flapRad)
        float MachCrit = 0.72f;         // Critical drag-divergence Mach number
        float ZeroLiftAlphaDeg = 0.0f;
        std::vector<AirfoilPolarPoint> Polars;

        bool operator==(const AirfoilProfileData&) const = default;
    };

    KITE_API const char* AirfoilPresetIdToString(AirfoilPresetId preset) noexcept;
    KITE_API bool AirfoilPresetIdFromString(std::string_view text, AirfoilPresetId& outPreset) noexcept;

    class AirfoilProfileCodec {
    public:
        static constexpr uint32_t kBinaryVersion = 1u;
        static constexpr const char* kContainerFourCC = "AFOL";

        KITE_API static bool Validate(const AirfoilProfileData& data, std::string* outError = nullptr);
        KITE_API static std::string SerializeText(const AirfoilProfileData& data);
        KITE_API static bool ParseText(std::string_view source,
                                       AirfoilProfileData& outData,
                                       std::string* outError = nullptr);
        KITE_API static bool SaveTextFile(const std::filesystem::path& path,
                                          const AirfoilProfileData& data,
                                          std::string* outError = nullptr);
        KITE_API static bool LoadTextFile(const std::filesystem::path& path,
                                          AirfoilProfileData& outData,
                                          std::string* outError = nullptr);
        KITE_API static bool EncodeBinary(const AirfoilProfileData& data,
                                          std::vector<u8>& outBytes,
                                          std::string* outError = nullptr);
        KITE_API static bool DecodeBinary(const u8* bytes,
                                          size_t size,
                                          AirfoilProfileData& outData,
                                          std::string* outError = nullptr);
        KITE_API static bool LoadFromVFS(std::string_view vfsOrPath,
                                         AirfoilProfileData& outData,
                                         std::string* outError = nullptr);
        KITE_API static void EvaluatePolar(const AirfoilProfileData& data,
                                           float alphaDeg,
                                           float mach,
                                           float flapRad,
                                           float& outCl,
                                           float& outCd,
                                           float& outCm) noexcept;
        KITE_API static bool CreateCanonicalPreset(std::string_view presetName,
                                                   AirfoilProfileData& outData) noexcept;
    };

} // namespace Kite
