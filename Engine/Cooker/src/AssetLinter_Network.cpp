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
#include <Kite/DataComponents.hpp>
#include <Kite/Entity.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/SceneData.hpp>
#include <Kite/SceneDataDocument.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Kite::Detail {
namespace {

std::string LowerAscii(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

std::string Trim(std::string_view sv) {
    size_t start = 0u;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) ++start;
    size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1u]))) --end;
    return std::string(sv.substr(start, end - start));
}

std::string StripYamlQuotesAndComment(std::string val) {
    val = Trim(val);
    if (!val.empty() && (val.front() == '"' || val.front() == '\'')) {
        const char q = val.front();
        const size_t close = val.find(q, 1u);
        if (close != std::string::npos) {
            return val.substr(1u, close - 1u);
        }
    }
    const size_t hash = val.find('#');
    if (hash != std::string::npos) {
        val = val.substr(0u, hash);
    }
    return Trim(val);
}

bool TryParseInt64(const std::string& raw, int64_t& out) {
    if (raw.empty()) return false;
    try {
        size_t pos = 0u;
        const int64_t v = std::stoll(raw, &pos);
        if (pos != raw.size()) return false;
        out = v;
        return true;
    } catch (...) {
        return false;
    }
}

bool IsValidBackend(std::string_view backendLower) noexcept {
    return backendLower == "loopback" || backendLower == "enet" || backendLower == "gns";
}

bool HasSelectedPlugin(const std::vector<std::string>& plugins, std::string_view id) {
    const std::string needle = LowerAscii(id);
    for (const auto& p : plugins) {
        if (LowerAscii(p) == needle) return true;
    }
    return false;
}

struct RawNetworkYaml {
    bool FileExists = false;
    bool HasBackend = false;
    std::string Backend;
    bool HasBindPort = false;
    std::string BindPortRaw;
    bool HasMaxPeers = false;
    std::string MaxPeersRaw;
    bool HasServerTickRateHz = false;
    std::string ServerTickRateHzRaw;
    bool HasSnapshotSendRateHz = false;
    std::string SnapshotSendRateHzRaw;
    bool HasMaxBandwidthKBpsPerPeer = false;
    std::string MaxBandwidthKBpsPerPeerRaw;
};

RawNetworkYaml ParseRawNetworkYaml(const std::filesystem::path& path) {
    RawNetworkYaml out{};
    if (!FileSystem::Exists(path)) return out;
    out.FileExists = true;
    const std::string text = FileSystem::ReadTextFile(path);
    size_t pos = 0u;
    while (pos < text.size()) {
        const size_t nl = text.find('\n', pos);
        const std::string_view line = (nl == std::string::npos)
            ? std::string_view(text).substr(pos)
            : std::string_view(text).substr(pos, nl - pos);
        pos = (nl == std::string::npos) ? text.size() : (nl + 1u);

        const std::string trimmed = Trim(line);
        if (trimmed.empty() || trimmed.front() == '#') continue;
        const size_t colon = trimmed.find(':');
        if (colon == std::string::npos) continue;

        const std::string key = Trim(trimmed.substr(0u, colon));
        const std::string val = StripYamlQuotesAndComment(trimmed.substr(colon + 1u));
        if (val.empty()) continue;

        if (key == "Backend") {
            out.HasBackend = true;
            out.Backend = val;
        } else if (key == "BindPort") {
            out.HasBindPort = true;
            out.BindPortRaw = val;
        } else if (key == "MaxPeers") {
            out.HasMaxPeers = true;
            out.MaxPeersRaw = val;
        } else if (key == "ServerTickRateHz") {
            out.HasServerTickRateHz = true;
            out.ServerTickRateHzRaw = val;
        } else if (key == "SnapshotSendRateHz") {
            out.HasSnapshotSendRateHz = true;
            out.SnapshotSendRateHzRaw = val;
        } else if (key == "MaxBandwidthKBpsPerPeer") {
            out.HasMaxBandwidthKBpsPerPeer = true;
            out.MaxBandwidthKBpsPerPeerRaw = val;
        }
    }
    return out;
}

} // namespace

void ValidateM63NetworkAssets(
    const CookSnapshot& snapshot,
    const CookGraph&,
    const AssetLintOptions&,
    bool,
    std::vector<CookGraphDiagnostic>& outDiagnostics) {

    const std::vector<std::string> projProv = {
        snapshot.ProjectPath.empty() ? "Project.kiteproj" : PathToUtf8(snapshot.ProjectPath.filename())
    };

    const std::filesystem::path projDir = !snapshot.ProjectDirectory.empty()
        ? snapshot.ProjectDirectory
        : snapshot.ProjectPath.parent_path();
    const std::filesystem::path netCfgPath = projDir.empty()
        ? std::filesystem::path("Config/Network.yaml")
        : (projDir / "Config/Network.yaml");

    const RawNetworkYaml rawCfg = ParseRawNetworkYaml(netCfgPath);
    const std::string netCfgRel = "Config/Network.yaml";

    float effectiveSnapshotSendRateHz = snapshot.Config.NetworkSettings.SnapshotSendRateHz > 0u
        ? static_cast<float>(snapshot.Config.NetworkSettings.SnapshotSendRateHz)
        : 20.0f;
    float effectiveMaxBandwidthKBps = snapshot.Config.NetworkSettings.MaxBandwidthKBpsPerPeer > 0u
        ? static_cast<float>(snapshot.Config.NetworkSettings.MaxBandwidthKBpsPerPeer)
        : 64.0f;

    // N002: Validate authored Config/Network.yaml settings & backend plugin dependencies.
    if (rawCfg.FileExists || snapshot.Config.HasAuthoredNetworkSettings) {
        const std::string backend = rawCfg.HasBackend ? rawCfg.Backend : snapshot.Config.NetworkSettings.Backend;
        const std::string backendLower = LowerAscii(backend);
        if (!IsValidBackend(backendLower)) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error, "N002",
                netCfgRel, "NetworkSettings.Backend", backend,
                "Invalid network backend '" + backend + "' (expected one of: loopback, enet, gns)",
                projProv
            });
        } else if (backendLower == "enet" && !HasSelectedPlugin(snapshot.Config.SelectedPlugins, "kite.net.enet")) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error, "N002",
                netCfgRel, "NetworkSettings.Backend", "enet",
                "Network backend 'enet' requires plugin 'kite.net.enet' in project Plugins list",
                projProv
            });
        }

        if (rawCfg.HasBindPort) {
            int64_t port = 0;
            if (!TryParseInt64(rawCfg.BindPortRaw, port) || port < 1 || port > 65535) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "N002",
                    netCfgRel, "NetworkSettings.BindPort", rawCfg.BindPortRaw,
                    "Network BindPort must be an integer in [1, 65535]",
                    projProv
                });
            }
        }

        auto checkPositiveInt = [&](bool present, const std::string& raw, const char* field, float* outEffective) {
            if (!present) return;
            int64_t v = 0;
            if (!TryParseInt64(raw, v) || v <= 0) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "N002",
                    netCfgRel, field, raw,
                    std::string(field) + " must be a positive integer",
                    projProv
                });
            } else if (outEffective) {
                *outEffective = static_cast<float>(v);
            }
        };

        checkPositiveInt(rawCfg.HasMaxPeers, rawCfg.MaxPeersRaw, "NetworkSettings.MaxPeers", nullptr);
        checkPositiveInt(rawCfg.HasServerTickRateHz, rawCfg.ServerTickRateHzRaw, "NetworkSettings.ServerTickRateHz", nullptr);
        checkPositiveInt(rawCfg.HasSnapshotSendRateHz, rawCfg.SnapshotSendRateHzRaw,
                         "NetworkSettings.SnapshotSendRateHz", &effectiveSnapshotSendRateHz);
        checkPositiveInt(rawCfg.HasMaxBandwidthKBpsPerPeer, rawCfg.MaxBandwidthKBpsPerPeerRaw,
                         "NetworkSettings.MaxBandwidthKBpsPerPeer", &effectiveMaxBandwidthKBps);
    }

    // N001, N003, N004: Scan scenes carrying networking components.
    for (const auto& file : snapshot.Files) {
        if (!LowerAscii(file.RelativePath).ends_with(".kitescene")) continue;
        const std::string sceneText = FileSystem::ReadTextFile(file.AbsolutePath);
        if (sceneText.find("NetworkIdentityComponent") == std::string::npos &&
            sceneText.find("NetworkTransformComponent") == std::string::npos) {
            continue;
        }

        SceneData sceneData;
        sceneData.SetPassiveOnlyDocument(true);
        if (!SceneDataDocument::Deserialize(sceneText, sceneData)) continue;
        const std::vector<std::string> sceneProv = { file.RelativePath };
        auto& reg = sceneData.GetRegistry();

        std::unordered_map<uint64_t, std::string> seenStaticNetIds;
        std::unordered_map<uint64_t, std::string> seenNetIds;
        double estimatedBytesPerSec = 0.0;

        for (auto entHandle : reg.view<IDComponent>()) {
            Entity ent{ entHandle, &sceneData };
            const auto* passive = sceneData.GetPassiveSections(ent);
            if (!passive) continue;
            const std::string entLabel = (ent.HasComponent<TagComponent>() && !ent.GetComponent<TagComponent>().Tag.empty())
                ? ent.GetComponent<TagComponent>().Tag
                : ("Entity#" + std::to_string(static_cast<uint64_t>(ent.GetComponent<IDComponent>().ID)));

            bool hasId = false;
            bool hasXform = false;
            uint64_t staticNetId = 0u;
            uint64_t netId = 0u;
            float relevancyRadius = 150.0f;
            float updateRateHz = 20.0f;

            for (const auto& sec : *passive) {
                if (sec.SectionName == "NetworkTransformComponent") {
                    hasXform = true;
                } else if (sec.SectionName == "NetworkIdentityComponent") {
                    hasId = true;
                    for (const auto& rawLine : sec.Lines) {
                        const std::string trimmed = Trim(rawLine);
                        if (trimmed.empty() || trimmed.front() == '#') continue;
                        const size_t colon = trimmed.find(':');
                        if (colon == std::string::npos) continue;
                        const std::string key = Trim(trimmed.substr(0u, colon));
                        const std::string val = StripYamlQuotesAndComment(trimmed.substr(colon + 1u));
                        try {
                            if (key == "StaticNetId") staticNetId = std::stoull(val);
                            else if (key == "NetId") netId = std::stoull(val);
                            else if (key == "RelevancyRadius") relevancyRadius = std::stof(val);
                            else if (key == "UpdateRateHz") updateRateHz = std::stof(val);
                        } catch (...) {}
                    }
                }
            }

            if (hasXform && !hasId) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "N001",
                    file.RelativePath, entLabel + ".NetworkTransformComponent", "",
                    "NetworkTransformComponent requires a NetworkIdentityComponent on the same entity",
                    sceneProv
                });
            }

            if (!hasId) continue;

            if (staticNetId != 0u) {
                auto [it, inserted] = seenStaticNetIds.emplace(staticNetId, entLabel);
                if (!inserted) {
                    outDiagnostics.push_back(CookGraphDiagnostic{
                        CookGraphDiagnosticSeverity::Error, "N001",
                        file.RelativePath, entLabel + ".NetworkIdentityComponent.StaticNetId",
                        std::to_string(staticNetId),
                        "Duplicate StaticNetId " + std::to_string(staticNetId) +
                            " shared by '" + it->second + "' and '" + entLabel + "'",
                        sceneProv
                    });
                }
            }

            if (netId != 0u) {
                auto [it, inserted] = seenNetIds.emplace(netId, entLabel);
                if (!inserted) {
                    outDiagnostics.push_back(CookGraphDiagnostic{
                        CookGraphDiagnosticSeverity::Error, "N001",
                        file.RelativePath, entLabel + ".NetworkIdentityComponent.NetId",
                        std::to_string(netId),
                        "Duplicate NetId " + std::to_string(netId) +
                            " shared by '" + it->second + "' and '" + entLabel + "'",
                        sceneProv
                    });
                }
            }

            if (!std::isfinite(relevancyRadius) || relevancyRadius <= 0.0f) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Warning, "N003",
                    file.RelativePath, entLabel + ".NetworkIdentityComponent.RelevancyRadius",
                    std::to_string(relevancyRadius),
                    "NetworkIdentityComponent RelevancyRadius must be > 0",
                    sceneProv
                });
            }

            if (std::isfinite(updateRateHz) && updateRateHz > effectiveSnapshotSendRateHz) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Warning, "N003",
                    file.RelativePath, entLabel + ".NetworkIdentityComponent.UpdateRateHz",
                    std::to_string(updateRateHz),
                    "Entity UpdateRateHz exceeds SnapshotSendRateHz (" +
                        std::to_string(effectiveSnapshotSendRateHz) + ")",
                    sceneProv
                });
            }

            if (std::isfinite(updateRateHz) && updateRateHz > 0.0f) {
                estimatedBytesPerSec += static_cast<double>(updateRateHz) * 48.0;
            }
        }

        const double estimatedKBps = estimatedBytesPerSec / 1024.0;
        if (estimatedKBps > static_cast<double>(effectiveMaxBandwidthKBps)) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Warning, "N004",
                file.RelativePath, "NetworkSettings.MaxBandwidthKBpsPerPeer",
                std::to_string(effectiveMaxBandwidthKBps),
                "Estimated baseline scene replication (" + std::to_string(estimatedKBps) +
                    " KB/s) exceeds MaxBandwidthKBpsPerPeer (" +
                    std::to_string(effectiveMaxBandwidthKBps) + " KB/s)",
                sceneProv
            });
        }
    }
}

} // namespace Kite::Detail
