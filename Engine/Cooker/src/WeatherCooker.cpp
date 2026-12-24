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

#include <Kite/SectionedBinaryContainer.hpp>
#include <Kite/WeatherCooker.hpp>

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <span>
#include <sstream>
#include <unordered_set>

namespace Kite {
    namespace {

        std::string TrimAscii(std::string_view sv) {
            size_t a = 0u;
            while (a < sv.size() && std::isspace(static_cast<unsigned char>(sv[a]))) ++a;
            size_t b = sv.size();
            while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1u]))) --b;
            return std::string(sv.substr(a, b - a));
        }

        bool ParseKeyValue(std::string_view line, std::string& outKey, std::string& outVal) {
            const size_t eq = line.find('=');
            if (eq == std::string_view::npos) return false;
            outKey = TrimAscii(line.substr(0u, eq));
            outVal = TrimAscii(line.substr(eq + 1u));
            return !outKey.empty();
        }

        void ParseFloat3(const std::string& text, float outVec[3]) {
            float parsed[3]{ outVec[0], outVec[1], outVec[2] };
            size_t start = 0u;
            for (int i = 0; i < 3 && start < text.size(); ++i) {
                const size_t comma = text.find(',', start);
                const std::string tok = (comma == std::string::npos)
                    ? text.substr(start)
                    : text.substr(start, comma - start);
                parsed[i] = std::strtof(tok.c_str(), nullptr);
                if (comma == std::string::npos) break;
                start = comma + 1u;
            }
            outVec[0] = parsed[0];
            outVec[1] = parsed[1];
            outVec[2] = parsed[2];
        }

        void AddUniqueNonEmpty(std::vector<std::string>& out,
                               std::unordered_set<std::string>& seen,
                               const std::string& value) {
            if (!value.empty() && seen.insert(value).second) {
                out.push_back(value);
            }
        }

    } // namespace

    SHA256Digest WeatherCooker::ComputeWeatherProfileProductKey(std::string_view normalizedText,
                                                                const SHA256Digest& profileHash) {
        SHA256Hasher hasher;
        hasher.Update("KiteWeatherCooker-WTHR-v1", 25u);
        hasher.Update(profileHash.Bytes.data(), profileHash.Bytes.size());
        hasher.Update(normalizedText.data(), normalizedText.size());
        return hasher.Finalize();
    }

    bool WeatherCooker::CookWeatherProfileTextToBinary(std::string_view text,
                                                       const SHA256Digest& productKey,
                                                       std::vector<uint8_t>& outBytes,
                                                       std::string& outError) {
        outBytes.clear();
        WeatherProfileData profile{};
        if (!WeatherProfileCodec::ParseText(text, profile, &outError)) {
            return false;
        }
        if (!WeatherProfileCodec::Validate(profile, &outError)) {
            return false;
        }
        std::vector<uint8_t> rawBytes;
        if (!WeatherProfileCodec::EncodeBinary(profile, rawBytes, &outError)) {
            return false;
        }
        SectionedBinaryReader reader;
        if (!reader.Parse(std::span<const uint8_t>(rawBytes.data(), rawBytes.size()), "WTHR", &outError)) {
            return false;
        }
        std::span<const uint8_t> secData;
        if (reader.ReadSection("DATA", WeatherProfileCodec::kBinaryVersion, secData, &outError) !=
            SectionedBinaryReader::SectionReadStatus::Ok) {
            return false;
        }
        SectionedBinaryWriter::SectionInput sec{};
        std::memcpy(sec.FourCC, "DATA", 4u);
        sec.SchemaVersion = WeatherProfileCodec::kBinaryVersion;
        sec.Flags = KTDC_SECTION_MANDATORY;
        sec.Data.assign(secData.begin(), secData.end());
        return SectionedBinaryWriter::Serialize("WTHR", productKey, { sec }, outBytes, 0u, &outError);
    }

    std::vector<std::string> WeatherCooker::CollectReferencedAssetPaths(const WeatherProfileData& profile) {
        std::vector<std::string> result;
        std::unordered_set<std::string> seen;
        AddUniqueNonEmpty(result, seen, profile.RainSoundCuePath);
        AddUniqueNonEmpty(result, seen, profile.WindSoundCuePath);
        AddUniqueNonEmpty(result, seen, profile.ThunderSoundCuePath);
        AddUniqueNonEmpty(result, seen, profile.PrecipitationVfxPath);
        return result;
    }

    bool WeatherCooker::ParsePassiveControllerPayload(std::string_view payload,
                                                        ParsedPassiveWeatherController& outData) {
        outData = {};
        std::istringstream in{ std::string(payload) };
        std::string line;
        bool sawAny = false;
        while (std::getline(in, line)) {
            std::string k, v;
            if (!ParseKeyValue(line, k, v)) continue;
            sawAny = true;
            if (k == "TimeOfDay") outData.TimeOfDayHours = std::strtof(v.c_str(), nullptr);
            else if (k == "ActivePreset") outData.ActivePreset = v;
            else if (k == "Priority") outData.Priority = static_cast<int32_t>(std::strtol(v.c_str(), nullptr, 10));
            else if (k == "Enabled") outData.Enabled = (std::strtoul(v.c_str(), nullptr, 10) != 0u);
            else if (k == "ProfilePath") outData.ProfilePath = v;
            else if (k == "RainSoundCue") outData.RainSoundCuePath = v;
            else if (k == "WindSoundCue") outData.WindSoundCuePath = v;
            else if (k == "ThunderSoundCue") outData.ThunderSoundCuePath = v;
            else if (k == "PrecipitationVfx") outData.PrecipitationVfxPath = v;
        }
        return sawAny;
    }

    bool WeatherCooker::ParsePassiveVolumePayload(std::string_view payload,
                                                    ParsedPassiveWeatherVolume& outData) {
        outData = {};
        std::istringstream in{ std::string(payload) };
        std::string line;
        bool sawAny = false;
        while (std::getline(in, line)) {
            std::string k, v;
            if (!ParseKeyValue(line, k, v)) continue;
            sawAny = true;
            if (k == "Shape") outData.Shape = static_cast<uint32_t>(std::strtoul(v.c_str(), nullptr, 10));
            else if (k == "HalfExtents") ParseFloat3(v, outData.HalfExtents);
            else if (k == "Radius") outData.Radius = std::strtof(v.c_str(), nullptr);
            else if (k == "Priority") outData.Priority = static_cast<int32_t>(std::strtol(v.c_str(), nullptr, 10));
            else if (k == "ShelterMode") outData.ShelterMode = (std::strtoul(v.c_str(), nullptr, 10) != 0u);
            else if (k == "Enabled") outData.Enabled = (std::strtoul(v.c_str(), nullptr, 10) != 0u);
            else if (k == "OverrideProfilePath") outData.OverrideProfilePath = v;
        }
        return sawAny;
    }

    bool WeatherCooker::ParsePassiveLightningPayload(std::string_view payload,
                                                       ParsedPassiveLightningEmitter& outData) {
        outData = {};
        std::istringstream in{ std::string(payload) };
        std::string line;
        bool sawAny = false;
        while (std::getline(in, line)) {
            std::string k, v;
            if (!ParseKeyValue(line, k, v)) continue;
            sawAny = true;
            if (k == "MinIntervalSec") outData.MinIntervalSec = std::strtof(v.c_str(), nullptr);
            else if (k == "MaxIntervalSec") outData.MaxIntervalSec = std::strtof(v.c_str(), nullptr);
            else if (k == "Enabled") outData.Enabled = (std::strtoul(v.c_str(), nullptr, 10) != 0u);
            else if (k == "ThunderSoundCue") outData.ThunderSoundCuePath = v;
        }
        return sawAny;
    }

} // namespace Kite
