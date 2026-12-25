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

#include "VehicleCli.hpp"

#include <Kite/AirfoilProfile.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/VehicleBlueprint.hpp>
#include <Kite/VehicleCooker.hpp>

#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_map>

namespace KiteCookerCli {
namespace {

std::string HexDecodeCli(std::string_view hex) {
    std::string out;
    out.reserve(hex.size() / 2u);
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (std::size_t i = 0u; i + 1u < hex.size(); i += 2u) {
        const int hi = nib(hex[i]), lo = nib(hex[i + 1u]);
        if (hi < 0 || lo < 0) break;
        out.push_back(static_cast<char>((hi << 4) | lo));
    }
    return out;
}

int InspectSceneVehicles(const std::filesystem::path& path, const std::string& text, bool json) {
    std::istringstream iss(text);
    std::string line, curSec;
    std::unordered_map<std::string, int> counts;
    while (std::getline(iss, line)) {
        const auto pos = line.find("KitePlugin_");
        if (pos == std::string::npos) continue;
        const auto colon = line.find(':', pos);
        if (colon == std::string::npos) continue;
        const std::string typeId = HexDecodeCli(line.substr(pos + 11u, colon - (pos + 11u)));
        if (typeId.rfind("kite.vehicle/", 0) == 0) {
            counts[typeId]++;
        }
    }
    if (json) {
        std::cout << "{\"ok\":true,\"kind\":\"Scene\",\"file\":\"" << path.generic_string() << "\",\"components\":{";
        bool first = true;
        for (const auto& [k, v] : counts) {
            if (!first) std::cout << ",";
            first = false;
            std::cout << "\"" << k << "\":" << v;
        }
        std::cout << "}}\n";
    } else {
        std::cout << "Scene Vehicle Components (" << path.generic_string() << "):\n";
        for (const auto& [k, v] : counts) {
            std::cout << "  " << k << ": " << v << "\n";
        }
    }
    return 0;
}

int InspectBlueprint(const std::filesystem::path& path, const std::string& text, bool json) {
    Kite::VehicleBlueprintData bp{};
    std::string err;
    if (!Kite::VehicleBlueprintCodec::ParseText(text, bp, &err)) {
        if (json) {
            std::cout << "{\"ok\":false,\"error\":\"" << err << "\"}\n";
        } else {
            std::cerr << "[vehicle-inspect] FAIL: " << err << "\n";
        }
        return 1;
    }
    const auto sum = Kite::VehicleCooker::BuildVehicleInspectSummary(bp);
    if (json) {
        std::cout << std::fixed << std::setprecision(2)
                  << "{\"ok\":true,\"kind\":\"VehicleBlueprint\",\"name\":\"" << bp.Name
                  << "\",\"parts\":" << sum.PartCount
                  << ",\"socketLinks\":" << sum.SocketLinkCount
                  << ",\"shaftLinks\":" << sum.ShaftLinkCount
                  << ",\"wireLinks\":" << sum.WireLinkCount
                  << ",\"pipeLinks\":" << sum.PipeLinkCount
                  << ",\"totalMassKg\":" << sum.TotalMassKg
                  << ",\"com\":[" << sum.CenterOfMass.x << "," << sum.CenterOfMass.y << "," << sum.CenterOfMass.z << "]"
                  << ",\"hasAero\":" << (sum.HasAero ? "true" : "false")
                  << ",\"wingAreaM2\":" << sum.TotalWingAreaM2
                  << ",\"staticPitchMargin\":" << sum.StaticPitchMargin
                  << ",\"stallSpeedMps\":" << sum.EstimatedStallSpeedMps
                  << ",\"rotorDiskLoadingKgM2\":" << sum.RotorDiskLoadingKgM2 << "}\n";
    } else {
        std::cout << std::fixed << std::setprecision(2)
                  << "VehicleBlueprint: " << bp.Name << " (" << path.generic_string() << ")\n"
                  << "  Parts: " << sum.PartCount
                  << " | Sockets: " << sum.SocketLinkCount
                  << " | Shafts: " << sum.ShaftLinkCount
                  << " | Wires: " << sum.WireLinkCount
                  << " | Pipes: " << sum.PipeLinkCount << "\n"
                  << "  Total Mass: " << sum.TotalMassKg << " kg"
                  << " | CoM: [" << sum.CenterOfMass.x << ", " << sum.CenterOfMass.y << ", " << sum.CenterOfMass.z << "] m\n"
                  << "  Gear Top Speeds (km/h @6500rpm):";
        for (std::size_t i = 0u; i < sum.TheoreticalGearSpeedsKmh.size(); ++i) {
            std::cout << " G" << (i + 1u) << "=" << sum.TheoreticalGearSpeedsKmh[i];
        }
        std::cout << "\n";
        if (sum.HasAero) {
            std::cout << "  Aero: WingArea=" << sum.TotalWingAreaM2 << " m2"
                      << " | StaticMargin=" << sum.StaticPitchMargin
                      << " | Vs=" << sum.EstimatedStallSpeedMps << " m/s"
                      << " | DiskLoad=" << sum.RotorDiskLoadingKgM2 << " kg/m2\n";
        }
    }
    return 0;
}

int InspectAirfoil(const std::filesystem::path& path, const std::string& text, bool json) {
    Kite::AirfoilProfileData profile{};
    std::string err;
    if (!Kite::AirfoilProfileCodec::ParseText(text, profile, &err)) {
        if (json) std::cout << "{\"ok\":false,\"error\":\"" << err << "\"}\n";
        else std::cerr << "[vehicle-inspect] FAIL: " << err << "\n";
        return 1;
    }
    if (json) {
        std::cout << std::fixed << std::setprecision(3)
                  << "{\"ok\":true,\"kind\":\"AirfoilProfile\",\"name\":\"" << profile.Name
                  << "\",\"preset\":\"" << Kite::AirfoilPresetIdToString(profile.PresetKind)
                  << "\",\"polars\":" << profile.Polars.size()
                  << ",\"stallAngleDeg\":" << profile.StallAngleDeg
                  << ",\"machCrit\":" << profile.MachCrit << "}\n";
    } else {
        std::cout << std::fixed << std::setprecision(2)
                  << "AirfoilProfile: " << profile.Name << " (" << path.generic_string() << ")\n"
                  << "  Preset: " << Kite::AirfoilPresetIdToString(profile.PresetKind)
                  << " | Polars: " << profile.Polars.size()
                  << " | Stall: " << profile.StallAngleDeg << " deg"
                  << " | MachCrit: " << profile.MachCrit << "\n";
    }
    return 0;
}

} // namespace

int HandleVehicleInspect(const std::vector<std::string>& args) {
    if (args.empty()) {
        std::cerr << "Usage: KiteCooker vehicle-inspect <blueprint.kiteasset|scene.kitescene> [--format text|json]\n";
        return 2;
    }
    std::filesystem::path target = args[0];
    bool json = false;
    for (std::size_t i = 1u; i < args.size(); ++i) {
        if (args[i] == "--format" && i + 1u < args.size()) {
            json = (args[++i] == "json");
        }
    }
    if (!std::filesystem::exists(target)) {
        std::cerr << "[vehicle-inspect] File not found: " << target.string() << "\n";
        return 2;
    }
    const std::string text = Kite::FileSystem::ReadTextFile(target);
    if (target.extension() == ".kitescene") {
        return InspectSceneVehicles(target, text, json);
    }
    if (text.find("AirfoilProfile {") != std::string::npos) {
        return InspectAirfoil(target, text, json);
    }
    return InspectBlueprint(target, text, json);
}

} // namespace KiteCookerCli
