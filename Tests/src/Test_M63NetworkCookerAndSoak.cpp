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
#include <Kite/Components.hpp>
#include <Kite/EngineSubsystem.hpp>
#include <Kite/EngineSubsystems.hpp>
#include <Kite/NetworkSession.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneReplicationManager.hpp>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

int g_Failures = 0;

bool Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_Failures;
        return false;
    }
    return true;
}

void WriteTextFile(const std::filesystem::path& path, std::string_view content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

bool HasDiagnosticCode(const Kite::AssetLintReport& report, std::string_view code,
                       Kite::CookGraphDiagnosticSeverity sev) {
    for (const auto& d : report.Diagnostics) {
        if (d.Code == code && d.Severity == sev) return true;
    }
    return false;
}

Kite::AssetLintReport LintTempProject(const std::filesystem::path& projDir,
                                      std::string_view pluginsYaml,
                                      std::string_view netYaml,
                                      std::string_view sceneYaml) {
    std::error_code ec;
    std::filesystem::remove_all(projDir, ec);
    std::filesystem::create_directories(projDir);

    const std::filesystem::path projPath = projDir / "Project.kiteproj";
    WriteTextFile(projPath,
        "Project:\n"
        "  SchemaVersion: 2\n"
        "  Name: NetLintFixture\n"
        "  StartScene: Start.kitescene\n"
        "  AssetDirectory: Content\n"
        "  Plugins:\n" + std::string(pluginsYaml));
    if (!netYaml.empty()) {
        WriteTextFile(projDir / "Config/Network.yaml", netYaml);
    }
    WriteTextFile(projDir / "Content/Start.kitescene", sceneYaml);

    Kite::AssetLintOptions opts{};
    opts.ProfileName = "Development";
    opts.ValidateNaniteGeometry = false;
    opts.ValidateLightingAndColorAssets = false;
    opts.ValidateM37ShaderPrewarm = false;
    auto report = Kite::AssetLinter::LintProject(projPath, opts);
    std::filesystem::remove_all(projDir, ec);
    return report;
}

void TestAssetLinterNetworkRules() {
    const auto base = std::filesystem::temp_directory_path() / "kite_m63_net_lint";

    // Clean fixture -> 0 errors, 0 warnings.
    {
        const auto rep = LintTempProject(base / "clean",
            "    - kite.net.enet\n",
            "Project:\n"
            "  NetworkSettings:\n"
            "    Backend: enet\n"
            "    BindPort: 47895\n"
            "    MaxPeers: 16\n"
            "    ServerTickRateHz: 60\n"
            "    SnapshotSendRateHz: 20\n"
            "    MaxBandwidthKBpsPerPeer: 64\n",
            "Scene: CleanNet\nEntities:\n"
            "  - Entity: 1\n"
            "    TagComponent:\n      Tag: Player\n"
            "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
            "    NetworkIdentityComponent:\n      StaticNetId: 101\n      RelevancyRadius: 150\n      UpdateRateHz: 20\n"
            "    NetworkTransformComponent:\n      SyncPosition: true\n      SyncRotation: true\n      SyncVelocity: true\n");
        Check(rep.ErrorCount == 0u && rep.WarningCount == 0u,
              "Clean network project must lint with 0 errors and 0 warnings (got " +
              std::to_string(rep.ErrorCount) + " errors, " + std::to_string(rep.WarningCount) + " warnings)");
    }

    // N001: Duplicate StaticNetId + NetworkTransformComponent without NetworkIdentityComponent.
    {
        const auto rep = LintTempProject(base / "n001",
            "    - kite.net.enet\n",
            "Project:\n  NetworkSettings:\n    Backend: enet\n    BindPort: 7777\n    MaxPeers: 16\n    ServerTickRateHz: 60\n    SnapshotSendRateHz: 20\n    MaxBandwidthKBpsPerPeer: 64\n",
            "Scene: DupNet\nEntities:\n"
            "  - Entity: 1\n"
            "    TagComponent:\n      Tag: A\n"
            "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
            "    NetworkIdentityComponent:\n      StaticNetId: 42\n      RelevancyRadius: 100\n      UpdateRateHz: 20\n"
            "  - Entity: 2\n"
            "    TagComponent:\n      Tag: B\n"
            "    TransformComponent:\n      Translation: [2, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
            "    NetworkIdentityComponent:\n      StaticNetId: 42\n      RelevancyRadius: 100\n      UpdateRateHz: 20\n"
            "  - Entity: 3\n"
            "    TagComponent:\n      Tag: OrphanTransform\n"
            "    TransformComponent:\n      Translation: [4, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
            "    NetworkTransformComponent:\n      SyncPosition: true\n");
        size_t n001Count = 0u;
        for (const auto& d : rep.Diagnostics) {
            if (d.Code == "N001" && d.Severity == Kite::CookGraphDiagnosticSeverity::Error) ++n001Count;
        }
        Check(n001Count >= 2u, "Expected >= 2 N001 errors (duplicate StaticNetId + missing NetworkIdentityComponent)");
    }

    // N002: Missing kite.net.enet plugin + out-of-range BindPort.
    {
        const auto rep = LintTempProject(base / "n002_plugin",
            "",
            "Project:\n  NetworkSettings:\n    Backend: enet\n    BindPort: 70000\n    MaxPeers: 0\n    ServerTickRateHz: 60\n    SnapshotSendRateHz: 20\n    MaxBandwidthKBpsPerPeer: 64\n",
            "Scene: Empty\nEntities:\n");
        size_t n002Count = 0u;
        for (const auto& d : rep.Diagnostics) {
            if (d.Code == "N002" && d.Severity == Kite::CookGraphDiagnosticSeverity::Error) ++n002Count;
        }
        Check(n002Count >= 3u, "Expected >= 3 N002 errors (missing plugin, invalid BindPort, MaxPeers <= 0)");
    }

    // N002: Invalid backend name.
    {
        const auto rep = LintTempProject(base / "n002_backend",
            "",
            "Project:\n  NetworkSettings:\n    Backend: quic_invalid\n    BindPort: 7777\n    MaxPeers: 8\n",
            "Scene: Empty\nEntities:\n");
        Check(HasDiagnosticCode(rep, "N002", Kite::CookGraphDiagnosticSeverity::Error),
              "Expected N002 error for invalid backend name");
    }

    // N003: UpdateRateHz > SnapshotSendRateHz and RelevancyRadius <= 0.
    {
        const auto rep = LintTempProject(base / "n003",
            "",
            "Project:\n  NetworkSettings:\n    Backend: loopback\n    BindPort: 7777\n    MaxPeers: 8\n    SnapshotSendRateHz: 15\n    MaxBandwidthKBpsPerPeer: 64\n",
            "Scene: BadRates\nEntities:\n"
            "  - Entity: 1\n"
            "    TagComponent:\n      Tag: Fast\n"
            "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
            "    NetworkIdentityComponent:\n      StaticNetId: 7\n      RelevancyRadius: 0\n      UpdateRateHz: 40\n");
        size_t n003Count = 0u;
        for (const auto& d : rep.Diagnostics) {
            if (d.Code == "N003" && d.Severity == Kite::CookGraphDiagnosticSeverity::Warning) ++n003Count;
        }
        Check(n003Count >= 2u, "Expected >= 2 N003 warnings (RelevancyRadius <= 0 and UpdateRateHz > SnapshotSendRateHz)");
    }

    // N004: Estimated baseline bandwidth exceeds MaxBandwidthKBpsPerPeer.
    {
        std::string scene = "Scene: HeavyNet\nEntities:\n";
        for (int i = 1; i <= 40; ++i) {
            scene += "  - Entity: " + std::to_string(i) + "\n"
                     "    TagComponent:\n      Tag: E" + std::to_string(i) + "\n"
                     "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
                     "    NetworkIdentityComponent:\n      StaticNetId: " + std::to_string(100 + i) +
                     "\n      RelevancyRadius: 150\n      UpdateRateHz: 20\n";
        }
        const auto rep = LintTempProject(base / "n004",
            "",
            "Project:\n  NetworkSettings:\n    Backend: loopback\n    BindPort: 7777\n    MaxPeers: 16\n    SnapshotSendRateHz: 20\n    MaxBandwidthKBpsPerPeer: 16\n",
            scene);
        Check(HasDiagnosticCode(rep, "N004", Kite::CookGraphDiagnosticSeverity::Warning),
              "Expected N004 warning when estimated replication exceeds MaxBandwidthKBpsPerPeer");
    }
}

void TestLoopback32Peer200EntitySoak(int soakTicks) {
    constexpr size_t kPeers = 32u;
    constexpr size_t kEntities = 200u;
    constexpr float kTickDt = 1.0f / 60.0f;

    Kite::NetworkSessionConfig netCfg{};
    netCfg.Backend = "loopback";
    netCfg.ProtocolVersion = 1u;
    netCfg.MaxPeers = static_cast<uint32_t>(kPeers);

    const Kite::NetworkEndpoint serverEp = Kite::NetworkEndpoint::Parse("127.0.0.1:49401");
    Kite::NetworkSession serverNet;
    std::string err;
    if (!Check(serverNet.StartServer(netCfg, serverEp, true, &err), "Soak StartServer failed: " + err)) return;

    Kite::Scene serverScene;
    auto& sRep = serverScene.GetReplicationManager();
    sRep.AttachSession(&serverNet);
    Kite::ReplicationConfig rcfg{};
    rcfg.SnapshotRateHz = 20.0f;
    rcfg.MaxBytesPerPeerPerSec = 32768u;
    sRep.SetConfig(rcfg);

    serverNet.OnPacketReceived = [&](const Kite::SessionPacketEvent& ev) {
        if (ev.Channel == static_cast<uint8_t>(Kite::NetChannel::Snapshots)) {
            sRep.HandlePacket(serverScene, ev.FromPeer, ev.Payload.data(), ev.Payload.size(), 0u, 0.0);
        }
    };

    struct ClientNode {
        std::unique_ptr<Kite::NetworkSession> Net;
        std::unique_ptr<Kite::Scene> Scene;
    };
    std::vector<ClientNode> clients;
    clients.reserve(kPeers);
    for (size_t i = 0u; i < kPeers; ++i) {
        ClientNode c{};
        c.Net = std::make_unique<Kite::NetworkSession>();
        c.Scene = std::make_unique<Kite::Scene>();
        auto& cRep = c.Scene->GetReplicationManager();
        cRep.AttachSession(c.Net.get());
        Kite::NetworkSession* netPtr = c.Net.get();
        Kite::Scene* scenePtr = c.Scene.get();
        netPtr->OnPacketReceived = [scenePtr](const Kite::SessionPacketEvent& ev) {
            if (ev.Channel == static_cast<uint8_t>(Kite::NetChannel::Snapshots) ||
                ev.Channel == static_cast<uint8_t>(Kite::NetChannel::Control)) {
                scenePtr->GetReplicationManager().HandlePacket(
                    *scenePtr, ev.FromPeer, ev.Payload.data(), ev.Payload.size(), 0u, 0.0);
            }
        };
        Check(c.Net->Connect(netCfg, serverEp, &err), "Soak client " + std::to_string(i) + " connect failed: " + err);
        clients.push_back(std::move(c));
    }

    // Complete handshakes before applying steady-state 80 ms RTT / 3% loss fault profile.
    for (int i = 0; i < 30 && serverNet.GetConnectedPeerCount() < kPeers; ++i) {
        serverNet.Tick(kTickDt);
        for (auto& c : clients) c.Net->Tick(kTickDt);
    }
    if (!Check(serverNet.GetConnectedPeerCount() == kPeers,
               "Soak handshake failed: connected=" + std::to_string(serverNet.GetConnectedPeerCount()))) {
        return;
    }

    Kite::NetworkFaultConfig fault{};
    fault.LatencyMs = 40.0f; // 40 ms one-way = 80 ms RTT
    fault.PacketLossPct = 3.0f;
    fault.Seed = 6304u;
    serverNet.SetFaultConfig(fault);
    for (size_t i = 0u; i < kPeers; ++i) {
        Kite::NetworkFaultConfig cf = fault;
        cf.Seed = 6304u + static_cast<uint64_t>(i + 1u);
        clients[i].Net->SetFaultConfig(cf);
        const float angle = static_cast<float>(i) * (6.2831853f / static_cast<float>(kPeers));
        sRep.SetPeerViewPosition(clients[i].Net->GetLocalPeerId(),
                                 glm::dvec3(std::cos(angle) * 20.0f, 0.0f, std::sin(angle) * 20.0f));
    }

    std::vector<Kite::Entity> entities;
    entities.reserve(kEntities);
    for (size_t i = 0u; i < kEntities; ++i) {
        auto e = serverScene.CreateEntity("SoakEnt_" + std::to_string(i));
        auto& nid = e.AddComponent<Kite::NetworkIdentityComponent>();
        nid.RelevancyRadius = 80.0f;
        nid.UpdateRateHz = 20.0f;
        e.AddComponent<Kite::NetworkTransformComponent>();
        const float x = static_cast<float>(i % 20u) * 5.0f - 50.0f;
        const float z = static_cast<float>(i / 20u) * 10.0f - 50.0f;
        e.GetComponent<Kite::TransformComponent>().Translation = glm::vec3(x, 0.0f, z);
        sRep.EnsureNetId(serverScene, static_cast<entt::entity>(e));
        entities.push_back(e);
    }

    const auto start = std::chrono::steady_clock::now();
    for (int tick = 0; tick < soakTicks; ++tick) {
        const float t = static_cast<float>(tick) * kTickDt;
        // Move a deterministic subset of entities each tick to trigger delta snapshots.
        for (size_t eIdx = static_cast<size_t>(tick % 10); eIdx < kEntities; eIdx += 10u) {
            auto& tr = entities[eIdx].GetComponent<Kite::TransformComponent>();
            tr.Translation.y = std::sin(t * 2.0f + static_cast<float>(eIdx) * 0.1f) * 1.5f;
        }
        sRep.TickServer(serverScene, kTickDt, static_cast<uint64_t>(tick));
        serverNet.Tick(kTickDt);
        for (auto& c : clients) c.Net->Tick(kTickDt);
    }
    const auto end = std::chrono::steady_clock::now();
    const double totalMs = std::chrono::duration<double, std::milli>(end - start).count();
    const double avgTickMs = totalMs / static_cast<double>(soakTicks);

    const auto& m = sRep.GetMetrics();
    std::cout << std::fixed << std::setprecision(3)
              << "[M63_SOAK] peers=" << kPeers
              << " entities=" << kEntities
              << " ticks=" << soakTicks
              << " avg_tick_ms=" << avgTickMs
              << " total_bytes=" << m.BytesSentTotal
              << " spawns=" << m.SpawnsSent
              << " deltas=" << m.DeltaSnapshotsSent
              << " full=" << m.FullSnapshotsSent
              << " acks=" << m.AcksReceived
              << "\n";

    Check(m.SpawnsSent > 0u, "Soak must emit entity spawns");
    Check(m.DeltaSnapshotsSent > 0u || m.FullSnapshotsSent > 0u, "Soak must emit snapshots");
    Check(m.BytesSentTotal > 0u, "Soak must transmit bytes");
    Check(serverNet.GetConnectedPeerCount() == kPeers, "All 32 peers must remain connected through soak");
}

} // namespace

int main(int argc, char** argv) {
    int soakTicks = 60;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg.rfind("--ticks=", 0) == 0) {
            const int parsed = std::atoi(std::string(arg.substr(8)).c_str());
            if (parsed > 0) soakTicks = parsed;
        }
    }

    Kite::RegisterCoreEngineSubsystems();
    std::string subErr;
    if (!Check(Kite::EngineSubsystemRegistry::Get().InitAll(&subErr), "InitAll failed: " + subErr)) return 1;

    TestAssetLinterNetworkRules();
    TestLoopback32Peer200EntitySoak(soakTicks);

    Kite::EngineSubsystemRegistry::Get().ShutdownAll();
    if (g_Failures != 0) {
        std::cerr << "[SUMMARY] KiteM63NetworkCookerAndSoakTests FAILED (" << g_Failures << " failures)\n";
        return 1;
    }
    std::cout << "[SUMMARY] KiteM63NetworkCookerAndSoakTests PASS\n";
    return 0;
}
