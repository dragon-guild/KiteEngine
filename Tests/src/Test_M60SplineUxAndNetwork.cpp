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

#include <Kite/Components.hpp>
#include <Kite/Contracts/WorldPluginContracts.hpp>
#include <Kite/EngineSubsystem.hpp>
#include <Kite/EngineSubsystems.hpp>
#include <Kite/Entity.hpp>
#include <Kite/PluginRuntime.hpp>
#include <Kite/PluginSDK.hpp>
#include <Kite/PluginServices.hpp>
#include <Kite/Scene.hpp>
#include <KiteSpline/NativeSpline.hpp>
#include <KiteSpline/SplineJunction.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

bool Check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "[FAIL] " << message << "\n";
        return false;
    }
    return true;
}

const char* CurrentBuildConfig() noexcept {
#ifdef NDEBUG
    return "Release";
#else
    return "Debug";
#endif
}

std::string HexEncode(std::string_view bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2u);
    for (unsigned char b : bytes) {
        out.push_back(kHex[b >> 4]);
        out.push_back(kHex[b & 0x0Fu]);
    }
    return out;
}

std::string MakePluginSectionName(const char* typeId) {
    return std::string("KitePlugin_") + HexEncode(typeId ? typeId : "");
}

std::vector<std::string> MakePluginSectionLines(std::uint32_t schema,
                                                bool required,
                                                bool entityRefs,
                                                const std::string& payload) {
    return {
        "      Schema: " + std::to_string(schema),
        std::string("      Required: ") + (required ? "true" : "false"),
        std::string("      EntityReferences: ") + (entityRefs ? "true" : "false"),
        "      Payload: " + HexEncode(payload)
    };
}

template <int Tag>
struct LoadedPluginDll {
    HMODULE Handle = nullptr;
    Kite::PluginRuntime::NativePlugin Plugin;

    using FnDescriptor = const Kite::PluginRuntime::PluginDescriptor* (*)() noexcept;
    using FnStart = bool (*)(const Kite::PluginRuntime::PluginHostApi*) noexcept;
    using FnStop = void (*)() noexcept;

    static inline FnDescriptor s_Desc = nullptr;
    static inline FnStart s_Start = nullptr;
    static inline FnStop s_Stop = nullptr;

    bool Load(const char* utf8Path,
              const char* pluginId,
              const char* moduleName,
              Kite::Plugin::ModuleKind kind,
              Kite::Plugin::ProductKind product,
              Kite::PluginServiceSession& session,
              Kite::PluginRuntime::RegistrationRegistry& registry) {
        const int wideLen = MultiByteToWideChar(CP_UTF8, 0, utf8Path, -1, nullptr, 0);
        if (wideLen <= 0) return false;
        std::wstring widePath(static_cast<std::size_t>(wideLen), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8Path, -1, widePath.data(), wideLen);

        Handle = LoadLibraryExW(
            widePath.c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!Handle) return false;

        s_Desc = reinterpret_cast<FnDescriptor>(GetProcAddress(Handle, "kite_plugin_get_descriptor"));
        s_Start = reinterpret_cast<FnStart>(GetProcAddress(Handle, "kite_plugin_start"));
        s_Stop = reinterpret_cast<FnStop>(GetProcAddress(Handle, "kite_plugin_stop"));
        if (!s_Desc || !s_Start || !s_Stop) return false;

        Kite::PluginRuntime::StaticModule mod{};
        mod.Descriptor = []() noexcept -> const Kite::PluginRuntime::PluginDescriptor* { return s_Desc(); };
        mod.Start = [](const Kite::PluginRuntime::PluginHostApi* h) noexcept -> bool { return s_Start(h); };
        mod.Stop = []() noexcept { s_Stop(); };

        Kite::PluginRuntime::LoadRequest req{};
        req.Expected.PluginId = pluginId;
        req.Expected.ModuleName = moduleName;
        req.Expected.Kind = kind;
        req.Expected.Product = product;
        req.Expected.Configuration = CurrentBuildConfig();
        req.Expected.SdkFingerprint = KiteRuntimeHost_SdkFingerprint();
        req.Expected.ToolchainFingerprint = KiteRuntimeHost_ToolchainFingerprint();
        session.Attach(req);

        std::string diag;
        if (!Plugin.LoadStatic(req, mod, registry, diag)) {
            std::cerr << "[FAIL] LoadStatic(" << moduleName << "): " << diag << "\n";
            return false;
        }
        return true;
    }

    template <typename T>
    T Resolve(const char* name) const noexcept {
        return Handle ? reinterpret_cast<T>(GetProcAddress(Handle, name)) : nullptr;
    }

    void Unload() {
        Plugin.Stop();
        if (Handle) {
            FreeLibrary(Handle);
            Handle = nullptr;
        }
    }

    ~LoadedPluginDll() { Unload(); }
};

struct ProbePlugin {
    inline static std::uint64_t Owner = 0u;
    inline static const Kite::SDK::EditorPanelService* PanelSvc = nullptr;
    inline static const Kite::SDK::PluginBusService* BusSvc = nullptr;
    inline static const Kite::SDK::RuntimeServices* RtSvc = nullptr;

    static bool Start(const Kite::PluginRuntime::PluginHostApi* host) noexcept {
        Owner = host->owner_id;
        PanelSvc = static_cast<const Kite::SDK::EditorPanelService*>(
            host->get_service(host->user_data, Kite::SDK::EditorPanelServiceId, sizeof(Kite::SDK::EditorPanelService)));
        BusSvc = static_cast<const Kite::SDK::PluginBusService*>(
            host->get_service(host->user_data, Kite::SDK::PluginBusServiceId, sizeof(Kite::SDK::PluginBusService)));
        RtSvc = static_cast<const Kite::SDK::RuntimeServices*>(
            host->get_service(host->user_data, Kite::SDK::RuntimeService, sizeof(Kite::SDK::RuntimeServices)));
        return PanelSvc && BusSvc && RtSvc;
    }

    static void Stop() noexcept {
        PanelSvc = nullptr;
        BusSvc = nullptr;
        RtSvc = nullptr;
        Owner = 0u;
    }
};

bool RunProcessCaptureStdout(const std::string& cmdLine, int& outExitCode, std::string& outOutput) {
    outExitCode = -1;
    outOutput.clear();
#ifdef _WIN32
    const std::string wrapped = "\"" + cmdLine + "\"";
    FILE* pipe = _popen(wrapped.c_str(), "r");
#else
    FILE* pipe = popen(cmdLine.c_str(), "r");
#endif
    if (!pipe) return false;
    char buf[512];
    while (std::fgets(buf, sizeof(buf), pipe) != nullptr) {
        outOutput += buf;
    }
#ifdef _WIN32
    outExitCode = _pclose(pipe);
#else
    outExitCode = pclose(pipe);
#endif
    return true;
}

std::string MakeSplinePayload(const std::vector<std::array<float, 3>>& pts,
                              float width,
                              float dwell0,
                              float speed0,
                              bool oneWay) {
    KiteSpline::NativeSpline sp{};
    sp.Width = width;
    sp.Step = 1.0f;
    sp.Mode = KiteSpline::SplineInterpolationMode::Linear;
    sp.EnableExtrusion = true;
    sp.GenerateCollider = false;
    sp.ExportNavRoad = true;
    sp.ControlPoints.clear();
    for (std::size_t i = 0u; i < pts.size(); ++i) {
        KiteSpline::SplineControlPoint cp{};
        cp.Position = pts[i];
        cp.Width = width;
        if (i == 0u) {
            cp.CustomAttributes[KiteSpline::kSplineAttrDwellTimeSec] = dwell0;
            cp.CustomAttributes[KiteSpline::kSplineAttrSpeedHintMps] = speed0;
            cp.CustomAttributes[KiteSpline::kSplineAttrOneWayFlag] = oneWay ? 1.0f : 0.0f;
        }
        sp.ControlPoints.push_back(cp);
    }
    return sp.Write();
}

std::string MakeJunctionPayload(std::uint64_t splineA, std::uint8_t endA,
                                std::uint64_t splineB, std::uint8_t endB,
                                std::uint64_t splineC, std::uint8_t endC) {
    KiteSpline::NativeSplineJunction j{};
    j.Topology = KiteSpline::JunctionTopology::T;
    j.FilletRadius = 4.5f;
    j.DefaultWidth = 8.0f;
    j.GenerateCollider = false;
    j.ExportNavRoad = true;
    j.Arms.push_back({splineA, endA, 8.0f, 180.0f, 0.0f, true});
    j.Arms.push_back({splineB, endB, 8.0f, 0.0f, 0.0f, true});
    j.Arms.push_back({splineC, endC, 8.0f, 90.0f, 0.0f, true});
    return j.Write();
}

struct BusEventCounter {
    int Count = 0;
};

} // namespace

int main() {
    Kite::RegisterCoreEngineSubsystems();
    Kite::EngineSubsystemRegistry& subsystems = Kite::EngineSubsystemRegistry::Get();
    std::string dagErr;
    if (!Check(subsystems.InitAll(&dagErr), "InitAll subsystems")) return 1;

    Kite::PluginRuntime::RegistrationRegistry registry;
    Kite::PluginServiceSession session(registry);
    std::string bindErr;
    if (!Check(session.Bind(bindErr), "Bind PluginServiceSession")) {
        subsystems.ShutdownAll();
        return 1;
    }

    LoadedPluginDll<0> splineRuntime;
    if (!Check(splineRuntime.Load(KITE_TEST_SPLINE_RUNTIME_DLL_PATH,
                                  "kite.spline", "SplineRuntime",
                                  Kite::Plugin::ModuleKind::Runtime,
                                  Kite::Plugin::ProductKind::Runtime,
                                  session, registry),
               "Load KiteTestSplineRuntimeDll")) {
        session.Stop();
        subsystems.ShutdownAll();
        return 1;
    }

    Kite::PluginRuntime::NativePlugin probePlugin;
    {
        Kite::PluginRuntime::StaticModule mod{};
        mod.Descriptor = []() noexcept -> const Kite::PluginRuntime::PluginDescriptor* {
            static const Kite::PluginRuntime::PluginDescriptor d{
                sizeof(Kite::PluginRuntime::PluginDescriptor), Kite::PluginRuntime::kPluginAbiVersion,
                "kite.test.m60probe", "M60Probe", CurrentBuildConfig(),
                KiteRuntimeHost_SdkFingerprint(), KiteRuntimeHost_ToolchainFingerprint()
            };
            return &d;
        };
        mod.Start = &ProbePlugin::Start;
        mod.Stop = &ProbePlugin::Stop;
        Kite::PluginRuntime::LoadRequest req{};
        req.Expected.PluginId = "kite.test.m60probe";
        req.Expected.ModuleName = "M60Probe";
        req.Expected.Kind = Kite::Plugin::ModuleKind::Runtime;
        req.Expected.Product = Kite::Plugin::ProductKind::Runtime;
        req.Expected.Configuration = CurrentBuildConfig();
        req.Expected.SdkFingerprint = KiteRuntimeHost_SdkFingerprint();
        req.Expected.ToolchainFingerprint = KiteRuntimeHost_ToolchainFingerprint();
        session.Attach(req);
        std::string diag;
        if (!Check(probePlugin.LoadStatic(req, mod, registry, diag), "Load M60Probe plugin")) {
            splineRuntime.Unload();
            session.Stop();
            subsystems.ShutdownAll();
            return 1;
        }
    }

    auto fnNotifyPreview = splineRuntime.Resolve<void(*)(void*, bool) noexcept>("kite_spline_notify_modified_preview");
    auto fnGetStatsV2 = splineRuntime.Resolve<void(*)(std::uint64_t*, std::uint64_t*) noexcept>("kite_spline_get_cache_stats_v2");
    auto fnJSer = splineRuntime.Resolve<std::uint32_t(*)(void*, char*, std::uint32_t) noexcept>("kite_junction_serialize_snapshot");
    auto fnJApply = splineRuntime.Resolve<bool(*)(void*, const char*, std::uint32_t) noexcept>("kite_junction_apply_snapshot");
    auto fnSetAttr = splineRuntime.Resolve<bool(*)(void*, std::uint32_t, std::uint32_t, float) noexcept>("kite_spline_set_point_custom_attr");
    if (!Check(fnNotifyPreview && fnGetStatsV2 && fnJSer && fnJApply && fnSetAttr,
               "Resolve M60 SplineRuntime V2 exports")) {
        return 1;
    }

    bool ok = true;
    {
        Kite::Scene scene;
        const std::uint64_t sceneId = scene.GetInstanceId();

        Kite::Entity eA = scene.CreateEntity("PatrolRoad_North");
        eA.AddComponent<Kite::TransformComponent>(glm::vec3{0.0f});
        const std::uint64_t uuidA = static_cast<std::uint64_t>(eA.GetUUID());

        Kite::Entity eB = scene.CreateEntity("PatrolRoad_East");
        eB.AddComponent<Kite::TransformComponent>(glm::vec3{0.0f});
        const std::uint64_t uuidB = static_cast<std::uint64_t>(eB.GetUUID());

        Kite::Entity eC = scene.CreateEntity("PatrolRoad_OneWay");
        eC.AddComponent<Kite::TransformComponent>(glm::vec3{0.0f});
        const std::uint64_t uuidC = static_cast<std::uint64_t>(eC.GetUUID());

        Kite::Entity eUnnamed = scene.CreateEntity("UnnamedTemp");
        eUnnamed.GetComponent<Kite::TagComponent>().Tag.clear();
        const std::uint64_t uuidUnnamed = static_cast<std::uint64_t>(eUnnamed.GetUUID());

        Kite::Entity eJunc = scene.CreateEntity("MainJunction");
        eJunc.AddComponent<Kite::TransformComponent>(glm::vec3{0.0f});
        const std::uint64_t uuidJunc = static_cast<std::uint64_t>(eJunc.GetUUID());

        const std::string spSec = MakePluginSectionName("kite.spline/Spline");
        const std::string jSec = MakePluginSectionName("kite.spline/Junction");

        const std::string payloadA = MakeSplinePayload({{-20.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}, 8.0f, 2.5f, 6.0f, false);
        const std::string payloadB = MakeSplinePayload({{0.0f, 0.0f, 0.0f}, {20.0f, 0.0f, 0.0f}}, 8.0f, 0.0f, 8.0f, false);
        const std::string payloadC = MakeSplinePayload({{0.0f, 0.0f, 20.0f}, {0.0f, 0.0f, 0.0f}}, 8.0f, 1.0f, 5.0f, true);
        const std::string payloadJ = MakeJunctionPayload(uuidA, 1u, uuidB, 0u, uuidC, 1u);

        scene.DeserializeExtension(eA, spSec, MakePluginSectionLines(2u, true, false, payloadA));
        scene.DeserializeExtension(eB, spSec, MakePluginSectionLines(2u, true, false, payloadB));
        scene.DeserializeExtension(eC, spSec, MakePluginSectionLines(2u, true, false, payloadC));
        scene.DeserializeExtension(eJunc, jSec, MakePluginSectionLines(1u, true, true, payloadJ));
        scene.UpdateWorldTransforms();

        // Contract 1: EditorPanelService::GetEntityDisplayName
        char nameBuf[128]{};
        const auto stNamed = ProbePlugin::PanelSvc->GetEntityDisplayName(
            ProbePlugin::PanelSvc->User, ProbePlugin::Owner, sceneId, uuidA, nameBuf, sizeof(nameBuf));
        ok &= Check(stNamed == Kite::SDK::EditorPanelStatus::Ok && std::string(nameBuf) == "PatrolRoad_North",
                    "GetEntityDisplayName returns TagComponent name");
        const auto stUnnamed = ProbePlugin::PanelSvc->GetEntityDisplayName(
            ProbePlugin::PanelSvc->User, ProbePlugin::Owner, sceneId, uuidUnnamed, nameBuf, sizeof(nameBuf));
        ok &= Check(stUnnamed == Kite::SDK::EditorPanelStatus::Ok && nameBuf[0] == '\0',
                    "GetEntityDisplayName returns empty string for unnamed entity");
        const auto stMissing = ProbePlugin::PanelSvc->GetEntityDisplayName(
            ProbePlugin::PanelSvc->User, ProbePlugin::Owner, sceneId, 0xDEADBEEFull, nameBuf, sizeof(nameBuf));
        ok &= Check(stMissing == Kite::SDK::EditorPanelStatus::NotFound,
                    "GetEntityDisplayName returns NotFound for missing UUID");

        // Contract 2: Fast drag-preview LOD skips SplineModifiedEventV1; full commit emits it
        BusEventCounter modEvents{};
        std::uint64_t subToken = 0u;
        ok &= Check(ProbePlugin::BusSvc->SubscribePluginEvent(
                        ProbePlugin::BusSvc->User, ProbePlugin::Owner,
                        Kite::SDK::Contracts::kSplineModifiedEventTopic,
                        [](void* u, std::uint64_t, const char*, const void*, std::uint32_t) {
                            ++static_cast<BusEventCounter*>(u)->Count;
                        },
                        &modEvents, &subToken) == Kite::SDK::PluginBusStatus::Ok,
                    "Subscribe to world.spline.modified");

        const std::uint64_t runtimeOwner = splineRuntime.Plugin.GetHostApi()->owner_id;
        void* compA = ProbePlugin::RtSvc->GetComponent(
            ProbePlugin::RtSvc->User, runtimeOwner, {sceneId, uuidA}, "kite.spline/Spline");
        void* compJ = ProbePlugin::RtSvc->GetComponent(
            ProbePlugin::RtSvc->User, runtimeOwner, {sceneId, uuidJunc}, "kite.spline/Junction");
        ok &= Check(compA && compJ, "Fetch hydrated Spline A and Junction components");

        if (compA && compJ) {
            std::uint64_t prevBefore = 0u, fullBefore = 0u;
            std::uint64_t prevAfter = 0u, fullAfter = 0u;
            fnGetStatsV2(&prevBefore, &fullBefore);
            const int evBefore = modEvents.Count;

            fnNotifyPreview(compA, true);
            fnGetStatsV2(&prevAfter, &fullAfter);
            ok &= Check(prevAfter == prevBefore + 1u && fullAfter == fullBefore && modEvents.Count == evBefore,
                        "Preview notify increments PreviewRebuilds and emits 0 SplineModified events");

            fnNotifyPreview(compA, false);
            fnGetStatsV2(&prevAfter, &fullAfter);
            ok &= Check(fullAfter == fullBefore + 1u && modEvents.Count > evBefore,
                        "Full commit increments FullCommits and emits SplineModified event");

            // Contract 3: Junction snapshot serialize/apply round-trip
            const std::uint32_t jLen = fnJSer(compJ, nullptr, 0u);
            std::string jSnap(jLen + 1u, '\0');
            fnJSer(compJ, jSnap.data(), jLen + 1u);
            jSnap.resize(jLen);
            ok &= Check(jSnap.find("junction-native-v1") == 0u &&
                            fnJApply(compJ, jSnap.data(), static_cast<std::uint32_t>(jSnap.size())),
                        "Junction snapshot serialize/apply round-trip");

            // Contract 4: kite.spline.network/v1 via PluginBus
            const auto* netIface = static_cast<const Kite::SDK::Contracts::SplineNetworkInterfaceV1*>(
                ProbePlugin::BusSvc->QueryPluginInterface(
                    ProbePlugin::BusSvc->User, ProbePlugin::Owner,
                    Kite::SDK::Contracts::kSplineNetworkInterfaceV1,
                    sizeof(Kite::SDK::Contracts::SplineNetworkInterfaceV1)));
            ok &= Check(netIface != nullptr, "Query kite.spline.network/v1 interface");

            if (netIface) {
                std::uint64_t startJ = 0u, endJ = 0u;
                ok &= Check(netIface->GetSplineEndpoints(netIface->User, sceneId, uuidA, &startJ, &endJ) &&
                                startJ == 0u && endJ == uuidJunc,
                            "GetSplineEndpoints finds Junction at end of Spline A");

                std::array<Kite::SDK::Contracts::SplineNetworkArmV1, 8> arms{};
                std::uint32_t armTotal = 0u;
                const std::uint32_t gotArms = netIface->GetJunctionArms(
                    netIface->User, sceneId, uuidJunc, arms.data(), static_cast<std::uint32_t>(arms.size()), &armTotal);
                ok &= Check(armTotal == 3u && gotArms == 3u, "GetJunctionArms returns all 3 arms");

                // Branch routing: Spline C is one-way attached at its end (AttachEnd == 1), reverse entry blocked!
                std::uint64_t nextUuid = 0u, viaJ = 0u;
                std::uint8_t nextAtEnd = 99u;
                for (std::uint32_t counter = 0u; counter < 6u; ++counter) {
                    ok &= Check(netIface->GetNextPatrolSegment(
                                    netIface->User, sceneId, uuidA, 1u,
                                    Kite::SDK::Contracts::SplineNetworkBranchMode::RoundRobin,
                                    counter, &nextUuid, &nextAtEnd, &viaJ) &&
                                    nextUuid == uuidB && viaJ == uuidJunc && nextAtEnd == 0u,
                                "One-way arm C blocked when entering from its end; RoundRobin routes to B");
                }
                ok &= Check(netIface->GetNextPatrolSegment(
                                netIface->User, sceneId, uuidA, 1u,
                                Kite::SDK::Contracts::SplineNetworkBranchMode::ClosestHeading,
                                0u, &nextUuid, &nextAtEnd, &viaJ) && nextUuid == uuidB,
                            "GetNextPatrolSegment ClosestHeading selects straight-ahead Spline B");
                ok &= Check(netIface->GetNextPatrolSegment(
                                netIface->User, sceneId, uuidA, 1u,
                                Kite::SDK::Contracts::SplineNetworkBranchMode::Random,
                                42u, &nextUuid, &nextAtEnd, &viaJ) && nextUuid == uuidB,
                            "GetNextPatrolSegment Random selects valid branch B");

                Kite::SDK::Contracts::SplineWaypointMetaV1 meta{};
                ok &= Check(netIface->GetKnotPatrolMeta(netIface->User, sceneId, uuidA, 0u, &meta) &&
                                meta.Valid != 0u &&
                                std::abs(meta.DwellTimeSec - 2.5f) < 1e-4f &&
                                std::abs(meta.SpeedHintMps - 6.0f) < 1e-4f &&
                                meta.OneWayFlag == 0u,
                            "GetKnotPatrolMeta returns Spline A knot 0 patrol metadata");
                ok &= Check(fnSetAttr(compA, 0u, 0u, 4.25f) &&
                                netIface->GetKnotPatrolMeta(netIface->User, sceneId, uuidA, 0u, &meta) &&
                                std::abs(meta.DwellTimeSec - 4.25f) < 1e-4f,
                            "Set/Get knot patrol attribute round-trip");
            }
        }

        if (subToken != 0u) {
            ProbePlugin::BusSvc->UnsubscribePluginEvent(ProbePlugin::BusSvc->User, ProbePlugin::Owner, subToken);
        }

        // Contract 5: KiteCooker spline-inspect CLI (text and JSON)
        const std::filesystem::path tmpScene = std::filesystem::temp_directory_path() / "kite_m60_spline_inspect_test.kitescene";
        {
            std::ofstream ofs(tmpScene, std::ios::binary | std::ios::trunc);
            ofs << "Scene: M60Test\nEntities:\n"
                << "  - Entity: " << uuidA << "\n"
                << "    TagComponent:\n      Tag: PatrolRoad_North\n"
                << "    " << spSec << ":\n"
                << "      Schema: 2\n      Required: true\n      EntityReferences: false\n"
                << "      Payload: " << HexEncode(payloadA) << "\n"
                << "  - Entity: " << uuidB << "\n"
                << "    TagComponent:\n      Tag: PatrolRoad_East\n"
                << "    " << spSec << ":\n"
                << "      Schema: 2\n      Required: true\n      EntityReferences: false\n"
                << "      Payload: " << HexEncode(payloadB) << "\n"
                << "  - Entity: " << uuidJunc << "\n"
                << "    TagComponent:\n      Tag: MainJunction\n"
                << "    " << jSec << ":\n"
                << "      Schema: 1\n      Required: true\n      EntityReferences: true\n"
                << "      Payload: " << HexEncode(payloadJ) << "\n";
        }

        int exitCode = -1;
        std::string cliOut;
        const std::string cmdText = "\"" + std::string(KITE_TEST_COOKER_EXE_PATH) + "\" spline-inspect \"" + tmpScene.string() + "\" --format text";
        const bool ranText = RunProcessCaptureStdout(cmdText, exitCode, cliOut);
        ok &= Check(ranText && exitCode == 0 &&
                        cliOut.find("PatrolRoad_North") != std::string::npos &&
                        cliOut.find("MainJunction") != std::string::npos &&
                        cliOut.find("dwell=2.5") != std::string::npos,
                    "KiteCooker spline-inspect --format text outputs expected topology");
        if (!ok) std::cerr << "CLI text output:\n" << cliOut << "\n";

        const std::string cmdJson = "\"" + std::string(KITE_TEST_COOKER_EXE_PATH) + "\" spline-inspect \"" + tmpScene.string() + "\" --format json";
        const bool ranJson = RunProcessCaptureStdout(cmdJson, exitCode, cliOut);
        std::error_code ec;
        std::filesystem::remove(tmpScene, ec);
        ok &= Check(ranJson && exitCode == 0 &&
                        cliOut.find("\"splines\"") != std::string::npos &&
                        cliOut.find("\"junctions\"") != std::string::npos &&
                        cliOut.find("\"PatrolRoad_East\"") != std::string::npos &&
                        cliOut.find("\"splineUuid\": " + std::to_string(uuidA)) != std::string::npos,
                    "KiteCooker spline-inspect --format json outputs expected JSON topology");
    }

    probePlugin.Stop();
    splineRuntime.Unload();
    session.Stop();
    subsystems.ShutdownAll();

    if (!ok) return 1;
    std::cout << "[PASS] KiteM60SplineUxAndNetworkTests (5/5 contracts passed)\n";
    return 0;
}
