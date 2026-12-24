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

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <Kite/BitStream.hpp>
#include <Kite/EngineSubsystem.hpp>
#include <Kite/EngineSubsystems.hpp>
#include <Kite/NetworkSession.hpp>
#include <Kite/NetworkTransport.hpp>
#include <Kite/PluginRuntime.hpp>
#include <Kite/PluginSDK.hpp>
#include <Kite/PluginServices.hpp>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <thread>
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

void TestBitStreamAndQuantization() {
    Kite::BitWriter w;
    w.WriteBool(true);
    w.WriteBits(0x2Au, 6u);
    w.WriteVarInt(-123456789LL);
    w.WriteVarInt(987654321LL);
    w.WriteQuantizedFloat(12.34f, -100.0f, 100.0f, 16u);
    const glm::dvec3 origin{ 1000000.0, 200.0, -500000.0 };
    const glm::dvec3 worldPos = origin + glm::dvec3(42.125, -3.5, 88.75);
    w.WriteLwcPosition(worldPos, origin, 512.0f, 24u);
    const glm::quat qIn = glm::normalize(glm::angleAxis(1.13f, glm::normalize(glm::vec3(0.3f, 0.9f, -0.2f))));
    const size_t qStartBits = w.GetBitCount();
    w.WriteSmallest3Quat(qIn);
    Check(w.GetBitCount() - qStartBits == 48u, "Smallest-3 quaternion must encode in exactly 48 bits");
    w.WriteString("kite-net-v1");
    Check(!w.HasError(), "BitWriter reported error on valid writes");

    Kite::BitReader r(w.GetBuffer().data(), w.GetByteCount());
    Check(r.ReadBool() == true, "ReadBool mismatch");
    Check(r.ReadBits(6u) == 0x2Au, "ReadBits mismatch");
    Check(r.ReadVarInt() == -123456789LL, "Negative ReadVarInt mismatch");
    Check(r.ReadVarInt() == 987654321LL, "Positive ReadVarInt mismatch");
    Check(std::fabs(r.ReadQuantizedFloat(-100.0f, 100.0f, 16u) - 12.34f) < 0.01f, "Quantized float error too large");
    const glm::dvec3 outPos = r.ReadLwcPosition(origin, 512.0f, 24u);
    Check(glm::length(outPos - worldPos) < 0.002, "LWC position quantization drift too large");
    const glm::quat qOut = r.ReadSmallest3Quat();
    Check(std::fabs(glm::dot(qIn, qOut)) > 0.9999f, "Smallest-3 quaternion precision below 0.9999 dot");
    std::string text;
    Check(r.ReadString(text) && text == "kite-net-v1", "ReadString mismatch");
    Check(!r.HasError(), "BitReader reported error on valid stream");

    // Truncated/hostile reads must fail cleanly without UB or crashes.
    const uint8_t tiny[2]{ 0xFF, 0xFF };
    Kite::BitReader bad(tiny, sizeof(tiny));
    std::string badStr;
    Check(!bad.ReadString(badStr, 1024u) && bad.HasError(), "Hostile oversized string length must set HasError()");
    Kite::BitReader over(tiny, sizeof(tiny));
    (void)over.ReadUInt64();
    Check(over.HasError(), "Over-read must set HasError()");
}

void TestLoopbackFaultInjectionAndSession() {
    Kite::NetworkSessionConfig cfg{};
    cfg.Backend = "loopback";
    cfg.ProtocolVersion = 1u;
    cfg.MaxPeers = 8u;

    Kite::NetworkSession server;
    Kite::NetworkSession client;
    std::string err;
    Check(server.StartServer(cfg, Kite::NetworkEndpoint::Parse("127.0.0.1:49101"), true, &err),
          "Loopback StartServer failed: " + err);
    Check(client.Connect(cfg, Kite::NetworkEndpoint::Parse("127.0.0.1:49101"), &err),
          "Loopback Connect failed: " + err);

    Kite::NetworkFaultConfig fault{};
    fault.LatencyMs = 60.0f;
    fault.JitterMs = 60.0f; // 120 ms peak-to-peak jitter window
    fault.PacketLossPct = 10.0f;
    fault.ReorderPct = 20.0f;
    fault.Seed = 6301u;
    server.SetFaultConfig(fault);
    client.SetFaultConfig(fault);

    std::vector<uint32_t> recvSeq;
    server.OnPacketReceived = [&](const Kite::SessionPacketEvent& ev) {
        Kite::BitReader r(ev.Payload.data(), ev.Payload.size());
        recvSeq.push_back(r.ReadUInt32());
    };

    for (int i = 0; i < 40; ++i) {
        server.Tick(0.02f);
        client.Tick(0.02f);
    }
    Check(client.IsConnected() && server.GetConnectedPeerCount() == 1u,
          "Loopback handshake failed under 10% loss + 120ms jitter");

    constexpr uint32_t kMsgCount = 30u;
    for (uint32_t i = 1u; i <= kMsgCount; ++i) {
        Kite::BitWriter pw(8u);
        pw.WriteUInt32(i);
        client.SendToServer(static_cast<uint8_t>(Kite::NetChannel::ReliableRPC),
                            Kite::SendFlags::ReliableOrdered, pw.GetBuffer().data(), pw.GetByteCount());
    }
    for (int i = 0; i < 120; ++i) {
        server.Tick(0.02f);
        client.Tick(0.02f);
    }
    Check(recvSeq.size() == kMsgCount,
          "Expected all " + std::to_string(kMsgCount) + " ReliableOrdered packets, got " + std::to_string(recvSeq.size()));
    for (uint32_t i = 0u; i < recvSeq.size(); ++i) {
        Check(recvSeq[i] == i + 1u, "ReliableOrdered sequence out of order at index " + std::to_string(i));
    }

    // Protocol mismatch must be rejected cleanly.
    Kite::NetworkSessionConfig badCfg = cfg;
    badCfg.ProtocolVersion = 99u;
    Kite::NetworkSession badClient;
    Check(badClient.Connect(badCfg, Kite::NetworkEndpoint::Parse("127.0.0.1:49101"), &err), "Bad client connect init failed");
    for (int i = 0; i < 20; ++i) {
        server.Tick(0.02f);
        badClient.Tick(0.02f);
    }
    Check(!badClient.IsConnected() && badClient.GetLastDisconnectReason() == 1001u,
          "Protocol mismatch must be rejected with reason 1001");
}

struct MockTransportState {
    int Created = 0;
    int Destroyed = 0;
};

static MockTransportState g_MockState;

const char* CurrentCfg() noexcept {
#ifdef NDEBUG
    return "Release";
#else
    return "Debug";
#endif
}

const Kite::PluginRuntime::PluginDescriptor* MockDesc() noexcept {
    static const Kite::PluginRuntime::PluginDescriptor d{
        sizeof(Kite::PluginRuntime::PluginDescriptor),
        Kite::PluginRuntime::kPluginAbiVersion,
        "test.mocknet", "MockNet",
        CurrentCfg(),
        KiteRuntimeHost_SdkFingerprint(),
        KiteRuntimeHost_ToolchainFingerprint()
    };
    return &d;
}

bool MockStart(const Kite::PluginRuntime::PluginHostApi* host) noexcept {
    const auto* svc = static_cast<const Kite::SDK::NetworkTransportService*>(
        host->get_service(host->user_data, Kite::SDK::NetworkTransportServiceId,
                          sizeof(Kite::SDK::NetworkTransportService)));
    if (!svc || !svc->RegisterTransportProvider) return false;
    Kite::SDK::NetworkTransportProviderV1 p{};
    p.StructSize = sizeof(p);
    p.Version = Kite::SDK::Version;
    p.BackendName = "mocknet";
    p.Capabilities = static_cast<uint32_t>(Kite::TransportCapabilities::SupportsChannels);
    p.User = &g_MockState;
    p.CreateInstance = [](void* u) -> void* { static_cast<MockTransportState*>(u)->Created++; return u; };
    p.DestroyInstance = [](void* u, void*) { static_cast<MockTransportState*>(u)->Destroyed++; };
    return svc->RegisterTransportProvider(svc->User, host->owner_id, &p);
}

void MockStop() noexcept {}

void TestService13RegistrationAndUnload() {
    g_MockState = {};
    Kite::RegisterCoreEngineSubsystems();
    auto& subs = Kite::EngineSubsystemRegistry::Get();
    std::string err;
    Check(subs.InitAll(&err), "InitAll failed: " + err);
    {
        Kite::PluginRuntime::RegistrationRegistry reg;
        Kite::PluginServiceSession session(reg);
        Check(session.Bind(err), "PluginServiceSession::Bind failed: " + err);

        Kite::PluginRuntime::LoadRequest req{};
        req.Expected.PluginId = "test.mocknet";
        req.Expected.ModuleName = "MockNet";
        req.Expected.Kind = Kite::Plugin::ModuleKind::Runtime;
        req.Expected.Product = Kite::Plugin::ProductKind::Runtime;
        req.Expected.Configuration = CurrentCfg();
        req.Expected.SdkFingerprint = KiteRuntimeHost_SdkFingerprint();
        req.Expected.ToolchainFingerprint = KiteRuntimeHost_ToolchainFingerprint();
        session.Attach(req);

        Kite::PluginRuntime::NativePlugin plugin;
        Kite::PluginRuntime::StaticModule mod{ &MockDesc, &MockStart, &MockStop };
        const bool loaded = plugin.LoadStatic(req, mod, reg, err);
        Check(loaded, "MockNet LoadStatic failed: " + err);
        Check(Kite::NetworkTransportRegistry::HasBackend("mocknet"),
              "Service 13 must register 'mocknet' in NetworkTransportRegistry");

        {
            auto inst = Kite::NetworkTransportRegistry::Create("mocknet");
            Check(inst != nullptr && inst->GetBackendName() == "mocknet",
                  "NetworkTransportRegistry::Create('mocknet') failed");
        }
        Check(g_MockState.Created == 1 && g_MockState.Destroyed == 1,
              "Mock transport create/destroy lifecycle mismatch");

        plugin.Stop();
        Check(!Kite::NetworkTransportRegistry::HasBackend("mocknet"),
              "StopOwner must unregister 'mocknet' cleanly");
    }
    subs.ShutdownAll();
}

void TestNetENetLocalhostRoundTrip() {
    using FnDesc = const Kite::PluginRuntime::PluginDescriptor* (*)() noexcept;
    using FnStart = bool (*)(const Kite::PluginRuntime::PluginHostApi*) noexcept;
    using FnStop = void (*)() noexcept;

    const int wlen = MultiByteToWideChar(CP_UTF8, 0, KITE_TEST_NET_ENET_DLL_PATH, -1, nullptr, 0);
    std::wstring wpath(static_cast<std::size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, KITE_TEST_NET_ENET_DLL_PATH, -1, wpath.data(), wlen);
    HMODULE modHandle = LoadLibraryExW(wpath.c_str(), nullptr,
                                       LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!Check(modHandle != nullptr, "Failed to load KiteTestNetENetRuntimeDll")) return;

    static FnDesc s_Desc = reinterpret_cast<FnDesc>(GetProcAddress(modHandle, "kite_plugin_get_descriptor"));
    static FnStart s_Start = reinterpret_cast<FnStart>(GetProcAddress(modHandle, "kite_plugin_start"));
    static FnStop s_Stop = reinterpret_cast<FnStop>(GetProcAddress(modHandle, "kite_plugin_stop"));
    if (!Check(s_Desc && s_Start && s_Stop, "Missing NetENet plugin entrypoints")) {
        FreeLibrary(modHandle);
        return;
    }

    Kite::RegisterCoreEngineSubsystems();
    auto& subs = Kite::EngineSubsystemRegistry::Get();
    std::string err;
    Check(subs.InitAll(&err), "InitAll for NetENet failed: " + err);
    {
        Kite::PluginRuntime::RegistrationRegistry reg;
        Kite::PluginServiceSession session(reg);
        Check(session.Bind(err), "Bind for NetENet failed: " + err);

        Kite::PluginRuntime::LoadRequest req{};
        req.Expected.PluginId = "kite.net.enet";
        req.Expected.ModuleName = "NetENetRuntime";
        req.Expected.Kind = Kite::Plugin::ModuleKind::Runtime;
        req.Expected.Product = Kite::Plugin::ProductKind::Runtime;
#ifdef NDEBUG
        req.Expected.Configuration = CurrentCfg();
#else
        req.Expected.Configuration = "Debug";
#endif
        req.Expected.SdkFingerprint = KiteRuntimeHost_SdkFingerprint();
        req.Expected.ToolchainFingerprint = KiteRuntimeHost_ToolchainFingerprint();
        session.Attach(req);

        Kite::PluginRuntime::NativePlugin plugin;
        Kite::PluginRuntime::StaticModule mod{
            []() noexcept { return s_Desc(); },
            [](const Kite::PluginRuntime::PluginHostApi* h) noexcept { return s_Start(h); },
            []() noexcept { s_Stop(); }
        };
        const bool loaded = plugin.LoadStatic(req, mod, reg, err);
        if (!Check(loaded, "NetENet LoadStatic failed: " + err)) {
            subs.ShutdownAll();
            FreeLibrary(modHandle);
            return;
        }
        Check(Kite::NetworkTransportRegistry::HasBackend("enet"),
              "Plugins/NetENet must register backend 'enet'");

        {
            Kite::NetworkSessionConfig cfg{};
            cfg.Backend = "enet";
            cfg.ProtocolVersion = 1u;
            cfg.MaxPeers = 8u;
            Kite::NetworkSession server;
            Kite::NetworkSession client;
            Check(server.StartServer(cfg, Kite::NetworkEndpoint::Parse("127.0.0.1:47891"), true, &err),
                  "NetENet StartServer failed: " + err);
            Check(client.Connect(cfg, Kite::NetworkEndpoint::Parse("127.0.0.1:47891"), &err),
                  "NetENet Connect failed: " + err);

            uint32_t serverGot = 0u, clientGot = 0u;
            server.OnPacketReceived = [&](const Kite::SessionPacketEvent& ev) {
                Kite::BitReader r(ev.Payload.data(), ev.Payload.size());
                serverGot = r.ReadUInt32();
                Kite::BitWriter echo(8u);
                echo.WriteUInt32(serverGot + 100u);
                server.SendToPeer(ev.FromPeer, static_cast<uint8_t>(Kite::NetChannel::ReliableRPC),
                                  Kite::SendFlags::ReliableOrdered, echo.GetBuffer().data(), echo.GetByteCount());
            };
            client.OnPacketReceived = [&](const Kite::SessionPacketEvent& ev) {
                Kite::BitReader r(ev.Payload.data(), ev.Payload.size());
                clientGot = r.ReadUInt32();
            };

            bool sent = false;
            for (int i = 0; i < 150 && clientGot == 0u; ++i) {
                server.Tick(0.01f);
                client.Tick(0.01f);
                if (!sent && client.IsConnected() && server.GetConnectedPeerCount() == 1u) {
                    Kite::BitWriter w(8u);
                    w.WriteUInt32(42u);
                    client.SendToServer(static_cast<uint8_t>(Kite::NetChannel::ReliableRPC),
                                        Kite::SendFlags::ReliableOrdered, w.GetBuffer().data(), w.GetByteCount());
                    sent = true;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            Check(client.IsConnected() && serverGot == 42u && clientGot == 142u,
                  "ENet localhost UDP round-trip mismatch (got " + std::to_string(serverGot) + "/" + std::to_string(clientGot) + ")");
            Kite::ConnectionStats stats{};
            Check(client.GetPeerStats(Kite::kServerPeerId, stats), "ENet GetPeerStats failed");
        }

        plugin.Stop();
        Check(!Kite::NetworkTransportRegistry::HasBackend("enet"),
              "Stopping NetENet plugin must unregister backend 'enet'");
    }
    subs.ShutdownAll();
    FreeLibrary(modHandle);
}

} // namespace

int main() {
    TestBitStreamAndQuantization();
    TestLoopbackFaultInjectionAndSession();
    TestService13RegistrationAndUnload();
    TestNetENetLocalhostRoundTrip();
    if (g_Failures != 0) {
        std::cerr << "[SUMMARY] KiteM63TransportTests FAILED (" << g_Failures << " failures)\n";
        return 1;
    }
    std::cout << "[SUMMARY] KiteM63TransportTests PASS\n";
    return 0;
}
