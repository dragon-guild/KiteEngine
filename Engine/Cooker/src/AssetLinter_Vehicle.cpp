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

#include <Kite/AirfoilProfile.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/AssetLinter.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/VehicleBlueprint.hpp>
#include <Kite/VehicleCooker.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace Kite::Detail {
namespace {

std::string LowerAsciiLocal(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

std::string HexDecodeLocal(std::string_view hex) {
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

std::unordered_map<std::string, std::string> ParseKvPayload(std::string_view payload) {
    std::unordered_map<std::string, std::string> kv;
    std::istringstream iss{ std::string(payload) };
    std::string line;
    while (std::getline(iss, line)) {
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string k = line.substr(0u, colon);
        std::string v = line.substr(colon + 1u);
        while (!k.empty() && std::isspace(static_cast<unsigned char>(k.front()))) k.erase(k.begin());
        while (!k.empty() && std::isspace(static_cast<unsigned char>(k.back()))) k.pop_back();
        while (!v.empty() && std::isspace(static_cast<unsigned char>(v.front()))) v.erase(v.begin());
        while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.pop_back();
        kv[k] = v;
    }
    return kv;
}

float ParseFloatOr(const std::unordered_map<std::string, std::string>& kv, const char* key, float fallback) {
    const auto it = kv.find(key);
    if (it == kv.end()) return fallback;
    char* end = nullptr;
    const float v = std::strtof(it->second.c_str(), &end);
    return (end != it->second.c_str()) ? v : fallback;
}

std::string ParseStrOr(const std::unordered_map<std::string, std::string>& kv, const char* key) {
    const auto it = kv.find(key);
    if (it == kv.end()) return {};
    std::string s = it->second;
    if (s.size() >= 2u && s.front() == '"' && s.back() == '"') s = s.substr(1u, s.size() - 2u);
    return s;
}

void LintVehicleBlueprintFile(const CookSnapshotFile& file,
                              const CookSnapshot& snapshot,
                              const std::vector<std::string>& prov,
                              std::vector<CookGraphDiagnostic>& out) {
    const std::string text = FileSystem::ReadTextFile(file.AbsolutePath);
    VehicleBlueprintData bp{};
    std::string err;
    if (!VehicleBlueprintCodec::ParseText(text, bp, &err)) {
        out.push_back({ CookGraphDiagnosticSeverity::Error, "D002", file.RelativePath,
                        "VehicleBlueprint", "", "Invalid VehicleBlueprint: " + err, prov });
        return;
    }

    // D001: missing prefab or unknown/incompatible sockets.
    std::unordered_map<std::string, const VehicleBlueprintPart*> partMap;
    for (const auto& p : bp.Parts) {
        partMap[p.PartId] = &p;
        if (!p.PrefabPath.empty()) {
            std::string key = LowerAsciiLocal(p.PrefabPath);
            if (key.rfind("content/", 0) == 0) key.erase(0, 8);
            if (snapshot.FileIndexByKey.find(key) == snapshot.FileIndexByKey.end()) {
                out.push_back({ CookGraphDiagnosticSeverity::Error, "D001", file.RelativePath,
                                "Part." + p.PartId + ".prefab", p.PrefabPath,
                                "VehicleBlueprint part references missing prefab '" + p.PrefabPath + "'", prov });
            }
        }
        // D002: non-positive mass/extents or NaN/Inf.
        if (!std::isfinite(p.MassKg) || p.MassKg <= 0.0f) {
            out.push_back({ CookGraphDiagnosticSeverity::Error, "D002", file.RelativePath,
                            "Part." + p.PartId + ".massKg", "", "Part massKg must be finite and > 0", prov });
        }
    }

    for (const auto& link : bp.SocketLinks) {
        const auto pIt = partMap.find(link.ParentPartId);
        const auto cIt = partMap.find(link.ChildPartId);
        if (pIt == partMap.end() || cIt == partMap.end()) {
            out.push_back({ CookGraphDiagnosticSeverity::Error, "D001", file.RelativePath,
                            "SocketLink", link.ParentPartId + "->" + link.ChildPartId,
                            "SocketLink references unknown part ID", prov });
            continue;
        }
        const MountSocketDef* ps = nullptr;
        const MountSocketDef* cs = nullptr;
        for (const auto& s : pIt->second->Sockets) if (s.Name == link.ParentSocketName) ps = &s;
        for (const auto& s : cIt->second->Sockets) if (s.Name == link.ChildSocketName) cs = &s;
        if (!ps || !cs) {
            out.push_back({ CookGraphDiagnosticSeverity::Error, "D001", file.RelativePath,
                            "SocketLink", link.ParentSocketName + "<->" + link.ChildSocketName,
                            "SocketLink references unknown socket name", prov });
        } else if (!AreMountSocketsCompatible(ps->Category, ps->Gender, ps->SizeTier,
                                              cs->Category, cs->Gender, cs->SizeTier)) {
            out.push_back({ CookGraphDiagnosticSeverity::Error, "D001", file.RelativePath,
                            "SocketLink", link.ParentSocketName + "<->" + link.ChildSocketName,
                            "Incompatible MountSocket category, gender, or size tier", prov });
        }
    }

    // D004: driveshaft angle/stretch sanity warning.
    for (const auto& s : bp.ShaftLinks) {
        if (s.MaxAngleDeg > 60.0f || s.MaxStretchMeters <= 0.0f) {
            out.push_back({ CookGraphDiagnosticSeverity::Warning, "D004", file.RelativePath,
                            "ShaftLink", s.SourcePartId + "->" + s.TargetPartId,
                            "Driveshaft MaxAngleDeg (> 60 deg) or stretch limit outside safe operating envelope", prov });
        }
    }

    // D008 / D009: Aircraft blueprint static pitch margin & rotor anti-torque sanity checks.
    const auto sum = VehicleCooker::BuildVehicleInspectSummary(bp);
    bool hasFcs = false, hasControlSurface = false, hasMainRotor = false, hasAntiTorque = false;
    for (const auto& p : bp.Parts) {
        if (p.PartRole == "FlightControlComputer") hasFcs = true;
        if (p.PartRole == "ControlSurfaceModule") hasControlSurface = true;
        if (p.PartRole == "RotorDiskModule") {
            hasMainRotor = true;
            if (p.PartId.find("tail") != std::string::npos || p.PartId.find("coax") != std::string::npos) {
                hasAntiTorque = true;
            }
        }
    }
    if (sum.TotalWingAreaM2 > 0.0f && sum.StaticPitchMargin < 0.0f && !hasFcs) {
        out.push_back({ CookGraphDiagnosticSeverity::Warning, "D008", file.RelativePath,
                        "StaticPitchMargin", "",
                        "Fixed-wing VehicleBlueprint has negative static pitch margin (CoL ahead of CoM) without FlightControlComputer", prov });
    }
    if (hasMainRotor && !hasAntiTorque && !hasFcs) {
        out.push_back({ CookGraphDiagnosticSeverity::Warning, "D008", file.RelativePath,
                        "RotorAntiTorque", "",
                        "Rotorcraft VehicleBlueprint appears to lack TailRotor/Coaxial anti-torque or FlightControlComputer", prov });
    }
    if (sum.TotalWingAreaM2 > 0.0f && !hasControlSurface && !hasFcs) {
        out.push_back({ CookGraphDiagnosticSeverity::Warning, "D009", file.RelativePath,
                        "ControlSurfaceModule", "",
                        "Fixed-wing VehicleBlueprint has no ControlSurfaceModule authority", prov });
    }
}

void LintAirfoilProfileFile(const CookSnapshotFile& file,
                            const std::vector<std::string>& prov,
                            std::vector<CookGraphDiagnostic>& out) {
    const std::string text = FileSystem::ReadTextFile(file.AbsolutePath);
    AirfoilProfileData profile{};
    std::string err;
    if (!AirfoilProfileCodec::ParseText(text, profile, &err)) {
        out.push_back({ CookGraphDiagnosticSeverity::Error, "D006", file.RelativePath,
                        "AirfoilProfile", "", "Invalid AirfoilProfile: " + err, prov });
    }
}

void LintSceneVehicleComponents(const CookSnapshotFile& file,
                                const std::vector<std::string>& prov,
                                std::vector<CookGraphDiagnostic>& out) {
    const std::string text = FileSystem::ReadTextFile(file.AbsolutePath);
    std::istringstream iss(text);
    std::string line, currentSection;
    bool hasPowerSource = false, hasTank = false;
    while (std::getline(iss, line)) {
        const auto secPos = line.find("KitePlugin_");
        if (secPos != std::string::npos) {
            const auto colon = line.find(':', secPos);
            if (colon != std::string::npos) {
                currentSection = HexDecodeLocal(line.substr(secPos + 11u, colon - (secPos + 11u)));
            }
            continue;
        }
        const auto payPos = line.find("Payload: ");
        if (payPos == std::string::npos || currentSection.rfind("kite.vehicle/", 0) != 0) continue;
        const auto kv = ParseKvPayload(HexDecodeLocal(line.substr(payPos + 9u)));

        if (currentSection == "kite.vehicle/PowerSource") {
            hasPowerSource = true;
            const float idle = ParseFloatOr(kv, "IdleRpm", 900.0f);
            const float redline = ParseFloatOr(kv, "RedlineRpm", 7000.0f);
            if (!std::isfinite(idle) || !std::isfinite(redline) || redline <= idle) {
                out.push_back({ CookGraphDiagnosticSeverity::Error, "D002", file.RelativePath,
                                "PowerSource.RPM", "", "PowerSource RedlineRpm must exceed IdleRpm", prov });
            }
            if (ParseStrOr(kv, "OutputTargetEntity") == "0") {
                out.push_back({ CookGraphDiagnosticSeverity::Warning, "D003", file.RelativePath,
                                "PowerSource.OutputTargetEntity", "", "Orphaned PowerSource has no connected output target", prov });
            }
        } else if (currentSection == "kite.vehicle/ResourceTank") {
            hasTank = true;
        } else if (currentSection == "kite.vehicle/WheelModule") {
            const float r = ParseFloatOr(kv, "Radius", 0.35f);
            if (!std::isfinite(r) || r <= 0.0f) {
                out.push_back({ CookGraphDiagnosticSeverity::Error, "D002", file.RelativePath,
                                "WheelModule.Radius", "", "WheelModule Radius must be finite and > 0", prov });
            }
        } else if (currentSection == "kite.vehicle/Driveshaft") {
            const float maxAng = ParseFloatOr(kv, "MaxShaftAngleDeg", 35.0f);
            if (maxAng > 60.0f) {
                out.push_back({ CookGraphDiagnosticSeverity::Warning, "D004", file.RelativePath,
                                "Driveshaft.MaxShaftAngleDeg", "", "Driveshaft MaxShaftAngleDeg exceeds 60 deg safe gimbal limit", prov });
            }
        } else if (currentSection == "kite.vehicle/TrackBeltModule") {
            const float rw = ParseFloatOr(kv, "RoadWheelCount", 6.0f);
            const float len = ParseFloatOr(kv, "BeltTotalLength", 11.2f);
            const std::string shoeMesh = ParseStrOr(kv, "ShoeMeshPath");
            if (rw < 2.0f || len <= 0.5f || shoeMesh.empty()) {
                out.push_back({ CookGraphDiagnosticSeverity::Error, "D005", file.RelativePath,
                                "TrackBeltModule", "",
                                "TrackBeltModule requires RoadWheelCount >= 2, BeltTotalLength > 0.5, and non-empty ShoeMeshPath", prov });
            }
        } else if (currentSection == "kite.vehicle/MechanicalActuator") {
            if (ParseStrOr(kv, "InputEntity") == "0") {
                out.push_back({ CookGraphDiagnosticSeverity::Warning, "D003", file.RelativePath,
                                "MechanicalActuator.InputEntity", "", "Orphaned MechanicalActuator has no input shaft", prov });
            }
        } else if (currentSection == "kite.vehicle/AeroWingModule") {
            const float span = ParseFloatOr(kv, "SpanMeters", 5.0f);
            const float chord = ParseFloatOr(kv, "RootChordMeters", 1.5f);
            if (!std::isfinite(span) || span <= 0.0f || !std::isfinite(chord) || chord <= 0.0f) {
                out.push_back({ CookGraphDiagnosticSeverity::Error, "D006", file.RelativePath,
                                "AeroWingModule", "", "AeroWingModule SpanMeters and RootChordMeters must be finite and > 0", prov });
            }
        } else if (currentSection == "kite.vehicle/RotorDiskModule") {
            const float blades = ParseFloatOr(kv, "BladeCount", 4.0f);
            const float inertia = ParseFloatOr(kv, "RotorInertiaKgM2", 100.0f);
            const float radius = ParseFloatOr(kv, "RadiusMeters", 5.0f);
            if (!std::isfinite(radius) || radius <= 0.0f) {
                out.push_back({ CookGraphDiagnosticSeverity::Error, "D006", file.RelativePath,
                                "RotorDiskModule.RadiusMeters", "", "RotorDiskModule RadiusMeters must be finite and > 0", prov });
            }
            if (blades <= 0.0f || !std::isfinite(inertia) || inertia <= 0.0f || ParseStrOr(kv, "DriveInputEntity") == "0") {
                out.push_back({ CookGraphDiagnosticSeverity::Error, "D007", file.RelativePath,
                                "RotorDiskModule", "", "RotorDiskModule requires BladeCount > 0, positive inertia, and linked DriveInputEntity", prov });
            }
        } else if (currentSection == "kite.vehicle/AeroPropellerModule") {
            const float blades = ParseFloatOr(kv, "BladeCount", 3.0f);
            if (blades <= 0.0f) {
                out.push_back({ CookGraphDiagnosticSeverity::Error, "D007", file.RelativePath,
                                "AeroPropellerModule.BladeCount", "", "AeroPropellerModule BladeCount must be > 0", prov });
            }
        }
    }
    if (hasPowerSource && !hasTank) {
        out.push_back({ CookGraphDiagnosticSeverity::Warning, "D003", file.RelativePath,
                        "ResourceTank", "", "Scene has a PowerSource with no paired ResourceTank", prov });
    }
}

} // namespace

void ValidateM66VehicleAssets(const CookSnapshot& snapshot,
                            const CookGraph&,
                            const AssetLintOptions&,
                            bool,
                            std::vector<CookGraphDiagnostic>& outDiagnostics) {
    const std::vector<std::string> projProv = {
        snapshot.ProjectPath.empty() ? "Project.kiteproj" : PathToUtf8(snapshot.ProjectPath.filename())
    };
    for (const auto& file : snapshot.Files) {
        const std::string lower = LowerAsciiLocal(file.RelativePath);
        if (lower.ends_with(".kiteasset")) {
            const AssetKind kind = AssetDSL::PeekAssetKindFromFile(file.AbsolutePath);
            if (kind == AssetKind::VehicleBlueprint) {
                LintVehicleBlueprintFile(file, snapshot, projProv, outDiagnostics);
            } else if (kind == AssetKind::AirfoilProfile) {
                LintAirfoilProfileFile(file, projProv, outDiagnostics);
            }
        } else if (lower.ends_with(".kitescene")) {
            LintSceneVehicleComponents(file, projProv, outDiagnostics);
        }
    }
}

} // namespace Kite::Detail
