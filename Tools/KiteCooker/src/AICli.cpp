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

#include "AICli.hpp"

#include <Kite/AICooker.hpp>

#include <algorithm>
#include <cctype>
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

std::string Trim(std::string_view sv) {
    std::size_t a = 0u;
    while (a < sv.size() && std::isspace(static_cast<unsigned char>(sv[a]))) ++a;
    std::size_t b = sv.size();
    while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1u]))) --b;
    return std::string(sv.substr(a, b - a));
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

int InspectBehaviorTree(const std::filesystem::path& path, const std::string& text, bool json) {
    Kite::CookedBehaviorTreeAsset tree{};
    std::string err;
    const bool ok = Kite::AICooker::ParseBehaviorTreeText(text, tree, err);
    if (!ok) {
        if (json) {
            std::cout << "{\"ok\":false,\"file\":\"" << JsonEscape(path.generic_string())
                      << "\",\"error\":\"" << JsonEscape(err) << "\"}\n";
        } else {
            std::cerr << "[ai-inspect] ERROR parsing " << path.string() << ": " << err << "\n";
        }
        return 1;
    }

    std::vector<std::uint8_t> bhtr;
    const bool compiled = Kite::AICooker::CompileToBhtrBinary(tree, bhtr);
    if (json) {
        std::cout << "{\"ok\":true,\"kind\":\"BehaviorTree\",\"file\":\""
                  << JsonEscape(path.generic_string()) << "\",\"name\":\""
                  << JsonEscape(tree.Str(tree.NameOffset)) << "\",\"version\":" << tree.Version
                  << ",\"bhtrBytes\":" << (compiled ? bhtr.size() : 0u)
                  << ",\"blackboardKeys\":[";
        for (std::size_t i = 0u; i < tree.BlackboardKeys.size(); ++i) {
            const auto& k = tree.BlackboardKeys[i];
            if (i > 0u) std::cout << ',';
            std::cout << "{\"name\":\"" << JsonEscape(tree.Str(k.NameOffset))
                      << "\",\"type\":\"" << Kite::AICooker::KeyTypeName(k.Type) << "\"}";
        }
        std::cout << "],\"nodes\":[";
        for (std::size_t i = 0u; i < tree.Nodes.size(); ++i) {
            const auto& n = tree.Nodes[i];
            if (i > 0u) std::cout << ',';
            std::cout << "{\"kind\":\"" << Kite::AICooker::NodeKindName(n.Kind)
                      << "\",\"name\":\"" << JsonEscape(tree.Str(n.NameOffset)) << "\"}";
        }
        std::cout << "]}\n";
    } else {
        std::cout << "BehaviorTree: " << tree.Str(tree.NameOffset) << " (v" << tree.Version
                  << ", " << tree.BlackboardKeys.size() << " BB keys, "
                  << tree.Nodes.size() << " nodes, " << bhtr.size() << " BHTR bytes)\n";
        for (const auto& k : tree.BlackboardKeys) {
            std::cout << "  Key " << tree.Str(k.NameOffset) << " : " << Kite::AICooker::KeyTypeName(k.Type) << "\n";
        }
        for (std::size_t i = 0u; i < tree.Nodes.size(); ++i) {
            const auto& n = tree.Nodes[i];
            std::cout << "  [" << i << "] " << Kite::AICooker::NodeKindName(n.Kind)
                      << " \"" << tree.Str(n.NameOffset) << "\"\n";
        }
    }
    return 0;
}

int InspectSceneAI(const std::filesystem::path& path, const std::string& text, bool json) {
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
            if (curSection == Kite::kAIAgentPassiveSection) {
                Kite::ParsedPassiveAIAgent a{};
                if (Kite::AICooker::ParsePassiveAIAgentPayload(decoded, a)) {
                    entries.push_back({curEntity, "AIAgent", "bt=" + a.BehaviorTreeAssetPath +
                                       " spline=" + std::to_string(a.PatrolSplineUUID)});
                }
            } else if (curSection == Kite::kAIPerceptionPassiveSection) {
                Kite::ParsedPassiveAIPerception p{};
                if (Kite::AICooker::ParsePassiveAIPerceptionPayload(decoded, p)) {
                    entries.push_back({curEntity, "AIPerception", "sight=" + std::to_string(p.SightRange) +
                                       " fov=" + std::to_string(p.HorizontalFovDeg)});
                }
            } else if (curSection == Kite::kAIEqsPassiveSection) {
                Kite::ParsedPassiveAIEqs e{};
                if (Kite::AICooker::ParsePassiveAIEqsPayload(decoded, e)) {
                    entries.push_back({curEntity, "AIEnvironmentQuery", "radius=" + std::to_string(e.SearchRadius) +
                                       " count=" + std::to_string(e.SampleCount)});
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
        std::cout << "Scene AI components in " << path.generic_string() << ": " << entries.size() << "\n";
        for (const auto& e : entries) {
            std::cout << "  Entity " << e.Entity << " [" << e.Kind << "] " << e.Detail << "\n";
        }
    }
    return 0;
}

} // namespace

int HandleAIInspect(const std::vector<std::string>& args) {
    if (args.empty()) {
        std::cerr << "Usage: KiteCooker ai-inspect <bt_or_scene_path> [--format text|json]\n";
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
        std::cerr << "[ai-inspect] File not found: " << target.string() << "\n";
        return 1;
    }
    const std::string text = ReadFileText(target);
    const std::string ext = LowerAscii(target.extension().string());
    if (ext == ".kitescene") {
        return InspectSceneAI(target, text, json);
    }
    return InspectBehaviorTree(target, text, json);
}

} // namespace KiteCookerCli
