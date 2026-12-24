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

#include "WeatherCli.hpp"

#include <Kite/WeatherCooker.hpp>
#include <Kite/WeatherProfile.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace KiteCookerCli {
namespace {

std::string ReadFileText(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::string LowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string Trim(std::string_view sv) {
    std::size_t a = 0u;
    while (a < sv.size() && std::isspace(static_cast<unsigned char>(sv[a]))) ++a;
    std::size_t b = sv.size();
    while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1u]))) --b;
    return std::string(sv.substr(a, b - a));
}

std::string JsonEscape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 4u);
    for (char c : s) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"':  out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

bool HexDecode(std::string_view hex, std::string& out) {
    out.clear();
    if ((hex.size() % 2u) != 0u) return false;
    auto nib = [](char c, std::uint8_t& v) -> bool {
        if (c >= '0' && c <= '9') { v = static_cast<std::uint8_t>(c - '0'); return true; }
        if (c >= 'a' && c <= 'f') { v = static_cast<std::uint8_t>(10 + c - 'a'); return true; }
        if (c >= 'A' && c <= 'F') { v = static_cast<std::uint8_t>(10 + c - 'A'); return true; }
        return false;
    };
    out.reserve(hex.size() / 2u);
    for (std::size_t i = 0u; i < hex.size(); i += 2u) {
        std::uint8_t hi = 0u, lo = 0u;
        if (!nib(hex[i], hi) || !nib(hex[i + 1u], lo)) return false;
        out.push_back(static_cast<char>((hi << 4u) | lo));
    }
    return true;
}

int InspectWeatherProfile(const std::filesystem::path& path, const std::string& text, bool json) {
    Kite::WeatherProfileData profile{};
    std::string err;
    if (!Kite::WeatherProfileCodec::ParseText(text, profile, &err) ||
        !Kite::WeatherProfileCodec::Validate(profile, &err)) {
        if (json) {
            std::cout << "{\"ok\":false,\"file\":\"" << JsonEscape(path.generic_string())
                      << "\",\"error\":\"" << JsonEscape(err) << "\"}\n";
        } else {
            std::cerr << "[weather-inspect] ERROR parsing " << path.string() << ": " << err << "\n";
        }
        return 1;
    }

    std::vector<std::uint8_t> wthrBytes;
    const Kite::SHA256Digest productKey = Kite::WeatherCooker::ComputeWeatherProfileProductKey(text, Kite::SHA256Digest{});
    const bool cooked = Kite::WeatherCooker::CookWeatherProfileTextToBinary(text, productKey, wthrBytes, err);
    const auto refs = Kite::WeatherCooker::CollectReferencedAssetPaths(profile);

    if (json) {
        std::cout << "{\"ok\":" << (cooked ? "true" : "false")
                  << ",\"kind\":\"WeatherProfile\",\"file\":\"" << JsonEscape(path.generic_string())
                  << "\",\"name\":\"" << JsonEscape(profile.Name)
                  << "\",\"preset\":\"" << Kite::WeatherPresetToString(profile.Preset)
                  << "\",\"wthrBytes\":" << wthrBytes.size()
                  << ",\"cloudCoverage\":" << profile.CloudCoverage
                  << ",\"fogDensity\":" << profile.FogDensity
                  << ",\"windBaseSpeed\":" << profile.WindBaseSpeed
                  << ",\"rainIntensity\":" << profile.RainIntensity
                  << ",\"snowIntensity\":" << profile.SnowIntensity
                  << ",\"lightningProbability\":" << profile.LightningProbability
                  << ",\"references\":[";
        for (std::size_t i = 0u; i < refs.size(); ++i) {
            if (i > 0u) std::cout << ',';
            std::cout << '"' << JsonEscape(refs[i]) << '"';
        }
        std::cout << "]}\n";
    } else {
        std::cout << "WeatherProfile: " << profile.Name
                  << " (preset=" << Kite::WeatherPresetToString(profile.Preset)
                  << ", " << wthrBytes.size() << " WTHR bytes)\n"
                  << "  Clouds: coverage=" << profile.CloudCoverage << " density=" << profile.CloudDensity << "\n"
                  << "  Fog: density=" << profile.FogDensity << " heightFalloff=" << profile.FogHeightFalloff << "\n"
                  << "  Wind: baseSpeed=" << profile.WindBaseSpeed << " gust=" << profile.WindGustStrength << "\n"
                  << "  Precip: rain=" << profile.RainIntensity << " snow=" << profile.SnowIntensity
                  << " wetness=" << profile.WetnessTarget << " puddle=" << profile.PuddleTarget << "\n"
                  << "  Lightning: prob=" << profile.LightningProbability
                  << " interval=[" << profile.LightningMinIntervalSec << "," << profile.LightningMaxIntervalSec << "]\n";
        if (!refs.empty()) {
            std::cout << "  References (" << refs.size() << "):\n";
            for (const auto& r : refs) {
                std::cout << "    - " << r << "\n";
            }
        }
    }
    return cooked ? 0 : 1;
}

int InspectSceneWeather(const std::filesystem::path& path, const std::string& text, bool json) {
    struct Entry {
        std::uint64_t Entity = 0u;
        std::string Kind;
        std::string Detail;
    };
    std::vector<Entry> entries;
    std::istringstream in(text);
    std::string line;
    std::uint64_t curEntity = 0u;
    std::string curSection;
    while (std::getline(in, line)) {
        const std::string t = Trim(line);
        if (t.rfind("- Entity:", 0) == 0) {
            try { curEntity = std::stoull(Trim(t.substr(9))); } catch (...) { curEntity = 0u; }
            curSection.clear();
        } else if (t.rfind("KitePlugin_", 0) == 0 && t.back() == ':') {
            curSection = t.substr(0, t.size() - 1u);
        } else if (t.rfind("Payload:", 0) == 0 && !curSection.empty()) {
            std::string decoded;
            if (!HexDecode(Trim(t.substr(8)), decoded)) continue;
            if (curSection == Kite::kWeatherControllerPassiveSection) {
                Kite::ParsedPassiveWeatherController c{};
                if (Kite::WeatherCooker::ParsePassiveControllerPayload(decoded, c)) {
                    entries.push_back({ curEntity, "WeatherController",
                        "preset=" + c.ActivePreset + " tod=" + std::to_string(c.TimeOfDayHours) +
                        " prio=" + std::to_string(c.Priority) + " profile=" + c.ProfilePath });
                }
            } else if (curSection == Kite::kWeatherVolumePassiveSection) {
                Kite::ParsedPassiveWeatherVolume v{};
                if (Kite::WeatherCooker::ParsePassiveVolumePayload(decoded, v)) {
                    entries.push_back({ curEntity, "WeatherVolume",
                        std::string("shelter=") + (v.ShelterMode ? "1" : "0") +
                        " prio=" + std::to_string(v.Priority) +
                        " shape=" + (v.Shape == 1u ? "Sphere" : "Box") +
                        " override=" + v.OverrideProfilePath });
                }
            } else if (curSection == Kite::kLightningEmitterPassiveSection) {
                Kite::ParsedPassiveLightningEmitter l{};
                if (Kite::WeatherCooker::ParsePassiveLightningPayload(decoded, l)) {
                    entries.push_back({ curEntity, "LightningEmitter",
                        "interval=[" + std::to_string(l.MinIntervalSec) + "," + std::to_string(l.MaxIntervalSec) +
                        "] cue=" + l.ThunderSoundCuePath });
                }
            }
        }
    }

    if (json) {
        std::cout << "{\"ok\":true,\"kind\":\"Scene\",\"file\":\""
                  << JsonEscape(path.generic_string()) << "\",\"components\":[";
        for (std::size_t i = 0u; i < entries.size(); ++i) {
            if (i > 0u) std::cout << ',';
            std::cout << "{\"entity\":" << entries[i].Entity
                      << ",\"type\":\"" << entries[i].Kind
                      << "\",\"detail\":\"" << JsonEscape(entries[i].Detail) << "\"}";
        }
        std::cout << "]}\n";
    } else {
        std::cout << "Scene Weather components in " << path.generic_string() << ": " << entries.size() << "\n";
        for (const auto& e : entries) {
            std::cout << "  Entity " << e.Entity << " [" << e.Kind << "] " << e.Detail << "\n";
        }
    }
    return 0;
}

} // namespace

int HandleWeatherInspect(const std::vector<std::string>& args) {
    if (args.empty()) {
        std::cerr << "Usage: KiteCooker weather-inspect <profile_or_scene_path> [--format text|json]\n";
        return 1;
    }
    std::filesystem::path target = args[0];
    bool json = false;
    for (std::size_t i = 1u; i < args.size(); ++i) {
        if (args[i] == "--format" && i + 1u < args.size()) {
            json = (LowerAscii(args[++i]) == "json");
        }
    }
    if (!std::filesystem::exists(target)) {
        std::cerr << "[weather-inspect] File not found: " << target.string() << "\n";
        return 1;
    }
    const std::string text = ReadFileText(target);
    const std::string ext = LowerAscii(target.extension().string());
    if (ext == ".kitescene") {
        return InspectSceneWeather(target, text, json);
    }
    return InspectWeatherProfile(target, text, json);
}

} // namespace KiteCookerCli
