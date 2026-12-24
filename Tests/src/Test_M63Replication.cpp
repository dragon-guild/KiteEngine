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

#include <Kite/BitStream.hpp>
#include <Kite/Components.hpp>
#include <Kite/EngineSubsystem.hpp>
#include <Kite/EngineSubsystems.hpp>
#include <Kite/NetworkSession.hpp>
#include <Kite/PropertyReflection.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneReplicationManager.hpp>

#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>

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

void TestReflectionDeltaSavings() {
    Kite::Scene scene;
    auto ent = scene.CreateEntity("Hero");
    auto& id = ent.AddComponent<Kite::NetworkIdentityComponent>();
    id.OwnerPeerId = 2u;
    auto& nt = ent.AddComponent<Kite::NetworkTransformComponent>();
    nt.LastVelocity = glm::vec3(1.0f, 0.0f, 2.0f);
    ent.GetComponent<Kite::TransformComponent>().Translation = glm::vec3(10.0f, 2.0f, -5.0f);

    const auto* desc = Kite::ReflectionRegistry::Get().FindType("NetworkTransformComponent");
    if (!Check(desc != nullptr, "NetworkTransformComponent must be registered in ReflectionRegistry")) return;
    int replicatedCount = 0;
    for (const auto& p : desc->Properties) {
        if (p.IsReplicated()) ++replicatedCount;
    }
    Check(replicatedCount >= 5, "Expected >= 5 replicated properties on NetworkTransformComponent");

    auto& rep = scene.GetReplicationManager();
    const uint64_t nid = rep.EnsureNetId(scene, static_cast<entt::entity>(ent));
    Check(nid != 0u, "EnsureNetId returned 0");

    auto fullPkt = rep.BuildEntitySnapshotPacket(scene, nid, 1u, true, 2u);
    Kite::Scene clientScene;
    Check(clientScene.GetReplicationManager().HandlePacket(clientScene, 1u, fullPkt.data(), fullPkt.size(), 1u, 0.0),
          "Client failed to decode FullSnapshot");
    // Simulate ACK arriving on server.
    Kite::BitWriter ack(24u);
    ack.WriteUInt8(static_cast<uint8_t>(Kite::ReplicationPacketKind::SnapshotAck));
    ack.WriteUInt64(nid);
    ack.WriteUInt32(1u);
    Check(rep.HandlePacket(scene, 2u, ack.GetBuffer().data(), ack.GetByteCount(), 1u, 0.0),
          "Server failed to process SnapshotAck");

    auto deltaPkt = rep.BuildEntitySnapshotPacket(scene, nid, 2u, false, 2u);
    Check(!deltaPkt.empty() && deltaPkt.size() < fullPkt.size(),
          "Unchanged delta snapshot must be strictly smaller than full snapshot (" +
          std::to_string(deltaPkt.size()) + " vs " + std::to_string(fullPkt.size()) + ")");
}

void TestSpawnDespawnAoiAndBudget() {
    Kite::NetworkSessionConfig cfg{};
    cfg.Backend = "loopback";
    cfg.MaxPeers = 8u;

    Kite::NetworkSession serverNet;
    Kite::NetworkSession clientNet;
    std::string err;
    Check(serverNet.StartServer(cfg, Kite::NetworkEndpoint::Parse("127.0.0.1:49201"), true, &err), err);
    Check(clientNet.Connect(cfg, Kite::NetworkEndpoint::Parse("127.0.0.1:49201"), &err), err);

    Kite::NetworkFaultConfig fault{};
    fault.LatencyMs = 20.0f;
    fault.PacketLossPct = 10.0f;
    fault.Seed = 6302u;
    serverNet.SetFaultConfig(fault);
    clientNet.SetFaultConfig(fault);

    Kite::Scene serverScene;
    Kite::Scene clientScene;
    auto& sRep = serverScene.GetReplicationManager();
    auto& cRep = clientScene.GetReplicationManager();
    sRep.AttachSession(&serverNet);
    cRep.AttachSession(&clientNet);

    Kite::ReplicationConfig rcfg{};
    rcfg.SnapshotRateHz = 30.0f;
    rcfg.MaxBytesPerPeerPerSec = 4096u;
    sRep.SetConfig(rcfg);

    serverNet.OnPacketReceived = [&](const Kite::SessionPacketEvent& ev) {
        if (ev.Channel == static_cast<uint8_t>(Kite::NetChannel::Snapshots)) {
            sRep.HandlePacket(serverScene, ev.FromPeer, ev.Payload.data(), ev.Payload.size(), 0u, 0.0);
        }
    };
    clientNet.OnPacketReceived = [&](const Kite::SessionPacketEvent& ev) {
        if (ev.Channel == static_cast<uint8_t>(Kite::NetChannel::Snapshots) ||
            ev.Channel == static_cast<uint8_t>(Kite::NetChannel::Control)) {
            cRep.HandlePacket(clientScene, ev.FromPeer, ev.Payload.data(), ev.Payload.size(), 0u, 0.0);
        }
    };

    for (int i = 0; i < 20; ++i) {
        serverNet.Tick(0.016f);
        clientNet.Tick(0.016f);
    }
    const Kite::PeerId clientPeer = clientNet.GetLocalPeerId();
    Check(clientPeer != Kite::kInvalidPeerId && serverNet.GetConnectedPeerCount() == 1u,
          "Replication loopback handshake failed");

    // Near entity (inside AOI) and far entity (outside AOI).
    auto nearEnt = serverScene.CreateEntity("NearActor");
    auto& nearId = nearEnt.AddComponent<Kite::NetworkIdentityComponent>();
    nearId.RelevancyRadius = 50.0f;
    nearEnt.AddComponent<Kite::NetworkTransformComponent>();
    nearEnt.GetComponent<Kite::TransformComponent>().Translation = glm::vec3(10.0f, 0.0f, 0.0f);
    const uint64_t nearNid = sRep.EnsureNetId(serverScene, static_cast<entt::entity>(nearEnt));

    auto farEnt = serverScene.CreateEntity("FarActor");
    auto& farId = farEnt.AddComponent<Kite::NetworkIdentityComponent>();
    farId.RelevancyRadius = 50.0f;
    farEnt.AddComponent<Kite::NetworkTransformComponent>();
    farEnt.GetComponent<Kite::TransformComponent>().Translation = glm::vec3(200.0f, 0.0f, 0.0f);
    const uint64_t farNid = sRep.EnsureNetId(serverScene, static_cast<entt::entity>(farEnt));

    sRep.SetPeerViewPosition(clientPeer, glm::dvec3(0.0));
    for (int i = 0; i < 60; ++i) {
        sRep.TickServer(serverScene, 0.016f, static_cast<uint64_t>(i));
        serverNet.Tick(0.016f);
        clientNet.Tick(0.016f);
    }
    Check(cRep.FindEntityByNetId(nearNid) != entt::null, "Near entity must replicate into client scene");
    Check(cRep.FindEntityByNetId(farNid) == entt::null, "Far entity must be AOI-culled");
    Check(sRep.GetMetrics().LastEntitiesCulledAOI >= 1u, "AOI culling metric must increment");

    // Move far entity inside AOI radius -> should spawn and converge.
    farEnt.GetComponent<Kite::TransformComponent>().Translation = glm::vec3(25.0f, 0.0f, 0.0f);
    for (int i = 0; i < 60; ++i) {
        sRep.TickServer(serverScene, 0.016f, static_cast<uint64_t>(60 + i));
        serverNet.Tick(0.016f);
        clientNet.Tick(0.016f);
    }
    Check(cRep.FindEntityByNetId(farNid) != entt::null, "Far entity moving inside AOI must replicate");

    // Bandwidth budget check with 60 entities under tight 512 B/s cap.
    Kite::ReplicationConfig tight{};
    tight.SnapshotRateHz = 30.0f;
    tight.MaxBytesPerPeerPerSec = 512u;
    sRep.SetConfig(tight);
    for (int i = 0; i < 60; ++i) {
        auto e = serverScene.CreateEntity("Stress_" + std::to_string(i));
        auto& eid = e.AddComponent<Kite::NetworkIdentityComponent>();
        eid.RelevancyRadius = 500.0f;
        eid.UpdateRateHz = 30.0f;
        e.AddComponent<Kite::NetworkTransformComponent>();
        sRep.EnsureNetId(serverScene, static_cast<entt::entity>(e));
    }
    sRep.TickServer(serverScene, 0.05f, 200u);
    Check(sRep.GetMetrics().LastEntitiesBudgetDeferred > 0u,
          "Tight bandwidth cap must defer excess entities via PriorityAccumulator");
}

} // namespace

int main() {
    Kite::RegisterCoreEngineSubsystems();
    std::string subErr;
    if (!Check(Kite::EngineSubsystemRegistry::Get().InitAll(&subErr), "InitAll failed: " + subErr)) return 1;
    TestReflectionDeltaSavings();
    TestSpawnDespawnAoiAndBudget();
    Kite::EngineSubsystemRegistry::Get().ShutdownAll();
    if (g_Failures != 0) {
        std::cerr << "[SUMMARY] KiteM63ReplicationTests FAILED (" << g_Failures << " failures)\n";
        return 1;
    }
    std::cout << "[SUMMARY] KiteM63ReplicationTests PASS\n";
    return 0;
}
