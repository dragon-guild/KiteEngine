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

#include "PluginCli.hpp"

#include <Kite/AssetLinter.hpp>
#include <Kite/ExtensionDocument.hpp>
#include <Kite/Path.hpp>
#include <Kite/Plugin.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectSerializer.hpp>
#include <Kite/PropertyReflection.hpp>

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

struct SceneExtRef {
    std::string TypeId;
    std::uint32_t Schema = 0u;
    bool Required = false;
    bool EntityRefs = false;
    std::uint32_t Count = 0u;
};

void CollectSceneExtensions(const std::filesystem::path& scenePath, std::vector<SceneExtRef>& outRefs) {
    const std::string text = ReadFileText(scenePath);
    if (text.empty()) return;
    std::istringstream input(text);
    std::string line;
    bool inEntity = false;
    std::string sectionName;
    std::vector<std::string> sectionLines;
    const auto flush = [&]() {
        if (!inEntity || sectionName.empty() || sectionName.rfind("KitePlugin_", 0) != 0) {
            sectionLines.clear();
            return;
        }
        Kite::ExtensionDocument doc;
        if (Kite::ParseExtensionDocument(sectionName, sectionLines, doc)) {
            auto it = std::find_if(outRefs.begin(), outRefs.end(), [&](const SceneExtRef& r) {
                return r.TypeId == doc.TypeId && r.Schema == doc.Schema;
            });
            if (it != outRefs.end()) {
                ++it->Count;
            } else {
                outRefs.push_back({doc.TypeId, doc.Schema, doc.Required, doc.EntityReferences, 1u});
            }
        }
        sectionLines.clear();
    };
    while (std::getline(input, line)) {
        const std::string trimmed = Trim(line);
        if (line.find_first_not_of(" \t") == 2u && trimmed.rfind("- Entity:", 0) == 0) {
            flush();
            inEntity = true;
            sectionName.clear();
        } else if (inEntity && line.rfind("    ", 0) == 0 && line.rfind("     ", 0) != 0 &&
                   !trimmed.empty() && trimmed.back() == ':') {
            flush();
            sectionName = trimmed.substr(0u, trimmed.size() - 1u);
        } else if (inEntity && !sectionName.empty()) {
            sectionLines.push_back(line);
        }
    }
    flush();
}

} // namespace

int HandlePluginInspect(const std::vector<std::string>& args) {
    std::filesystem::path target;
    std::filesystem::path enginePluginsDir;
    bool json = false;
    for (std::size_t i = 0u; i < args.size(); ++i) {
        if (args[i] == "--format" && i + 1u < args.size()) {
            json = (LowerAscii(args[++i]) == "json");
        } else if (args[i] == "--engine-plugins" && i + 1u < args.size()) {
            enginePluginsDir = Kite::PathFromUtf8(args[++i]);
        } else if (!args[i].empty() && args[i][0] != '-') {
            target = Kite::PathFromUtf8(args[i]);
        }
    }
    if (target.empty()) {
        std::cerr << "Usage: KiteCooker plugin-inspect <project_or_scene_or_dir> [--format text|json] [--engine-plugins <dir>]\n";
        return 2;
    }
    std::error_code ec;
    if (!std::filesystem::exists(target, ec)) {
        std::cerr << "[plugin-inspect] Path not found: " << target.string() << "\n";
        return 1;
    }

    Kite::Plugin::DiscoveryOptions discOpts{};
    if (!enginePluginsDir.empty() && std::filesystem::exists(enginePluginsDir, ec)) {
        discOpts.Roots.push_back(enginePluginsDir);
    } else if (std::filesystem::exists("Plugins", ec)) {
        discOpts.Roots.push_back("Plugins");
    }

    const auto addProjectRoot = [&](const std::filesystem::path& p) {
        bool alreadyListed = false;
        for (const auto& r : discOpts.Roots) {
            std::error_code eqEc;
            if (std::filesystem::equivalent(r, p, eqEc)) {
                alreadyListed = true;
                break;
            }
        }
        if (!alreadyListed) {
            discOpts.Roots.push_back(p);
        }
        discOpts.ProjectRoots.push_back(p);
    };

    std::vector<std::string> selectedPlugins;
    std::vector<SceneExtRef> sceneRefs;
    const std::string extLower = LowerAscii(target.extension().string());

    if (std::filesystem::is_directory(target, ec)) {
        addProjectRoot(target);
    } else if (extLower == ".kiteproj" || extLower == ".kiteproject") {
        auto proj = std::make_shared<Kite::Project>();
        Kite::ProjectSerializer ser(proj);
        ser.Deserialize(target);
        const auto& cfg = proj->GetConfig();
        selectedPlugins = cfg.SelectedPlugins;
        const auto projPlugins = target.parent_path() / "Plugins";
        if (std::filesystem::exists(projPlugins, ec)) {
            addProjectRoot(projPlugins);
        }
        auto assetDir = cfg.AssetDirectory.empty() ? std::filesystem::path("Content") : cfg.AssetDirectory;
        const auto contentDir = assetDir.is_relative() ? (target.parent_path() / assetDir) : assetDir;
        if (std::filesystem::exists(contentDir, ec)) {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(contentDir, ec)) {
                if (entry.is_regular_file(ec) && LowerAscii(entry.path().extension().string()) == ".kitescene") {
                    CollectSceneExtensions(entry.path(), sceneRefs);
                }
            }
        }
    } else if (extLower == ".kitescene") {
        CollectSceneExtensions(target, sceneRefs);
        std::filesystem::path cursor = target.parent_path();
        for (int depth = 0; depth < 6 && !cursor.empty(); ++depth) {
            const auto candidate = cursor / "Plugins";
            if (std::filesystem::exists(candidate, ec) && candidate != std::filesystem::path("Plugins")) {
                addProjectRoot(candidate);
                break;
            }
            if (cursor == cursor.parent_path()) break;
            cursor = cursor.parent_path();
        }
    }

    const Kite::Plugin::Catalog catalog = Kite::Plugin::Discover(discOpts);
    std::vector<std::string> resolveIds = selectedPlugins;
    if (resolveIds.empty()) {
        for (const auto& p : catalog.Plugins) resolveIds.push_back(p.Id);
    }
    const Kite::Plugin::Resolution resolution = Kite::Plugin::Resolve(
        catalog, resolveIds, Kite::Plugin::ProductKind::Runtime);

    std::vector<Kite::CookGraphDiagnostic> diagnostics;
    Kite::AssetLinter::ValidateReflectedPodSchemas(diagnostics);
    for (const auto& d : catalog.Diagnostics) {
        diagnostics.push_back({Kite::CookGraphDiagnosticSeverity::Error, "P007", Kite::PathToUtf8(d.Path), "PluginCatalog", "", d.Message, {}});
    }
    for (const auto& d : resolution.Diagnostics) {
        diagnostics.push_back({Kite::CookGraphDiagnosticSeverity::Error, "P007", Kite::PathToUtf8(d.Path), "PluginResolve", "", d.Message, {}});
    }

    const auto reflected = Kite::ReflectionRegistry::Get().GetAllTypes();
    if (json) {
        std::cout << "{\"ok\":" << (diagnostics.empty() ? "true" : "false")
                  << ",\"target\":\"" << JsonEscape(target.generic_string())
                  << "\",\"plugins\":[";
        for (std::size_t i = 0u; i < catalog.Plugins.size(); ++i) {
            const auto& p = catalog.Plugins[i];
            if (i > 0u) std::cout << ',';
            std::cout << "{\"id\":\"" << JsonEscape(p.Id)
                      << "\",\"version\":\"" << JsonEscape(p.Version)
                      << "\",\"origin\":\"" << (p.Source == Kite::Plugin::Origin::Engine ? "engine" : "project")
                      << "\",\"modules\":" << p.Modules.size()
                      << ",\"dependencies\":[";
            for (std::size_t j = 0u; j < p.Dependencies.size(); ++j) {
                if (j > 0u) std::cout << ',';
                std::cout << '"' << JsonEscape(p.Dependencies[j].Id) << '"';
            }
            std::cout << "]}";
        }
        std::cout << "],\"resolvedOrder\":[";
        for (std::size_t i = 0u; i < resolution.Plugins.size(); ++i) {
            if (i > 0u) std::cout << ',';
            std::cout << '"' << JsonEscape(resolution.Plugins[i].Id) << '"';
        }
        std::cout << "],\"schemas\":[";
        bool firstSchema = true;
        for (const auto* desc : reflected) {
            if (!desc || desc->TypeName.find('/') == std::string::npos) continue;
            if (!firstSchema) std::cout << ',';
            firstSchema = false;
            std::cout << "{\"typeId\":\"" << JsonEscape(desc->TypeName)
                      << "\",\"fields\":" << desc->Properties.size()
                      << ",\"replicated\":[";
            bool firstRep = true;
            for (const auto& prop : desc->Properties) {
                if (!prop.IsReplicated()) continue;
                if (!firstRep) std::cout << ',';
                firstRep = false;
                std::cout << '"' << JsonEscape(prop.Name) << '"';
            }
            std::cout << "]}";
        }
        std::cout << "],\"sceneExtensions\":[";
        for (std::size_t i = 0u; i < sceneRefs.size(); ++i) {
            if (i > 0u) std::cout << ',';
            const auto& r = sceneRefs[i];
            std::cout << "{\"typeId\":\"" << JsonEscape(r.TypeId)
                      << "\",\"schema\":" << r.Schema
                      << ",\"required\":" << (r.Required ? "true" : "false")
                      << ",\"entityRefs\":" << (r.EntityRefs ? "true" : "false")
                      << ",\"count\":" << r.Count << '}';
        }
        std::cout << "],\"diagnostics\":[";
        for (std::size_t i = 0u; i < diagnostics.size(); ++i) {
            if (i > 0u) std::cout << ',';
            const auto& d = diagnostics[i];
            std::cout << "{\"code\":\"" << JsonEscape(d.Code)
                      << "\",\"source\":\"" << JsonEscape(d.SourcePath)
                      << "\",\"message\":\"" << JsonEscape(d.Message) << "\"}";
        }
        std::cout << "]}\n";
    } else {
        std::cout << "Plugin Inspect: " << target.string() << "\n";
        std::cout << "  Discovered Plugins (" << catalog.Plugins.size() << "):\n";
        for (const auto& p : catalog.Plugins) {
            std::cout << "    - " << p.Id << " v" << p.Version
                      << " (" << (p.Source == Kite::Plugin::Origin::Engine ? "engine" : "project")
                      << ", modules=" << p.Modules.size() << ")\n";
        }
        std::cout << "  Topological Order (" << resolution.Plugins.size() << "):\n";
        for (std::size_t i = 0u; i < resolution.Plugins.size(); ++i) {
            std::cout << "    " << (i + 1u) << ". " << resolution.Plugins[i].Id << "\n";
        }
        if (!sceneRefs.empty()) {
            std::cout << "  Scene Extension Components (" << sceneRefs.size() << "):\n";
            for (const auto& r : sceneRefs) {
                std::cout << "    - " << r.TypeId << " (schema=" << r.Schema
                          << ", required=" << (r.Required ? "true" : "false")
                          << ", count=" << r.Count << ")\n";
            }
        }
        if (!diagnostics.empty()) {
            std::cout << "  Diagnostics (" << diagnostics.size() << "):\n";
            for (const auto& d : diagnostics) {
                std::cout << "    [" << d.Code << "] " << d.SourcePath << ": " << d.Message << "\n";
            }
        }
    }
    return diagnostics.empty() ? 0 : 1;
}

} // namespace KiteCookerCli
