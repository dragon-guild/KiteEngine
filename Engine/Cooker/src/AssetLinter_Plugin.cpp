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

#include <Kite/AssetLinter.hpp>
#include <Kite/ExtensionDocument.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/Plugin.hpp>
#include <Kite/PropertyReflection.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace Kite {
namespace {

std::string ToLowerAsciiLocal(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

std::string TrimLocal(std::string_view sv) {
    std::size_t a = 0u;
    while (a < sv.size() && std::isspace(static_cast<unsigned char>(sv[a]))) ++a;
    std::size_t b = sv.size();
    while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1u]))) --b;
    return std::string(sv.substr(a, b - a));
}

std::string NormalizeKeyLocal(std::string_view raw) {
    std::string s(raw);
    for (char& ch : s) if (ch == '\\') ch = '/';
    while (s.rfind("./", 0) == 0) s.erase(0, 2);
    return ToLowerAsciiLocal(s);
}

bool ValidateReflectedPropertyLayout(const PropertyMeta& p, std::string& outReason) {
    if (p.Name.empty()) {
        outReason = "Property name is empty";
        return false;
    }
    if (p.SizeBytes == 0u) {
        outReason = "Property '" + p.Name + "' has zero SizeBytes";
        return false;
    }
    std::size_t expectedAlign = 1u;
    switch (p.Type) {
        case PropertyType::Bool:
            if (p.SizeBytes != 1u) { outReason = "Bool must be 1 byte"; return false; }
            expectedAlign = 1u;
            break;
        case PropertyType::Int32:
        case PropertyType::UInt32:
        case PropertyType::Float:
            if (p.SizeBytes != 4u) { outReason = "Scalar 32-bit field must be 4 bytes"; return false; }
            expectedAlign = 4u;
            break;
        case PropertyType::Int64:
        case PropertyType::UInt64:
        case PropertyType::Double:
        case PropertyType::EntityUUID:
            if (p.SizeBytes != 8u) { outReason = "Scalar 64-bit field must be 8 bytes"; return false; }
            expectedAlign = 8u;
            break;
        case PropertyType::Vec2:
            if (p.SizeBytes != 8u) { outReason = "Vec2 must be 8 bytes"; return false; }
            expectedAlign = 4u;
            break;
        case PropertyType::Vec3:
        case PropertyType::Color3:
            if (p.SizeBytes != 12u) { outReason = "Vec3/Color3 must be 12 bytes"; return false; }
            expectedAlign = 4u;
            break;
        case PropertyType::Vec4:
        case PropertyType::Color4:
        case PropertyType::Quat:
            if (p.SizeBytes != 16u) { outReason = "Vec4/Color4/Quat must be 16 bytes"; return false; }
            expectedAlign = 4u;
            break;
        case PropertyType::Enum:
        case PropertyType::Bitmask:
            if (p.SizeBytes != 1u && p.SizeBytes != 2u && p.SizeBytes != 4u && p.SizeBytes != 8u) {
                outReason = "Enum/Bitmask must be 1, 2, 4, or 8 bytes";
                return false;
            }
            expectedAlign = p.SizeBytes;
            break;
        case PropertyType::String:
            if (p.Storage == PropertyStorageKind::FixedCharBuffer) {
                if (p.SizeBytes < 2u || p.SizeBytes > 1024u) {
                    outReason = "FixedCharBuffer must be 2..1024 bytes";
                    return false;
                }
                expectedAlign = 1u;
            }
            break;
        default:
            break;
    }
    if ((p.ByteOffset % expectedAlign) != 0u) {
        outReason = "Field '" + p.Name + "' offset " + std::to_string(p.ByteOffset) +
                    " is not aligned to " + std::to_string(expectedAlign) + " bytes";
        return false;
    }
    return true;
}

void ScanSceneExtensionDocuments(const std::string& text,
                                 const std::string& sourcePath,
                                 const std::unordered_set<std::string>& knownPluginIds,
                                 std::vector<CookGraphDiagnostic>& outDiagnostics) {
    std::istringstream input(text);
    std::string line;
    bool inEntity = false;
    std::string sectionName;
    std::vector<std::string> sectionLines;

    const auto flushSection = [&]() {
        if (!inEntity || sectionName.empty() || sectionName.rfind("KitePlugin_", 0) != 0) {
            sectionLines.clear();
            return;
        }
        ExtensionDocument doc;
        if (!ParseExtensionDocument(sectionName, sectionLines, doc)) {
            sectionLines.clear();
            return;
        }
        const std::size_t slash = doc.TypeId.find('/');
        const std::string pluginId = (slash != std::string::npos) ? doc.TypeId.substr(0u, slash) : doc.TypeId;

        if (!knownPluginIds.empty() && !knownPluginIds.contains(pluginId) && !doc.Required) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Warning,
                "P008",
                sourcePath,
                doc.TypeId,
                pluginId,
                "Optional plugin '" + pluginId + "' referenced by component '" + doc.TypeId +
                    "' is not selected or discovered for this project",
                {}
            });
        }

        if (const TypeDescriptor* desc = ReflectionRegistry::Get().FindType(doc.TypeId)) {
            std::istringstream payloadStream(doc.Payload);
            std::string pline;
            while (std::getline(payloadStream, pline)) {
                const std::string trimmed = TrimLocal(pline);
                if (trimmed.empty() || trimmed[0] == '#') continue;
                const std::size_t colon = trimmed.find(':');
                if (colon == std::string::npos || colon == 0u) {
                    // Single-line legacy payload formats (e.g., Vehicle "chassis-v1 ...") are not key: value maps.
                    continue;
                }
                const std::string key = TrimLocal(std::string_view(trimmed).substr(0u, colon));
                if (!key.empty() && !desc->FindProperty(key)) {
                    outDiagnostics.push_back(CookGraphDiagnostic{
                        CookGraphDiagnosticSeverity::Warning,
                        "P008",
                        sourcePath,
                        doc.TypeId + "." + key,
                        "",
                        "Serialized plugin component '" + doc.TypeId + "' contains unknown/deprecated field key '" + key + "'",
                        {}
                    });
                }
            }
        }
        sectionLines.clear();
    };

    while (std::getline(input, line)) {
        const std::string trimmed = TrimLocal(line);
        if (line.find_first_not_of(" \t") == 2u && trimmed.rfind("- Entity:", 0) == 0) {
            flushSection();
            inEntity = true;
            sectionName.clear();
        } else if (inEntity && line.rfind("    ", 0) == 0 && line.rfind("     ", 0) != 0 &&
                   !trimmed.empty() && trimmed.back() == ':') {
            flushSection();
            sectionName = trimmed.substr(0u, trimmed.size() - 1u);
        } else if (inEntity && !sectionName.empty()) {
            sectionLines.push_back(line);
        }
    }
    flushSection();
}

} // namespace

void AssetLinter::ValidateReflectedPodSchemas(std::vector<CookGraphDiagnostic>& diagnostics) {
    for (const TypeDescriptor* desc : ReflectionRegistry::Get().GetAllTypes()) {
        if (!desc) continue;
        std::vector<const PropertyMeta*> podFields;
        for (const auto& prop : desc->Properties) {
            if (!prop.UseByteOffset) continue;
            std::string reason;
            if (!ValidateReflectedPropertyLayout(prop, reason)) {
                diagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error,
                    "P006",
                    desc->TypeName,
                    prop.Name,
                    "",
                    "Invalid POD ComponentSchemaDescPOD layout: " + reason,
                    {}
                });
                continue;
            }
            podFields.push_back(&prop);
        }
        for (std::size_t i = 0u; i < podFields.size(); ++i) {
            const std::size_t aStart = podFields[i]->ByteOffset;
            const std::size_t aEnd = aStart + podFields[i]->SizeBytes;
            for (std::size_t j = i + 1u; j < podFields.size(); ++j) {
                const std::size_t bStart = podFields[j]->ByteOffset;
                const std::size_t bEnd = bStart + podFields[j]->SizeBytes;
                if (aStart < bEnd && bStart < aEnd) {
                    diagnostics.push_back(CookGraphDiagnostic{
                        CookGraphDiagnosticSeverity::Error,
                        "P006",
                        desc->TypeName,
                        podFields[i]->Name + "," + podFields[j]->Name,
                        "",
                        "Overlapping POD schema field byte ranges [" +
                            std::to_string(aStart) + "," + std::to_string(aEnd) + ") and [" +
                            std::to_string(bStart) + "," + std::to_string(bEnd) + ")",
                        {}
                    });
                }
            }
        }
    }
}

namespace Detail {

void ValidateM65PluginAssets(
    const CookSnapshot& snapshot,
    const CookGraph& graph,
    const AssetLintOptions&,
    bool,
    std::vector<CookGraphDiagnostic>& outDiagnostics) {
    // P006: Validate any registered POD component schemas.
    AssetLinter::ValidateReflectedPodSchemas(outDiagnostics);

    // P007: Discover and resolve plugins for cycles, missing deps, and duplicate/ambiguous IDs.
    Plugin::DiscoveryOptions discOpts{};
    std::error_code ec;
    if (!snapshot.EnginePluginRoot.empty() && std::filesystem::exists(snapshot.EnginePluginRoot, ec)) {
        discOpts.Roots.push_back(snapshot.EnginePluginRoot);
    }
    const auto projectPlugins = snapshot.ProjectDirectory / "Plugins";
    if (!snapshot.ProjectDirectory.empty() && std::filesystem::exists(projectPlugins, ec)) {
        bool alreadyListed = false;
        for (const auto& r : discOpts.Roots) {
            std::error_code eqEc;
            if (std::filesystem::equivalent(r, projectPlugins, eqEc)) {
                alreadyListed = true;
                break;
            }
        }
        if (!alreadyListed) {
            discOpts.Roots.push_back(projectPlugins);
        }
        discOpts.ProjectRoots.push_back(projectPlugins);
    }

    std::unordered_set<std::string> knownPluginIds;
    if (!discOpts.Roots.empty() || !discOpts.ProjectRoots.empty()) {
        const Plugin::Catalog catalog = Plugin::Discover(discOpts);
        for (const auto& d : catalog.Diagnostics) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error,
                "P007",
                PathToUtf8(d.Path),
                "PluginCatalog",
                "",
                d.Message,
                {}
            });
        }
        for (const auto& amb : catalog.AmbiguousIds) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error,
                "P007",
                amb,
                "PluginCatalog",
                "",
                "Duplicate/ambiguous plugin ID '" + amb + "'",
                {}
            });
        }
        for (const auto& m : catalog.Plugins) {
            knownPluginIds.insert(m.Id);
        }

        if (!snapshot.Config.SelectedPlugins.empty()) {
            const Plugin::Resolution res = Plugin::Resolve(
                catalog, snapshot.Config.SelectedPlugins, Plugin::ProductKind::Runtime);
            for (const auto& d : res.Diagnostics) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error,
                    "P007",
                    PathToUtf8(d.Path),
                    "PluginResolve",
                    "",
                    d.Message,
                    {}
                });
            }
        }
    }

    // P008: Scan reachable scenes for unknown plugin field keys and optional unloaded plugins.
    for (const auto& path : graph.ReachableRuntimeAssets) {
        if (!ToLowerAsciiLocal(path).ends_with(".kitescene")) continue;
        const auto it = snapshot.FileIndexByKey.find(NormalizeKeyLocal(path));
        if (it == snapshot.FileIndexByKey.end() || it->second >= snapshot.Files.size()) continue;
        const std::string text = FileSystem::ReadTextFile(snapshot.Files[it->second].AbsolutePath);
        if (text.empty()) continue;
        ScanSceneExtensionDocuments(text, path, knownPluginIds, outDiagnostics);
    }
}

} // namespace Detail
} // namespace Kite
