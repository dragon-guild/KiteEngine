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
#include <Kite/Contracts/WorldPluginContracts.hpp>
#include <Kite/Entity.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/PluginRuntime.hpp>
#include <Kite/PluginSDK.hpp>
#include <Kite/PluginServices.hpp>
#include <Kite/Scene.hpp>
#include <Kite/ScriptableEntity.hpp>
#include <Kite/VehicleBlueprint.hpp>
#include <Kite/VehicleCooker.hpp>

#include "KiteVehicle/VehicleContraptionBuilder.hpp"
#include "KiteVehicle/VehicleModularRuntime.hpp"
#include "KiteVehicle/VehicleModularTypes.hpp"
#include "KiteVehicle/VehiclePowertrainRuntime.hpp"
#include "KiteVehicle/VehiclePowertrainTypes.hpp"
#include "KiteVehicle/VehicleTrackRuntime.hpp"
#include "KiteVehicle/VehicleWheelRuntime.hpp"
#include "KiteVehicle/VehicleWheelTypes.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace Kite;
using namespace KiteVehicle;

struct TestFail { std::string Message; };
void Require(bool cond, const char* msg) {
    if (!cond) throw TestFail{ msg ? msg : "Assertion failed" };
}

std::string HexEncode(std::string_view sv) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(sv.size() * 2u);
    for (unsigned char c : sv) {
        out.push_back(kHex[c >> 4u]);
        out.push_back(kHex[c & 0xFu]);
    }
    return out;
}

void WriteText(const std::filesystem::path& p, const std::string& content) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

int RunCommandCapture(const std::string& cmd, std::string& outText) {
    outText.clear();
#if defined(_WIN32)
    FILE* pipe = _popen(("\"" + cmd + "\"").c_str(), "r");
#else
    FILE* pipe = popen(cmd.c_str(), "r");
#endif
    if (!pipe) return -1;
    char buf[512];
    while (std::fgets(buf, sizeof(buf), pipe)) outText += buf;
#if defined(_WIN32)
    return _pclose(pipe);
#else
    return pclose(pipe);
#endif
}

struct VehicleScriptConsumer : public ScriptableEntity {
    std::uint32_t EventCount = 0u;
    std::uint32_t LastChangeKind = 99u;
    static void OnTopologyEvent(void* user, const char*, const void* bytes, std::uint32_t sz) {
        auto* self = static_cast<VehicleScriptConsumer*>(user);
        if (bytes && sz >= sizeof(SDK::Contracts::VehicleTopologyChangedEventV1)) {
            const auto* ev = static_cast<const SDK::Contracts::VehicleTopologyChangedEventV1*>(bytes);
            ++self->EventCount;
            self->LastChangeKind = ev->ChangeKind;
        }
    }
};

const SDK::RuntimeServices* g_Runtime = nullptr;
const SDK::PhysicsService* g_Physics = nullptr;
const SDK::PluginBusService* g_Bus = nullptr;
const SDK::ProceduralGeometryService* g_ProcGeo = nullptr;
std::uint64_t g_Owner = 0u;

const PluginRuntime::PluginDescriptor* GetTestDesc() noexcept {
    static const PluginRuntime::PluginDescriptor d{
        sizeof(PluginRuntime::PluginDescriptor),
        PluginRuntime::kPluginAbiVersion,
        "kite.vehicle",
        "VehicleCraftTestRuntime",
        KITE_PLUGIN_BUILD_CONFIGURATION,
        KITE_PLUGIN_SDK_FINGERPRINT,
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT
    };
    return &d;
}

bool StartTestPlugin(const PluginRuntime::PluginHostApi* host) noexcept {
    if (!host) return false;
    g_Owner = host->owner_id;
    g_Runtime = static_cast<const SDK::RuntimeServices*>(host->get_service(host->user_data, SDK::RuntimeService, sizeof(SDK::RuntimeServices)));
    g_Physics = static_cast<const SDK::PhysicsService*>(host->get_service(host->user_data, SDK::PhysicsServiceId, sizeof(SDK::PhysicsService)));
    g_Bus = static_cast<const SDK::PluginBusService*>(host->get_service(host->user_data, SDK::PluginBusServiceId, sizeof(SDK::PluginBusService)));
    g_ProcGeo = static_cast<const SDK::ProceduralGeometryService*>(host->get_service(host->user_data, SDK::ProceduralGeometryServiceId, sizeof(SDK::ProceduralGeometryService)));
    if (!g_Runtime || !g_Physics || !g_Bus) return false;
    return RegisterModularVehicleComponents(g_Runtime, g_Physics, g_Owner) &&
           RegisterPowertrainComponents(g_Runtime, g_Physics, g_Owner) &&
           RegisterWheelAndBusComponents(g_Runtime, g_Physics, g_Bus, g_Owner) &&
           RegisterTrackComponents(g_Runtime, g_Physics, g_ProcGeo, g_Owner) &&
           RegisterContraptionBuilder(g_Runtime, g_Physics, g_Bus, g_Owner);
}

void StopTestPlugin() noexcept {
    UnregisterContraptionBuilder();
    UnregisterTrackState();
    UnregisterWheelAndBusState();
    UnregisterPowertrainState();
    UnregisterModularVehicleState();
}

} // namespace

int main() {
    Log::Init();
    try {
        // 1. End-to-end build -> drive -> detach -> transplant -> save/spawn via M65 QueryPluginContract<T>().
        {
            PluginRuntime::RegistrationRegistry reg;
            PluginServiceSession services(reg);
            std::string err;
            Require(services.Bind(err), ("PluginServiceSession Bind failed: " + err).c_str());

            PluginRuntime::LoadRequest req{};
            req.Expected.PluginId = "kite.vehicle";
            req.Expected.ModuleName = "VehicleCraftTestRuntime";
            req.Expected.Product = Plugin::ProductKind::Runtime;
            req.Expected.Configuration = KITE_PLUGIN_BUILD_CONFIGURATION;
            req.Expected.SdkFingerprint = KITE_PLUGIN_SDK_FINGERPRINT;
            req.Expected.ToolchainFingerprint = KITE_PLUGIN_TOOLCHAIN_FINGERPRINT;
            services.Attach(req);

            PluginRuntime::NativePlugin plugin;
            Require(plugin.LoadStatic(req, { &GetTestDesc, &StartTestPlugin, &StopTestPlugin }, reg, err),
                    ("LoadStatic failed: " + err).c_str());

            Scene scene;
            const std::uint64_t sceneId = scene.GetInstanceId();
            Entity scriptEnt = scene.CreateEntity("BuilderScript");
            VehicleScriptConsumer script;
            script.SetEntity(scriptEnt);
            script.SetSlotID(UUID(9002u));

            const auto* iface = script.QueryPluginContract<SDK::Contracts::VehicleAssemblyInterfaceV1>(
                SDK::Contracts::kVehicleAssemblyInterfaceV1);
            Require(iface != nullptr && iface->AttachModularPart != nullptr,
                    "ScriptableEntity::QueryPluginContract<VehicleAssemblyInterfaceV1> returned null");
            Require(script.SubscribePluginEventRaw(SDK::Contracts::kVehicleTopologyChangedTopic,
                                                   &VehicleScriptConsumer::OnTopologyEvent, &script),
                    "Failed to subscribe to kVehicleTopologyChangedTopic");

            Entity root = scene.CreateEntity("Chassis");
            Entity engine = scene.CreateEntity("Engine");
            Entity seat = scene.CreateEntity("Seat");
            Entity prop = scene.CreateEntity("BoatProp");
            const std::uint64_t rootId = static_cast<std::uint64_t>(root.GetUUID());
            const std::uint64_t engId = static_cast<std::uint64_t>(engine.GetUUID());
            const std::uint64_t seatId = static_cast<std::uint64_t>(seat.GetUUID());
            const std::uint64_t propId = static_cast<std::uint64_t>(prop.GetUUID());

            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, { sceneId, rootId }, kVehicleAssemblyTypeId, "", 0u), "Set asm failed");
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, { sceneId, rootId }, kModularPartTypeId, "", 0u), "Set root part failed");
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, { sceneId, engId }, kModularPartTypeId, "", 0u), "Set eng part failed");
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, { sceneId, engId }, kPowerSourceTypeId, "", 0u), "Set eng src failed");
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, { sceneId, seatId }, kControlSeatTypeId, "", 0u), "Set seat failed");
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, { sceneId, propId }, kMechanicalActuatorTypeId, "", 0u), "Set prop failed");

            auto* rootPart = static_cast<ModularPartComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, { sceneId, rootId }, GetModularPartHandle()));
            auto* seatComp = static_cast<ControlSeatComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, { sceneId, seatId }, GetControlSeatHandle()));
            rootPart->AssemblyRootEntity = rootId; rootPart->IsBolted = 1u; rootPart->IsRootPart = 1u;
            seatComp->AssemblyRootEntity = rootId;

            // Attach loose engine to chassis via contract.
            const float engOff[3] = { 0.0f, 0.4f, 1.2f };
            Require(iface->AttachModularPart(iface->User, sceneId, rootId, rootId, engId, 42u, engOff, nullptr),
                    "AttachModularPart failed");
            Require(script.EventCount >= 1u && script.LastChangeKind == 0u, "Expected Attach topology event");

            // Snap check.
            SDK::Contracts::VehicleSocketSnapResultV1 snap{};
            const float hint[3] = { 0.0f, 0.1f, 0.1f };
            Require(iface->FindNearestCompatibleSocket(iface->User, sceneId, rootId, engId, hint, 5.0f, &snap) && snap.Found != 0u,
                    "FindNearestCompatibleSocket failed");

            // Drive control input & telemetry readout.
            SDK::Contracts::VehicleControlInputV1 input{};
            input.StructSize = sizeof(input); input.Version = SDK::Version;
            input.Throttle = 0.75f; input.RequestedGear = 2;
            Require(iface->SetVehicleControlInput(iface->User, sceneId, rootId, &input), "SetVehicleControlInput failed");
            SDK::Contracts::VehicleAssemblyTelemetryV1 tel{};
            Require(iface->GetVehicleAssemblyTelemetry(iface->User, sceneId, rootId, &tel) && tel.Valid != 0u && tel.PartCount >= 1u,
                    "GetVehicleAssemblyTelemetry failed");

            // Save & Spawn blueprint round-trip.
            char bpBuf[4096]{};
            std::uint32_t written = 0u;
            Require(iface->SaveContraptionBlueprint(iface->User, sceneId, rootId, bpBuf, sizeof(bpBuf), &written) && written > 10u,
                    "SaveContraptionBlueprint failed");
            std::uint64_t spawnedRoot = 0u;
            Require(iface->SpawnContraptionBlueprint(iface->User, sceneId, bpBuf, written, nullptr, nullptr, &spawnedRoot) && spawnedRoot != 0u,
                    "SpawnContraptionBlueprint failed");

            // Detach & transplant engine output to boat propeller.
            Require(iface->DetachModularPart(iface->User, sceneId, rootId, engId), "DetachModularPart failed");
            Require(iface->ConnectMechanicalPort(iface->User, sceneId, engId, propId, 0u), "ConnectMechanicalPort failed");
            Require(iface->DisconnectMechanicalPort(iface->User, sceneId, engId, propId), "DisconnectMechanicalPort failed");

            plugin.Stop();
            services.Stop();
        }

        // 2. VehicleCooker KTDC VBLP cook + AssetLinter D001..D005 + KiteCooker vehicle-inspect CLI.
        const auto tmpDir = std::filesystem::temp_directory_path() / "kite_m66_tooling";
        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
        std::filesystem::create_directories(tmpDir);

        const std::string validBpText =
            "VehicleBlueprint {\n"
            "    name: \"TestRig\"\n"
            "    schemaVersion: 1\n"
            "    Part {\n"
            "        id: \"chassis\"\n"
            "        role: \"Chassis\"\n"
            "        massKg: 1200\n"
            "        position: [0, 0, 0]\n"
            "        halfExtents: [0.9, 0.3, 2.0]\n"
            "        Socket {\n"
            "            name: \"bay\"\n"
            "            category: \"StructuralBolt\"\n"
            "            gender: \"Female\"\n"
            "            tier: \"Standard\"\n"
            "        }\n"
            "    }\n"
            "    Part {\n"
            "        id: \"engine\"\n"
            "        role: \"Engine\"\n"
            "        massKg: 200\n"
            "        position: [0, 0.3, 1.0]\n"
            "        halfExtents: [0.4, 0.3, 0.4]\n"
            "        Socket {\n"
            "            name: \"mount\"\n"
            "            category: \"StructuralBolt\"\n"
            "            gender: \"Male\"\n"
            "            tier: \"Standard\"\n"
            "        }\n"
            "    }\n"
            "    SocketLink {\n"
            "        parent: \"chassis\"\n"
            "        parentSocket: \"bay\"\n"
            "        child: \"engine\"\n"
            "        childSocket: \"mount\"\n"
            "    }\n"
            "}\n";

        std::vector<u8> cookedBytes;
        std::string cookErr;
        const SHA256Digest pk = VehicleCooker::ComputeVehicleBlueprintProductKey(validBpText, SHA256Digest{});
        Require(VehicleCooker::CookVehicleBlueprintTextToBinary(validBpText, pk, cookedBytes, cookErr) && !cookedBytes.empty(),
                ("VehicleCooker failed: " + cookErr).c_str());

        const auto bpFile = tmpDir / "Content/Blueprints/TestRig.kiteasset";
        WriteText(bpFile, "KiteAsset {\n    kind: VehicleBlueprint\n}\n" + validBpText);
        // Save clean DSL version for CLI inspect.
        const auto bpCliFile = tmpDir / "TestRig.kiteasset";
        WriteText(bpCliFile, validBpText);

        // Build snapshot triggering D001, D002, D003, D004, D005.
        const auto badBpFile = tmpDir / "Content/Blueprints/BadRig.kiteasset";
        WriteText(badBpFile,
                  "VehicleBlueprint {\n"
                  "    name: \"BadRig\"\n"
                  "    schemaVersion: 1\n"
                  "    Part {\n"
                  "        id: \"c\"\n"
                  "        prefab: \"Prefabs/Missing.kiteasset\"\n"
                  "        massKg: 100\n"
                  "        Socket { name: \"s1\" category: \"StructuralBolt\" gender: \"Male\" tier: \"Small\" }\n"
                  "    }\n"
                  "    Part {\n"
                  "        id: \"w\"\n"
                  "        massKg: 50\n"
                  "        Socket { name: \"s2\" category: \"ShaftPort\" gender: \"Male\" tier: \"Heavy\" }\n"
                  "    }\n"
                  "    SocketLink { parent: \"c\" parentSocket: \"s1\" child: \"w\" childSocket: \"s2\" }\n"
                  "    ShaftLink { source: \"c\" sourceSocket: \"s1\" target: \"w\" targetSocket: \"s2\" maxAngleDeg: 75 maxStretch: 0.2 }\n"
                  "}\n");
        const auto badSceneFile = tmpDir / "Content/Scenes/BadVehicle.kitescene";
        WriteText(badSceneFile,
                  "Scene: Bad\nEntities:\n  - Entity: 1\n"
                  "    " + std::string("KitePlugin_") + HexEncode("kite.vehicle/PowerSource") + ":\n"
                  "      Payload: " + HexEncode("IdleRpm: 5000\nRedlineRpm: 3000\nOutputTargetEntity: 0\n") + "\n"
                  "    " + std::string("KitePlugin_") + HexEncode("kite.vehicle/TrackBeltModule") + ":\n"
                  "      Payload: " + HexEncode("RoadWheelCount: 1\nBeltTotalLength: 0.2\nShoeMeshPath: \"\"\n") + "\n");

        CookSnapshot snap{};
        snap.ProjectDirectory = tmpDir;
        snap.AssetDirectory = tmpDir / "Content";
        snap.Files.push_back({ "blueprints/badrig.kiteasset", "Blueprints/BadRig.kiteasset", badBpFile, UUID(1u), false, "", 100u });
        snap.Files.push_back({ "scenes/badvehicle.kitescene", "Scenes/BadVehicle.kitescene", badSceneFile, UUID(2u), false, "", 100u });
        CookGraph graph{};
        const AssetLintReport report = AssetLinter::LintSnapshot(snap, graph);
        bool sawD1 = false, sawD2 = false, sawD3 = false, sawD4 = false, sawD5 = false;
        for (const auto& d : report.Diagnostics) {
            if (d.Code == "D001") sawD1 = true;
            if (d.Code == "D002") sawD2 = true;
            if (d.Code == "D003") sawD3 = true;
            if (d.Code == "D004") sawD4 = true;
            if (d.Code == "D005") sawD5 = true;
        }
        Require(sawD1 && sawD2 && sawD3 && sawD4 && sawD5, "AssetLinter must emit all D001..D005 vehicle diagnostics");

        // CLI vehicle-inspect check (text & json).
        const std::string cookerExe(KITE_COOKER_EXE);
        std::string outJson, outText;
        const int rcJson = RunCommandCapture("\"" + cookerExe + "\" vehicle-inspect \"" + bpCliFile.generic_string() + "\" --format json", outJson);
        Require(rcJson == 0 && outJson.find("\"ok\":true") != std::string::npos && outJson.find("1400.00") != std::string::npos,
                ("vehicle-inspect blueprint json failed: " + outJson).c_str());

        const std::string sampleScene = (std::filesystem::path(KITE_SOURCE_DIR) / "Plugins/Vehicle/Content/Scenes/SampleVehicle.kitescene").generic_string();
        const int rcText = RunCommandCapture("\"" + cookerExe + "\" vehicle-inspect \"" + sampleScene + "\" --format text", outText);
        Require(rcText == 0 && outText.find("kite.vehicle/VehicleAssembly") != std::string::npos,
                ("vehicle-inspect scene text failed: " + outText).c_str());

        std::filesystem::remove_all(tmpDir, ec);
        std::cout << "[PASS] KiteM66CraftingCookerAndToolingTests\n" << std::flush;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 0;
    } catch (const TestFail& ex) {
        std::cerr << "[FAIL] " << ex.Message << "\n" << std::flush;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 1;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] Unexpected exception: " << ex.what() << "\n" << std::flush;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 1;
    }
}
