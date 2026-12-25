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

#include <Kite/PluginRuntime.hpp>
#include <Kite/PluginSDK.hpp>
#include <Kite/PluginServices.hpp>
#include <Kite/Scene.hpp>
#include <Kite/Entity.hpp>
#include <Kite/WorldQueryRegistry.hpp>
#include <Kite/Log.hpp>

#include <cassert>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace Kite;

void Require(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        std::exit(1);
    }
}

struct DummyComp {
    int Tag = 0;
};

std::vector<std::string> g_UpdateOrder;
const SDK::RuntimeServices* g_RuntimeApi = nullptr;
std::uint64_t g_WeatherOwner = 0;
std::uint64_t g_WaterOwner = 0;
std::uint64_t g_VehicleOwner = 0;
std::uint64_t g_CycleAOwner = 0;
std::uint64_t g_CycleBOwner = 0;
bool g_CycleBRegisterResult = false;
int g_TeardownQueryCalls = 0;

void* CreateDummy(void* user, SDK::EntityRef, const char*, std::uint32_t) {
    auto* comp = new DummyComp{};
    comp->Tag = user ? static_cast<int>(reinterpret_cast<std::uintptr_t>(user)) : 0;
    return comp;
}
void DestroyDummy(void*, void* p) { delete static_cast<DummyComp*>(p); }
bool SerializeDummy(void*, const void*, SDK::TextSink sink, void* sinkUser) {
    const char* txt = "ok";
    return sink(sinkUser, txt, 2u);
}
void* CloneDummy(void*, const void* src, SDK::EntityRef, const SDK::EntityRemap*, std::uint32_t) {
    return new DummyComp(*static_cast<const DummyComp*>(src));
}
void UpdateRecord(void* user, void*, SDK::EntityRef, SDK::Phase phase, float) {
    if (phase != SDK::Phase::FixedControls) return;
    const char* name = static_cast<const char*>(user);
    if (name) g_UpdateOrder.emplace_back(name);
}

bool RegisterNamedComponent(const SDK::RuntimeServices* api,
                            std::uint64_t owner,
                            const char* typeId,
                            const char* label) {
    SDK::ComponentType type{};
    type.StructSize = sizeof(type);
    type.TypeId = typeId;
    type.Schema = 1u;
    type.Required = false;
    type.User = const_cast<char*>(label);
    type.DestroyUser = [](void*) {};
    type.Create = &CreateDummy;
    type.Destroy = &DestroyDummy;
    type.Serialize = &SerializeDummy;
    type.Clone = &CloneDummy;
    type.Update = &UpdateRecord;
    return api->RegisterComponent(api->User, owner, &type);
}

template<const char* PluginId, const char* ModuleId>
const PluginRuntime::PluginDescriptor* GetDesc() noexcept {
    static const PluginRuntime::PluginDescriptor d{
        sizeof(PluginRuntime::PluginDescriptor),
        PluginRuntime::kPluginAbiVersion,
        PluginId,
        ModuleId,
        KITE_PLUGIN_BUILD_CONFIGURATION,
        KITE_PLUGIN_SDK_FINGERPRINT,
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT
    };
    return &d;
}

inline constexpr char kVehicleId[] = "test.vehicle";
inline constexpr char kVehicleMod[] = "VehicleMod";
inline constexpr char kWaterId[] = "test.water";
inline constexpr char kWaterMod[] = "WaterMod";
inline constexpr char kWeatherId[] = "test.weather";
inline constexpr char kWeatherMod[] = "WeatherMod";
inline constexpr char kCycleAId[] = "test.cycle_a";
inline constexpr char kCycleAMod[] = "CycleAMod";
inline constexpr char kCycleBId[] = "test.cycle_b";
inline constexpr char kCycleBMod[] = "CycleBMod";

bool StartVehicle(const PluginRuntime::PluginHostApi* host) noexcept {
    g_RuntimeApi = static_cast<const SDK::RuntimeServices*>(
        host->get_service(host->user_data, SDK::RuntimeService, sizeof(SDK::RuntimeServices)));
    if (!g_RuntimeApi) return false;
    g_VehicleOwner = host->owner_id;
    return RegisterNamedComponent(g_RuntimeApi, g_VehicleOwner, "test.vehicle/Chassis", "Vehicle");
}
bool StartWater(const PluginRuntime::PluginHostApi* host) noexcept {
    g_RuntimeApi = static_cast<const SDK::RuntimeServices*>(
        host->get_service(host->user_data, SDK::RuntimeService, sizeof(SDK::RuntimeServices)));
    if (!g_RuntimeApi) return false;
    g_WaterOwner = host->owner_id;
    // Register a WorldQuery provider to verify StopOwner teardown hook clears it automatically.
    auto* wq = static_cast<const SDK::WorldQueryService*>(
        host->get_service(host->user_data, SDK::WorldQueryServiceId, sizeof(SDK::WorldQueryService)));
    if (wq && wq->RegisterTerrainSurfaceProvider) {
        wq->RegisterTerrainSurfaceProvider(wq->User, g_WaterOwner, 777u,
            [](void*, std::uint64_t, float, float, SDK::WorldTerrainSamplePOD* out) -> bool {
                ++g_TeardownQueryCalls;
                if (out) { out->Valid = 1u; out->Height = 42.0f; }
                return true;
            }, nullptr);
    }
    return RegisterNamedComponent(g_RuntimeApi, g_WaterOwner, "test.water/Body", "Water");
}
bool StartWeather(const PluginRuntime::PluginHostApi* host) noexcept {
    g_RuntimeApi = static_cast<const SDK::RuntimeServices*>(
        host->get_service(host->user_data, SDK::RuntimeService, sizeof(SDK::RuntimeServices)));
    if (!g_RuntimeApi) return false;
    g_WeatherOwner = host->owner_id;
    return RegisterNamedComponent(g_RuntimeApi, g_WeatherOwner, "test.weather/System", "Weather");
}
bool StartCycleA(const PluginRuntime::PluginHostApi* host) noexcept {
    g_RuntimeApi = static_cast<const SDK::RuntimeServices*>(
        host->get_service(host->user_data, SDK::RuntimeService, sizeof(SDK::RuntimeServices)));
    if (!g_RuntimeApi) return false;
    g_CycleAOwner = host->owner_id;
    return RegisterNamedComponent(g_RuntimeApi, g_CycleAOwner, "test.cycle_a/Node", "CycleA");
}
bool StartCycleB(const PluginRuntime::PluginHostApi* host) noexcept {
    g_RuntimeApi = static_cast<const SDK::RuntimeServices*>(
        host->get_service(host->user_data, SDK::RuntimeService, sizeof(SDK::RuntimeServices)));
    if (!g_RuntimeApi) return false;
    g_CycleBOwner = host->owner_id;
    g_CycleBRegisterResult = RegisterNamedComponent(g_RuntimeApi, g_CycleBOwner, "test.cycle_b/Node", "CycleB");
    return true;
}
void NoopStop() noexcept {}

PluginRuntime::LoadRequest MakeReq(PluginServiceSession& services,
                                   const char* pluginId,
                                   const char* modId,
                                   std::vector<std::string> deps) {
    PluginRuntime::LoadRequest req{};
    req.Expected.PluginId = pluginId;
    req.Expected.ModuleName = modId;
    req.Expected.Product = Plugin::ProductKind::Runtime;
    req.Expected.Configuration = KITE_PLUGIN_BUILD_CONFIGURATION;
    req.Expected.SdkFingerprint = KITE_PLUGIN_SDK_FINGERPRINT;
    req.Expected.ToolchainFingerprint = KITE_PLUGIN_TOOLCHAIN_FINGERPRINT;
    req.PluginDependencies = std::move(deps);
    services.Attach(req);
    return req;
}

} // namespace

int main() {
    Log::Init();
    std::string err;

    PluginRuntime::RegistrationRegistry registry;
    PluginServiceSession services(registry);
    Require(services.Bind(err), ("Bind failed: " + err).c_str());

    // Load intentionally in REVERSE dependency order: Vehicle -> Water -> Weather
    // Declared deps: Vehicle depends on Water; Water depends on Weather.
    PluginRuntime::NativePlugin vehiclePlugin, waterPlugin, weatherPlugin;
    Require(vehiclePlugin.LoadStatic(MakeReq(services, kVehicleId, kVehicleMod, {"test.water"}),
                                     {&GetDesc<kVehicleId, kVehicleMod>, &StartVehicle, &NoopStop}, registry, err),
            ("Load Vehicle failed: " + err).c_str());
    Require(waterPlugin.LoadStatic(MakeReq(services, kWaterId, kWaterMod, {"test.weather"}),
                                   {&GetDesc<kWaterId, kWaterMod>, &StartWater, &NoopStop}, registry, err),
            ("Load Water failed: " + err).c_str());
    Require(weatherPlugin.LoadStatic(MakeReq(services, kWeatherId, kWeatherMod, {}),
                                     {&GetDesc<kWeatherId, kWeatherMod>, &StartWeather, &NoopStop}, registry, err),
            ("Load Weather failed: " + err).c_str());

    // Verify DependenciesFor metadata propagation.
    auto vehDeps = PluginRuntime::RegistrationRegistry::DependenciesFor(registry.GetState(), g_VehicleOwner);
    Require(vehDeps.size() == 1 && vehDeps[0] == "test.water", "DependenciesFor mismatch for test.vehicle");

    // Verify SceneData fast-slot extension & topological dispatch order.
    {
        Scene scene;
        auto* fastExt = scene.GetFastExtension(SceneExtensionSlot::NativePlugins);
        auto mapExt = scene.GetExtension(kNativePluginsExtensionKey);
        Require(fastExt != nullptr && fastExt == mapExt.get(), "SceneData fast-slot mismatch");
        Require(fastExt->GetExtensionTypeTag() != 0ull, "PluginScene extension type tag missing");

        Entity e = scene.CreateEntity("HostHygieneEntity");
        const std::uint64_t sceneId = scene.GetInstanceId();
        const std::uint64_t uuid = static_cast<std::uint64_t>(e.GetUUID());
        Require(g_RuntimeApi->SetComponent(g_RuntimeApi->User, g_VehicleOwner, {sceneId, uuid}, "test.vehicle/Chassis", "", 0u),
                "SetComponent Vehicle failed");
        Require(g_RuntimeApi->SetComponent(g_RuntimeApi->User, g_WaterOwner, {sceneId, uuid}, "test.water/Body", "", 0u),
                "SetComponent Water failed");
        Require(g_RuntimeApi->SetComponent(g_RuntimeApi->User, g_WeatherOwner, {sceneId, uuid}, "test.weather/System", "", 0u),
                "SetComponent Weather failed");

        Require(scene.StartExtensions(), "StartExtensions failed");
        g_UpdateOrder.clear();
        Require(scene.UpdateExtensions(ExtensionPhase::FixedControls, 1.0f / 60.0f), "UpdateExtensions failed");
        Require(g_UpdateOrder.size() == 3, "Expected 3 FixedControls updates");
        Require(g_UpdateOrder[0] == "Weather" && g_UpdateOrder[1] == "Water" && g_UpdateOrder[2] == "Vehicle",
                "Topological phase order mismatch (expected Weather -> Water -> Vehicle)");

        // Play/Stop cycles leave zero stale state.
        scene.StopExtensions();
        g_UpdateOrder.clear();
        Require(scene.StartExtensions(), "Second StartExtensions failed");
        Require(scene.UpdateExtensions(ExtensionPhase::FixedControls, 1.0f / 60.0f), "Second UpdateExtensions failed");
        Require(g_UpdateOrder.size() == 3 && g_UpdateOrder[0] == "Weather" && g_UpdateOrder[2] == "Vehicle",
                "Second Play/Stop cycle ordering mismatch");
        scene.StopExtensions();

        // WorldQuery provider registered by Water is live before stop.
        const TerrainSurfaceSample beforeStop = WorldQueryRegistry::SampleTerrainSurface(sceneId, 0.0f, 0.0f);
        Require(beforeStop.Valid && beforeStop.Height == 42.0f && g_TeardownQueryCalls == 1,
                "Water WorldQuery provider should respond before Stop");

        // Stopping Water triggers modular StopOwner teardown hook and unregisters WorldQuery provider.
        waterPlugin.Stop();
        const TerrainSurfaceSample afterStop = WorldQueryRegistry::SampleTerrainSurface(sceneId, 0.0f, 0.0f);
        Require(!afterStop.Valid && g_TeardownQueryCalls == 1,
                "StopOwner teardown hook failed to unregister WorldQuery provider");
    }

    // Verify cyclic dependency rejection at component registration time.
    PluginRuntime::NativePlugin cycleA, cycleB;
    Require(cycleA.LoadStatic(MakeReq(services, kCycleAId, kCycleAMod, {"test.cycle_b"}),
                              {&GetDesc<kCycleAId, kCycleAMod>, &StartCycleA, &NoopStop}, registry, err),
            ("Load CycleA failed: " + err).c_str());
    g_CycleBRegisterResult = true;
    Require(cycleB.LoadStatic(MakeReq(services, kCycleBId, kCycleBMod, {"test.cycle_a"}),
                              {&GetDesc<kCycleBId, kCycleBMod>, &StartCycleB, &NoopStop}, registry, err),
            ("Load CycleB failed: " + err).c_str());
    Require(!g_CycleBRegisterResult, "Expected cyclic plugin component registration to be rejected");

    cycleB.Stop();
    cycleA.Stop();
    weatherPlugin.Stop();
    vehiclePlugin.Stop();
    services.Stop();
    std::cout << "[PASS] KiteM65PluginHostHygieneTests\n";
    return 0;
}
