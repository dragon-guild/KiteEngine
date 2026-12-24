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
#include <Kite/NetworkPrediction.hpp>
#include <Kite/NetworkRpcAndSync.hpp>
#include <Kite/NetworkSession.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneReplicationManager.hpp>
#include <Kite/SceneWeatherState.hpp>
#include <Kite/ScriptRegistry.hpp>
#include <Kite/ScriptableEntity.hpp>

#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

static_assert(Kite::KITE_SCRIPT_ABI_VERSION == 5, "M63 must preserve KITE_SCRIPT_ABI_VERSION == 5");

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

class NetTestScript : public Kite::ScriptableEntity {};

void TestPredictionReconciliationAndInterpolation() {
    Kite::PredictedCharacterState start{};
    start.TickIndex = 0u;
    Kite::ClientPredictionController clientPred;
    clientPred.Reset(start);
    Kite::PredictedCharacterState serverState = start;

    for (uint64_t t = 1u; t <= 20u; ++t) {
        Kite::NetworkInputCommand cmd{};
        cmd.TickIndex = t;
        cmd.MoveAxis = { 0.0f, 1.0f };
        cmd.Dt = 1.0f / 60.0f;
        clientPred.PredictTick(cmd);
        if (t <= 10u) serverState = Kite::StepCharacterKinematics(serverState, cmd);
    }

    // Matching authoritative state -> zero correction.
    Check(!clientPred.ReconcileFromServer(serverState, 0.05f),
          "Matching server state should not trigger correction");

    // Inject authoritative displacement (e.g., server knockback) -> must rewind/replay and smooth.
    Kite::PredictedCharacterState knocked = serverState;
    knocked.Position.x += 1.5;
    Check(clientPred.ReconcileFromServer(knocked, 0.05f) && clientPred.GetCorrectionCount() == 1u,
          "Divergent server state must trigger rewind/replay reconciliation");
    Check(std::fabs(clientPred.GetState().Position.x - 1.5) < 1e-4,
          "Replayed state must converge onto server X offset");
    Check(std::fabs(clientPred.GetVisualErrorOffset().x) > 1.0f,
          "Visual error offset must absorb reconciliation snap");
    clientPred.UpdateVisualSmoothing(0.25f, 12.0f);
    Check(std::fabs(clientPred.GetVisualErrorOffset().x) < 0.2f,
          "Visual error offset must decay smoothly over time");

    // Remote proxy snapshot interpolation + bounded extrapolation.
    Kite::NetworkTransformComponent nt{};
    nt.InterpDelayMs = 100.0f;
    nt.MaxExtrapolationMs = 150.0f;
    nt.SnapshotBuffer.push_back({ 1u, 0.0, glm::dvec3(0.0, 0.0, 0.0), glm::quat(1, 0, 0, 0), glm::vec3(10, 0, 0), {} });
    nt.SnapshotBuffer.push_back({ 2u, 0.2, glm::dvec3(2.0, 0.0, 0.0), glm::quat(1, 0, 0, 0), glm::vec3(10, 0, 0), {} });
    glm::dvec3 outPos{};
    glm::quat outRot{};
    Check(Kite::SampleInterpolatedTransform(nt, 0.2, outPos, outRot) && std::fabs(outPos.x - 1.0) < 1e-4,
          "Interpolation at midpoint must return x=1.0");
    Check(Kite::SampleInterpolatedTransform(nt, 1.0, outPos, outRot) && std::fabs(outPos.x - 3.5) < 1e-4,
          "Extrapolation must clamp to MaxExtrapolationMs=150ms (2.0 + 10*0.15 = 3.5)");
}

void TestRpcWeatherAudioAiAndAbiV5Helpers() {
    Kite::NetworkSessionConfig cfg{};
    cfg.Backend = "loopback";
    Kite::NetworkSession serverNet;
    Kite::NetworkSession clientNet;
    std::string err;
    Check(serverNet.StartServer(cfg, Kite::NetworkEndpoint::Parse("127.0.0.1:49301"), true, &err), err);
    Check(clientNet.Connect(cfg, Kite::NetworkEndpoint::Parse("127.0.0.1:49301"), &err), err);

    Kite::NetworkRpcDispatcher serverRpc;
    Kite::NetworkRpcDispatcher clientRpc;
    serverRpc.AttachSession(&serverNet);
    clientRpc.AttachSession(&clientNet);

    int serverFireCount = 0;
    std::string gotCue;
    glm::vec3 gotPos{};
    float gotGain = 0.0f;

    serverRpc.RegisterHandler("gameplay.fire", [&](const Kite::RpcInvocation&) { ++serverFireCount; });
    clientRpc.RegisterHandler("audio.play_cue", [&](const Kite::RpcInvocation& inv) {
        Kite::UnpackSoundCueRpcPayload(inv.Payload, gotCue, gotPos, gotGain);
    });

    serverNet.OnPacketReceived = [&](const Kite::SessionPacketEvent& ev) {
        serverRpc.HandlePacket(ev.FromPeer, ev.Payload.data(), ev.Payload.size(), [](uint64_t nid) {
            return (nid == 99u) ? 2u : 0u;
        });
    };
    clientNet.OnPacketReceived = [&](const Kite::SessionPacketEvent& ev) {
        clientRpc.HandlePacket(ev.FromPeer, ev.Payload.data(), ev.Payload.size());
    };

    for (int i = 0; i < 20; ++i) {
        serverNet.Tick(0.01f);
        clientNet.Tick(0.01f);
    }

    Kite::Scene serverScene;
    serverScene.GetReplicationManager().AttachSession(&serverNet);
    auto ent = serverScene.CreateEntity("OwnedActor");
    auto& id = ent.AddComponent<Kite::NetworkIdentityComponent>();
    id.NetId = 99u;
    id.OwnerPeerId = clientNet.GetLocalPeerId();

    NetTestScript script;
    script.SetEntity(ent);
    Check(script.IsServer() && !script.IsClient() && script.HasAuthority(),
          "ABI-v5 ScriptableEntity server authority helpers mismatch");
    Check(script.GetLocalPeerId() == Kite::kServerPeerId, "GetLocalPeerId mismatch on server");

    Check(clientRpc.SendServerRpc(99u, "gameplay.fire", {}), "SendServerRpc failed");
    Check(Kite::BroadcastSoundCueRpc(serverRpc, "audio/SC_Lyra_Footstep.kiteasset", glm::vec3(3.0f, 1.0f, -2.0f), 0.75f),
          "BroadcastSoundCueRpc failed");
    for (int i = 0; i < 20; ++i) {
        serverNet.Tick(0.01f);
        clientNet.Tick(0.01f);
    }
    Check(serverFireCount == 1, "Server RPC must dispatch once for owning peer");
    Check(gotCue == "audio/SC_Lyra_Footstep.kiteasset" && std::fabs(gotPos.x - 3.0f) < 1e-4f && std::fabs(gotGain - 0.75f) < 0.01f,
          "Multicast audio SoundCue RPC mismatch");

    // Unauthorized sender must be rejected.
    std::vector<uint8_t> forged;
    {
        Kite::BitWriter fw;
        fw.WriteUInt8(0u); fw.WriteUInt64(99u); fw.WriteString("gameplay.fire"); fw.WriteVarUInt(0u);
        forged = fw.TakeBuffer();
    }
    Check(!serverRpc.HandlePacket(777u, forged.data(), forged.size(), [](uint64_t) { return 2u; }),
          "Unauthorized peer Server RPC must be rejected");

    // M62 Weather sync compactness (<= 32 bytes/packet).
    Kite::WeatherSyncPacket wp{};
    wp.TimeOfDayHours = 17.5f;
    wp.ActivePreset = 4u;
    wp.TargetPreset = 4u;
    wp.BlendAlpha = 0.85f;
    wp.ForecastSeed = 2026u;
    wp.LightningSeq = 3u;
    wp.LightningDistanceM = 450.0f;
    const auto wbytes = Kite::PackWeatherSyncPacket(wp);
    Check(!wbytes.empty() && wbytes.size() <= 32u,
          "Weather sync packet must fit in <= 32 bytes, got " + std::to_string(wbytes.size()));
    Kite::WeatherSyncPacket wpOut{};
    Check(Kite::UnpackWeatherSyncPacket(wbytes.data(), wbytes.size(), wpOut) &&
          wpOut.ActivePreset == 4u && wpOut.ForecastSeed == 2026u && wpOut.LightningSeq == 3u,
          "Weather sync round-trip mismatch");
    Kite::ApplyWeatherSyncToScene(serverScene, wpOut);
    Check(serverScene.GetWeatherState().GetActivePrecipitation() != nullptr &&
          serverScene.GetWeatherState().GetActivePrecipitation()->Enabled,
          "ApplyWeatherSyncToScene must enable precipitation state");

    // M60 AI server-only & M61 headless audio guards.
    Check(Kite::ShouldTickAISimulation(nullptr), "Single-player must tick AI");
    Check(Kite::ShouldTickAISimulation(&serverNet), "Server must tick AI");
    Check(!Kite::ShouldTickAISimulation(&clientNet), "Client must not tick server-authoritative AI");
    Check(!Kite::ShouldInitializeAudioDevice(true) && Kite::ShouldInitializeAudioDevice(false),
          "Headless dedicated server must disable audio device");
}

} // namespace

int main() {
    TestPredictionReconciliationAndInterpolation();
    TestRpcWeatherAudioAiAndAbiV5Helpers();
    if (g_Failures != 0) {
        std::cerr << "[SUMMARY] KiteM63PredictionAndRpcTests FAILED (" << g_Failures << " failures)\n";
        return 1;
    }
    std::cout << "[SUMMARY] KiteM63PredictionAndRpcTests PASS\n";
    return 0;
}
