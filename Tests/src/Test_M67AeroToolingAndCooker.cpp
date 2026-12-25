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

#include <Kite/AirfoilProfile.hpp>
#include <Kite/AssetLinter.hpp>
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

#include "KiteVehicle/VehicleAeroTypes.hpp"
#include "KiteVehicle/VehicleAeroWing.hpp"
#include "KiteVehicle/VehicleContraptionBuilder.hpp"
#include "KiteVehicle/VehicleJetAndFCS.hpp"
#include "KiteVehicle/VehicleModularRuntime.hpp"
#include "KiteVehicle/VehicleModularTypes.hpp"
#include "KiteVehicle/VehiclePowertrainRuntime.hpp"
#include "KiteVehicle/VehicleRotorBEMT.hpp"
#include "KiteVehicle/VehicleRotorTypes.hpp"
#include "KiteVehicle/VehicleTrackRuntime.hpp"
#include "KiteVehicle/VehicleWheelRuntime.hpp"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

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

struct AeroScriptConsumer : public ScriptableEntity {};

const SDK::RuntimeServices* g_Runtime = nullptr;
const SDK::PhysicsService* g_Physics = nullptr;
const SDK::PluginBusService* g_Bus = nullptr;
const SDK::ProceduralGeometryService* g_ProcGeo = nullptr;
const SDK::EnvironmentService* g_Env = nullptr;
std::uint64_t g_Owner = 0u;

const PluginRuntime::PluginDescriptor* GetTestDesc() noexcept {
    static const PluginRuntime::PluginDescriptor d{
        sizeof(PluginRuntime::PluginDescriptor),
        PluginRuntime::kPluginAbiVersion,
        "kite.vehicle",
        "VehicleAeroToolTestRuntime",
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
    g_Env = static_cast<const SDK::EnvironmentService*>(host->get_service(host->user_data, SDK::EnvironmentServiceId, sizeof(SDK::EnvironmentService)));
    if (!g_Runtime || !g_Physics || !g_Bus) return false;
    return RegisterModularVehicleComponents(g_Runtime, g_Physics, g_Owner) &&
           RegisterPowertrainComponents(g_Runtime, g_Physics, g_Owner) &&
           RegisterWheelAndBusComponents(g_Runtime, g_Physics, g_Bus, g_Owner) &&
           RegisterTrackComponents(g_Runtime, g_Physics, g_ProcGeo, g_Owner) &&
           RegisterAeroWingComponents(g_Runtime, g_Physics, g_Env, g_Owner) &&
           RegisterRotorComponents(g_Runtime, g_Physics, g_Env, g_ProcGeo, g_Owner) &&
           RegisterPropulsionAndFcsComponents(g_Runtime, g_Physics, g_Owner) &&
           RegisterContraptionBuilder(g_Runtime, g_Physics, g_Bus, g_Owner);
}

void StopTestPlugin() noexcept {
    UnregisterContraptionBuilder();
    UnregisterPropulsionAndFcsState();
    UnregisterRotorState();
    UnregisterAeroWingState();
    UnregisterTrackState();
    UnregisterWheelAndBusState();
    UnregisterPowertrainState();
    UnregisterModularVehicleState();
}

} // namespace

int main() {
    Log::Init();
    try {
        // 1. QueryPluginContract<VehicleAssemblyInterfaceV1>()->GetVehicleAeroTelemetry parity.
        {
            PluginRuntime::RegistrationRegistry reg;
            PluginServiceSession services(reg);
            std::string err;
            Require(services.Bind(err), ("PluginServiceSession Bind failed: " + err).c_str());

            PluginRuntime::LoadRequest req{};
            req.Expected.PluginId = "kite.vehicle";
            req.Expected.ModuleName = "VehicleAeroToolTestRuntime";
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
            Entity root = scene.CreateEntity("TestPlane");
            const std::uint64_t rootId = static_cast<std::uint64_t>(root.GetUUID());
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, { sceneId, rootId }, kVehicleAssemblyTypeId, nullptr, 0u), "Set Assembly failed");
            auto* asmComp = static_cast<VehicleAssemblyComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, { sceneId, rootId }, GetVehicleAssemblyHandle()));
            asmComp->TotalMassKg = 1000.0f;
            asmComp->CenterOfMass[2] = 0.0f;

            Entity wingEnt = scene.CreateEntity("MainWing");
            const std::uint64_t wingId = static_cast<std::uint64_t>(wingEnt.GetUUID());
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, { sceneId, wingId }, kAeroWingModuleTypeId, nullptr, 0u), "Set Wing failed");
            auto* wing = static_cast<AeroWingModuleComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, { sceneId, wingId }, GetAeroWingModuleHandle()));
            wing->AssemblyRootEntity = rootId;
            wing->SpanMeters = 10.0f;
            wing->RootChordMeters = 1.6f;
            wing->TipChordMeters = 1.2f;
            wing->LocalOffset[2] = -0.35f; // CoL aft of CoM -> positive static pitch margin!

            AeroScriptConsumer script;
            script.SetEntity(root);
            script.SetSlotID(UUID(42u));
            const auto* iface = script.QueryPluginContract<SDK::Contracts::VehicleAssemblyInterfaceV1>(
                SDK::Contracts::kVehicleAssemblyInterfaceV1);
            Require(iface != nullptr && iface->GetVehicleAeroTelemetry != nullptr,
                    "GetVehicleAeroTelemetry missing on kVehicleAssemblyInterfaceV1");

            SDK::Contracts::VehicleAeroTelemetryV1 tel{};
            Require(iface->GetVehicleAeroTelemetry(iface->User, sceneId, rootId, &tel), "GetVehicleAeroTelemetry call failed");
            Require(tel.Valid && tel.HasFixedWing && tel.TotalWingAreaM2 > 13.0f, "Expected wing area ~14 m2");
            Require(tel.StaticPitchMargin > 0.1f, "Expected positive static pitch margin when CoL aft of CoM");
            Require(tel.EstimatedStallSpeedMps > 10.0f, "Expected realistic stall speed estimate");

            plugin.Stop();
        }

        // 2. VehicleCooker KTDC AFOL cook & decode round-trip.
        {
            AirfoilProfileData src{};
            Require(AirfoilProfileCodec::CreateCanonicalPreset("NACA_2412", src), "Preset failed");
            const std::string text = AirfoilProfileCodec::SerializeText(src);
            const SHA256Digest key = VehicleCooker::ComputeAirfoilProfileProductKey(text, SHA256Digest{});
            std::vector<uint8_t> cooked;
            std::string err;
            Require(VehicleCooker::CookAirfoilProfileTextToBinary(text, key, cooked, err),
                    ("CookAirfoilProfileTextToBinary failed: " + err).c_str());
            AirfoilProfileData decoded{};
            Require(AirfoilProfileCodec::DecodeBinary(cooked.data(), cooked.size(), decoded, &err),
                    ("DecodeBinary cooked AFOL failed: " + err).c_str());
            Require(decoded.Name == "NACA_2412" && decoded.Polars.size() == src.Polars.size(), "AFOL round-trip mismatch");
        }

        // 3. AssetLinter D006-D009 diagnostics + KiteCooker vehicle-inspect CLI.
        {
            const auto tmpRoot = std::filesystem::temp_directory_path() / "kite_m67_aero_lint_test";
            std::filesystem::remove_all(tmpRoot);
            const auto assets = tmpRoot / "assets";
            WriteText(tmpRoot / "Project.kiteproj", "Project:\n  SchemaVersion: 2\n  Name: AeroLint\n  AssetDirectory: assets\n");
            WriteText(assets / "BadAirfoil.kiteasset", "AirfoilProfile {\n    name: \"Bad\"\n    stallAngleDeg: 15\n}\n");

            const std::string badWing = "SpanMeters: -2.0\nRootChordMeters: 0.0\n";
            const std::string badRotor = "BladeCount: 0\nRotorInertiaKgM2: -1\nRadiusMeters: 0\nDriveInputEntity: 0\n";
            const std::string badScene =
                "Scene: BadAero\nEntities:\n  - Entity: 100\n    TransformComponent:\n      Translation: [0,0,0]\n"
                "    KitePlugin_" + HexEncode("kite.vehicle/AeroWingModule") + ":\n      Schema: 1\n      Required: false\n      EntityReferences: true\n      Payload: " + HexEncode(badWing) + "\n"
                "    KitePlugin_" + HexEncode("kite.vehicle/RotorDiskModule") + ":\n      Schema: 1\n      Required: false\n      EntityReferences: true\n      Payload: " + HexEncode(badRotor) + "\n";
            WriteText(assets / "BadAero.kitescene", badScene);

            // Unstable aircraft blueprint (CoL ahead of CoM, no control surface, no FCS -> D008 + D009).
            const std::string unstableBp =
                "VehicleBlueprint {\n    name: \"Unstable\"\n"
                "    Part { id: \"body\" role: \"Chassis\" massKg: 800 position: [0,0,0] halfExtents: [0.6,0.5,2.0] }\n"
                "    Part { id: \"wing\" role: \"AeroWingModule\" massKg: 120 position: [0,0,1.2] halfExtents: [5.0,0.1,0.8] }\n"
                "}\n";
            WriteText(assets / "Unstable.kiteasset", unstableBp);

            CookSnapshot snap{};
            snap.ProjectDirectory = tmpRoot;
            snap.AssetDirectory = assets;
            snap.Files.push_back({ "badairfoil.kiteasset", "BadAirfoil.kiteasset", assets / "BadAirfoil.kiteasset", UUID(1u), false, "", 100u });
            snap.Files.push_back({ "badaero.kitescene", "BadAero.kitescene", assets / "BadAero.kitescene", UUID(2u), false, "", 100u });
            snap.Files.push_back({ "unstable.kiteasset", "Unstable.kiteasset", assets / "Unstable.kiteasset", UUID(3u), false, "", 100u });
            CookGraph graph{};
            const AssetLintReport report = AssetLinter::LintSnapshot(snap, graph);
            bool sawD006 = false, sawD007 = false, sawD008 = false, sawD009 = false;
            for (const auto& d : report.Diagnostics) {
                if (d.Code == "D006") sawD006 = true;
                if (d.Code == "D007") sawD007 = true;
                if (d.Code == "D008") sawD008 = true;
                if (d.Code == "D009") sawD009 = true;
            }
            Require(sawD006 && sawD007 && sawD008 && sawD009, "Expected D006, D007, D008, and D009 diagnostics");

            // KiteCooker vehicle-inspect on AirfoilProfile preset (text + json).
            const std::string presetPath = (std::filesystem::path(KITE_SOURCE_DIR) / "Plugins/Vehicle/Content/Airfoils/NACA_2412.kiteasset").string();
            std::string outText, outJson;
            const std::string cooker = KITE_COOKER_EXE;
            Require(RunCommandCapture("\"" + cooker + "\" vehicle-inspect \"" + presetPath + "\"", outText) == 0 &&
                        outText.find("AirfoilProfile: NACA_2412") != std::string::npos,
                    "vehicle-inspect text on AirfoilProfile failed");
            Require(RunCommandCapture("\"" + cooker + "\" vehicle-inspect \"" + presetPath + "\" --format json", outJson) == 0 &&
                        outJson.find("\"kind\":\"AirfoilProfile\"") != std::string::npos,
                    "vehicle-inspect json on AirfoilProfile failed");
            std::filesystem::remove_all(tmpRoot);
        }

        std::cout << "KiteM67AeroToolingAndCookerTests PASS" << std::endl;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 0;
    } catch (const TestFail& f) {
        std::cerr << "FAIL: " << f.Message << std::endl;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 1;
    }
}
