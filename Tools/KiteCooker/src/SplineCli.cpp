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

#include "SplineCli.hpp"

#include <Kite/SplineCooker.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace KiteCookerCli {
namespace {

struct InspectedPatrolMeta {
    std::uint32_t KnotIndex = 0u;
    float DwellTimeSec = 0.0f;
    float SpeedHintMps = 0.0f;
    bool OneWay = false;
};

struct InspectedSpline {
    std::uint64_t EntityUUID = 0u;
    std::string Name;
    std::uint32_t PointCount = 0u;
    bool ClosedLoop = false;
    float Width = 8.0f;
    std::string Mode = "CatmullRom";
    std::vector<InspectedPatrolMeta> PatrolMeta;
};

struct InspectedArm {
    std::uint64_t SplineEntityUUID = 0u;
    std::uint8_t AttachEnd = 1u;
    float Width = 8.0f;
    float FallbackAngleDeg = 0.0f;
};

struct InspectedJunction {
    std::uint64_t EntityUUID = 0u;
    std::string Name;
    std::uint8_t Topology = 0u;
    float FilletRadius = 3.0f;
    float InnerIslandRadius = 4.0f;
    float DefaultWidth = 8.0f;
    std::vector<InspectedArm> Arms;
};

std::string Trim(std::string_view sv) {
    std::size_t s = 0u;
    while (s < sv.size() && std::isspace(static_cast<unsigned char>(sv[s]))) ++s;
    std::size_t e = sv.size();
    while (e > s && std::isspace(static_cast<unsigned char>(sv[e - 1u]))) --e;
    return std::string(sv.substr(s, e - s));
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

const char* ModeToName(Kite::CookedSplineInterpolationMode m) noexcept {
    switch (m) {
        case Kite::CookedSplineInterpolationMode::Linear: return "Linear";
        case Kite::CookedSplineInterpolationMode::CatmullRom: return "CatmullRom";
        case Kite::CookedSplineInterpolationMode::CubicBezier: return "CubicBezier";
        case Kite::CookedSplineInterpolationMode::Hermite: return "Hermite";
        default: return "Unknown";
    }
}

const char* TopoToName(std::uint8_t t) noexcept {
    switch (t) {
        case 0u: return "T";
        case 1u: return "X";
        case 2u: return "Y";
        case 3u: return "Roundabout";
        default: return "Unknown";
    }
}

void ExtractV3PatrolMeta(const std::string& payload, std::vector<InspectedPatrolMeta>& outMeta) {
    outMeta.clear();
    std::istringstream in(payload);
    in.imbue(std::locale::classic());
    std::string header;
    if (!(in >> header) || header != "spline-native-v3") return;

    float width = 0.0f, step = 0.0f, curvTol = 0.0f, uvTile = 0.0f, defSpacing = 0.0f;
    float tension = 0.0f, chunkLen = 0.0f, creaseDeg = 0.0f, latOff = 0.0f, vertOff = 0.0f, r0 = 0.0f, r1 = 0.0f;
    std::uint32_t mode = 0u, closed = 0u, extrude = 0u, profile = 0u, col = 0u, nav = 0u, defTag = 0u;
    std::uint32_t fwdAxis = 0u, sCap = 0u, eCap = 0u, dAxis = 0u, dScaleW = 0u;
    std::uint32_t matSlotCount = 0u, attrCount = 0u, cpCount = 0u, profCount = 0u;
    std::string matTok, defTok, defMatTok, defSCapTok, defECapTok;
    if (!(in >> width >> step >> mode >> closed >> extrude >> profile >> curvTol >> uvTile >>
          matTok >> col >> nav >> defTok >> defSpacing >> defTag >>
          fwdAxis >> tension >> chunkLen >> creaseDeg >> sCap >> eCap >> dAxis >> dScaleW >>
          latOff >> vertOff >> r0 >> r1 >> defMatTok >> defSCapTok >> defECapTok >>
          matSlotCount >> attrCount >> cpCount >> profCount)) {
        return;
    }
    if (matSlotCount > 32u || attrCount > 8u || cpCount > 4096u) return;
    std::string skip;
    for (std::uint32_t i = 0u; i < matSlotCount + attrCount; ++i) {
        if (!(in >> skip)) return;
    }
    for (std::uint32_t i = 0u; i < cpCount; ++i) {
        float px, py, pz, ix, iy, iz, ox, oy, oz, w, roll, hScale;
        std::uint32_t ms, st, tm;
        if (!(in >> px >> py >> pz >> ix >> iy >> iz >> ox >> oy >> oz >> w >> roll >> ms >> st >> tm >> hScale)) {
            return;
        }
        float attrs[8]{};
        for (std::uint32_t a = 0u; a < attrCount; ++a) {
            if (!(in >> attrs[a])) return;
        }
        const bool anyPatrol = (attrs[0] > 0.0f) || (attrs[1] > 0.0f) || (attrs[2] > 0.5f);
        if (anyPatrol) {
            outMeta.push_back({i, std::max(0.0f, attrs[0]), std::max(0.0f, attrs[1]), attrs[2] > 0.5f});
        }
    }
}

void ExtractJunctionArms(const std::string& payload, std::vector<InspectedArm>& outArms) {
    outArms.clear();
    std::istringstream in(payload);
    in.imbue(std::locale::classic());
    std::string header;
    if (!(in >> header) || header != "junction-native-v1") return;
    std::uint32_t topo = 0u, genCol = 0u, expNav = 0u, armCount = 0u;
    float fillet = 0.0f, island = 0.0f, defW = 0.0f;
    std::string matTok, surfTok;
    if (!(in >> topo >> fillet >> island >> defW >> genCol >> expNav >> matTok >> surfTok >> armCount)) return;
    if (armCount > 64u) return;
    for (std::uint32_t i = 0u; i < armCount; ++i) {
        std::uint64_t uuid = 0u;
        std::uint32_t attachEnd = 1u, crosswalk = 1u;
        float w = 8.0f, ang = 0.0f, roll = 0.0f;
        if (!(in >> uuid >> attachEnd >> w >> ang >> roll >> crosswalk)) break;
        outArms.push_back({uuid, static_cast<std::uint8_t>(attachEnd ? 1u : 0u), w, ang});
    }
}

std::string Unquote(std::string s) {
    s = Trim(s);
    if (s.size() >= 2u && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
        return s.substr(1u, s.size() - 2u);
    }
    return s;
}

} // namespace

int HandleSplineInspect(const std::vector<std::string>& args) {
    std::string scenePath;
    std::string format = "text";

    for (std::size_t i = 0u; i < args.size(); ++i) {
        if (args[i] == "--format" && i + 1u < args.size()) {
            format = args[++i];
        } else if (args[i] == "--help" || args[i] == "-h") {
            std::cout << "Usage: KiteCooker spline-inspect <scene.kitescene> [--format text|json]\n";
            return 0;
        } else if (!args[i].empty() && args[i][0] != '-' && scenePath.empty()) {
            scenePath = args[i];
        } else {
            std::cerr << "KiteCooker spline-inspect: unknown argument '" << args[i] << "'\n";
            return 2;
        }
    }

    if (scenePath.empty()) {
        std::cerr << "KiteCooker spline-inspect: missing <scene.kitescene> path\n";
        return 2;
    }

    std::ifstream ifs(std::filesystem::path(scenePath), std::ios::binary);
    if (!ifs.is_open()) {
        std::cerr << "KiteCooker spline-inspect: failed to open '" << scenePath << "'\n";
        return 1;
    }

    std::vector<InspectedSpline> splines;
    std::vector<InspectedJunction> junctions;

    std::uint64_t curUUID = 0u;
    std::string curName;
    std::string curSection;

    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::size_t indent = line.find_first_not_of(' ');
        if (indent == std::string::npos) continue;
        const std::string trimmed = Trim(line);

        if (trimmed.rfind("- Entity:", 0) == 0) {
            curUUID = 0u;
            curName.clear();
            curSection.clear();
            const std::string val = Trim(trimmed.substr(9));
            if (!val.empty()) {
                try { curUUID = std::stoull(val); } catch (...) { curUUID = 0u; }
            }
            continue;
        }
        if (indent == 4u && !trimmed.empty() && trimmed.back() == ':') {
            curSection = trimmed.substr(0u, trimmed.size() - 1u);
            continue;
        }
        if (curSection == "TagComponent" && trimmed.rfind("Tag:", 0) == 0) {
            curName = Unquote(trimmed.substr(4));
            continue;
        }
        if (trimmed.rfind("Payload:", 0) == 0 &&
            (curSection == Kite::kSplinePluginPassiveSection || curSection == Kite::kSplineJunctionPassiveSection)) {
            const std::string hex = Trim(trimmed.substr(8));
            std::string decoded;
            if (!HexDecode(hex, decoded)) continue;
            if (curSection == Kite::kSplinePluginPassiveSection) {
                Kite::ParsedPassiveSpline parsed{};
                if (Kite::SplineCooker::ParsePassiveSplinePayload(decoded, parsed)) {
                    InspectedSpline sp{};
                    sp.EntityUUID = curUUID;
                    sp.Name = curName;
                    sp.PointCount = static_cast<std::uint32_t>(parsed.ControlPoints.size());
                    sp.ClosedLoop = parsed.ClosedLoop;
                    sp.Width = parsed.Width;
                    sp.Mode = ModeToName(parsed.Mode);
                    ExtractV3PatrolMeta(decoded, sp.PatrolMeta);
                    splines.push_back(std::move(sp));
                }
            } else {
                Kite::ParsedPassiveJunction parsed{};
                if (Kite::SplineCooker::ParsePassiveJunctionPayload(decoded, parsed)) {
                    InspectedJunction jn{};
                    jn.EntityUUID = curUUID;
                    jn.Name = curName;
                    jn.Topology = parsed.Topology;
                    jn.FilletRadius = parsed.FilletRadius;
                    jn.InnerIslandRadius = parsed.InnerIslandRadius;
                    jn.DefaultWidth = parsed.DefaultWidth;
                    ExtractJunctionArms(decoded, jn.Arms);
                    junctions.push_back(std::move(jn));
                }
            }
        }
    }

    if (format == "json") {
        std::cout << "{\n"
                  << "  \"scene\": \"" << JsonEscape(scenePath) << "\",\n"
                  << "  \"splines\": [\n";
        for (std::size_t i = 0u; i < splines.size(); ++i) {
            const auto& s = splines[i];
            std::cout << "    {\"uuid\": " << s.EntityUUID
                      << ", \"name\": \"" << JsonEscape(s.Name)
                      << "\", \"mode\": \"" << s.Mode
                      << "\", \"points\": " << s.PointCount
                      << ", \"closed\": " << (s.ClosedLoop ? "true" : "false")
                      << ", \"width\": " << s.Width
                      << ", \"patrolMeta\": [";
            for (std::size_t m = 0u; m < s.PatrolMeta.size(); ++m) {
                const auto& pm = s.PatrolMeta[m];
                std::cout << "{\"knot\": " << pm.KnotIndex
                          << ", \"dwellSec\": " << pm.DwellTimeSec
                          << ", \"speedHintMps\": " << pm.SpeedHintMps
                          << ", \"oneWay\": " << (pm.OneWay ? "true" : "false") << "}"
                          << (m + 1u < s.PatrolMeta.size() ? ", " : "");
            }
            std::cout << "]}" << (i + 1u < splines.size() ? "," : "") << "\n";
        }
        std::cout << "  ],\n  \"junctions\": [\n";
        for (std::size_t i = 0u; i < junctions.size(); ++i) {
            const auto& j = junctions[i];
            std::cout << "    {\"uuid\": " << j.EntityUUID
                      << ", \"name\": \"" << JsonEscape(j.Name)
                      << "\", \"topology\": \"" << TopoToName(j.Topology)
                      << "\", \"filletRadius\": " << j.FilletRadius
                      << ", \"innerIslandRadius\": " << j.InnerIslandRadius
                      << ", \"defaultWidth\": " << j.DefaultWidth
                      << ", \"arms\": [";
            for (std::size_t a = 0u; a < j.Arms.size(); ++a) {
                const auto& arm = j.Arms[a];
                std::cout << "{\"splineUuid\": " << arm.SplineEntityUUID
                          << ", \"attachEnd\": " << static_cast<unsigned>(arm.AttachEnd)
                          << ", \"width\": " << arm.Width
                          << ", \"angleDeg\": " << arm.FallbackAngleDeg << "}"
                          << (a + 1u < j.Arms.size() ? ", " : "");
            }
            std::cout << "]}" << (i + 1u < junctions.size() ? "," : "") << "\n";
        }
        std::cout << "  ]\n}\n";
    } else {
        std::cout << "Scene: " << scenePath << "\n"
                  << "Splines (" << splines.size() << "):\n";
        for (const auto& s : splines) {
            std::cout << "  - " << (s.Name.empty() ? "Spline" : s.Name)
                      << " [uuid=" << s.EntityUUID << "] mode=" << s.Mode
                      << " points=" << s.PointCount
                      << " closed=" << (s.ClosedLoop ? "true" : "false")
                      << " width=" << s.Width << "\n";
            for (const auto& pm : s.PatrolMeta) {
                std::cout << "      patrol[knot=" << pm.KnotIndex << "]: dwell=" << pm.DwellTimeSec
                          << "s speedHint=" << pm.SpeedHintMps
                          << "m/s oneWay=" << (pm.OneWay ? "true" : "false") << "\n";
            }
        }
        std::cout << "Junctions (" << junctions.size() << "):\n";
        for (const auto& j : junctions) {
            std::cout << "  - " << (j.Name.empty() ? "Junction" : j.Name)
                      << " [uuid=" << j.EntityUUID << "] topo=" << TopoToName(j.Topology)
                      << " fillet=" << j.FilletRadius
                      << " width=" << j.DefaultWidth
                      << " arms=" << j.Arms.size() << "\n";
            for (const auto& arm : j.Arms) {
                std::cout << "      arm -> spline=" << arm.SplineEntityUUID
                          << " end=" << static_cast<unsigned>(arm.AttachEnd)
                          << " width=" << arm.Width
                          << " angle=" << arm.FallbackAngleDeg << "\n";
            }
        }
    }
    return 0;
}

} // namespace KiteCookerCli
