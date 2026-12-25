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
#include <Kite/CookGraph.hpp>
#include <Kite/Entity.hpp>
#include <Kite/ExtensionDocument.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/PluginRuntime.hpp>
#include <Kite/PluginSDK.hpp>
#include <Kite/PluginServices.hpp>
#include <Kite/PropertyReflection.hpp>
#include <Kite/Scene.hpp>
#include <Kite/ScenePluginContractBridge.hpp>
#include <Kite/SceneSerializer.hpp>
#include <Kite/ScriptModule.hpp>
#include <Kite/ScriptableEntity.hpp>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace Kite;

static_assert(KITE_SCRIPT_ABI_VERSION == 5, "M65 must preserve KITE_SCRIPT_ABI_VERSION == 5");

void Require(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        std::exit(1);
    }
}

std::string ReadAllText(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

void WriteText(const std::filesystem::path& p, const std::string& content) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out << content;
}

int RunCommandCapture(const std::string& cmd, std::string& outText) {
    outText.clear();
#ifdef _WIN32
    // Wrap the full command line so cmd.exe /c preserves quoted executable and argument paths.
    const std::string wrapped = "\"" + cmd + " 2>&1\"";
    FILE* pipe = _popen(wrapped.c_str(), "r");
#else
    FILE* pipe = popen((cmd + " 2>&1").c_str(), "r");
#endif
    if (!pipe) return -1;
    char buf[512];
    while (std::fgets(buf, sizeof(buf), pipe)) {
        outText += buf;
    }
#ifdef _WIN32
    return _pclose(pipe);
#else
    return pclose(pipe);
#endif
}

struct TestContractV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    int (*AddValues)(int a, int b);
};

struct TestEventPayload {
    std::uint32_t Code;
    float Magnitude;
};

int AddValuesImpl(int a, int b) { return a + b; }

TestContractV1 g_Contract{sizeof(TestContractV1), 1u, &AddValuesImpl};
const SDK::PluginBusService* g_Bus = nullptr;
std::uint64_t g_Owner = 0u;
int g_PluginEventCount = 0;
TestEventPayload g_LastPluginEvent{};

void OnPluginEvent(void*, std::uint64_t, const char*, const void* payload, std::uint32_t bytes) {
    if (payload && bytes == sizeof(TestEventPayload)) {
        std::memcpy(&g_LastPluginEvent, payload, sizeof(TestEventPayload));
        ++g_PluginEventCount;
    }
}

inline constexpr char kPluginId[] = "test.contract";
inline constexpr char kModId[] = "TestContractRuntime";
inline constexpr const char* kContractId = "test.contract.math.v1";
inline constexpr const char* kTopic = "test.contract.ping.v1";

const PluginRuntime::PluginDescriptor* GetDesc() noexcept {
    static const PluginRuntime::PluginDescriptor d{
        sizeof(PluginRuntime::PluginDescriptor),
        PluginRuntime::kPluginAbiVersion,
        kPluginId,
        kModId,
        KITE_PLUGIN_BUILD_CONFIGURATION,
        KITE_PLUGIN_SDK_FINGERPRINT,
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT
    };
    return &d;
}

std::uint64_t g_PluginSubId = 0u;

bool StartPlugin(const PluginRuntime::PluginHostApi* host) noexcept {
    g_Bus = static_cast<const SDK::PluginBusService*>(
        host->get_service(host->user_data, SDK::PluginBusServiceId, sizeof(SDK::PluginBusService)));
    if (!g_Bus) return false;
    g_Owner = host->owner_id;
    if (g_Bus->RegisterPluginInterface(g_Bus->User, g_Owner, kContractId, &g_Contract, sizeof(g_Contract)) != SDK::PluginBusStatus::Ok) {
        return false;
    }
    return g_Bus->SubscribePluginEvent(g_Bus->User, g_Owner, kTopic, &OnPluginEvent, nullptr, &g_PluginSubId) == SDK::PluginBusStatus::Ok;
}

void StopPlugin() noexcept {}

class TestConsumerScript final : public ScriptableEntity {
public:
    int ReceivedCount = 0;
    TestEventPayload LastPayload{};
    static void OnScriptEvent(void* userData, const char*, const void* payload, std::uint32_t bytes) {
        auto* self = static_cast<TestConsumerScript*>(userData);
        if (self && payload && bytes == sizeof(TestEventPayload)) {
            std::memcpy(&self->LastPayload, payload, sizeof(TestEventPayload));
            ++self->ReceivedCount;
        }
    }
};

} // namespace

int main() {
    Log::Init();
    std::string err;

    // 1. ScriptableEntity ABI v5 PluginContractBridge & bidirectional events + auto cleanup.
    {
        PluginRuntime::RegistrationRegistry registry;
        PluginServiceSession services(registry);
        Require(services.Bind(err), ("Bind failed: " + err).c_str());

        PluginRuntime::LoadRequest req{};
        req.Expected.PluginId = kPluginId;
        req.Expected.ModuleName = kModId;
        req.Expected.Product = Plugin::ProductKind::Runtime;
        req.Expected.Configuration = KITE_PLUGIN_BUILD_CONFIGURATION;
        req.Expected.SdkFingerprint = KITE_PLUGIN_SDK_FINGERPRINT;
        req.Expected.ToolchainFingerprint = KITE_PLUGIN_TOOLCHAIN_FINGERPRINT;
        services.Attach(req);

        PluginRuntime::NativePlugin plugin;
        Require(plugin.LoadStatic(req, {&GetDesc, &StartPlugin, &StopPlugin}, registry, err),
                ("LoadStatic contract plugin failed: " + err).c_str());

        {
            Scene scene;
            Entity e = scene.CreateEntity("ScriptConsumer");
            TestConsumerScript script;
            script.SetEntity(e);
            script.SetSlotID(UUID(9001u));

            const auto* contract = script.QueryPluginContract<TestContractV1>(kContractId);
            Require(contract && contract->AddValues && contract->AddValues(19, 23) == 42,
                    "ScriptableEntity::QueryPluginContract<T> failed");

            Require(script.SubscribePluginEventRaw(kTopic, &TestConsumerScript::OnScriptEvent, &script),
                    "SubscribePluginEventRaw failed");
            Require(ScenePluginContractBridge::GetSubscriptionCount(scene.GetInstanceId()) == 1u,
                    "Subscription count should be 1");

            // Script -> Plugin & Script.
            const TestEventPayload p1{7u, 1.5f};
            Require(script.PublishPluginEvent(kTopic, p1), "PublishPluginEvent failed");
            Require(g_PluginEventCount == 1 && g_LastPluginEvent.Code == 7u,
                    "Plugin did not receive script-published event");
            Require(script.ReceivedCount == 1 && script.LastPayload.Code == 7u,
                    "Script did not receive published event");

            // Plugin -> Script.
            const TestEventPayload p2{99u, 3.25f};
            Require(g_Bus->PublishPluginEvent(g_Bus->User, g_Owner, scene.GetInstanceId(), kTopic, &p2, sizeof(p2)) == SDK::PluginBusStatus::Ok,
                    "PluginBus PublishPluginEvent failed");
            Require(script.ReceivedCount == 2 && script.LastPayload.Code == 99u,
                    "Script did not receive plugin-published event");

            // Cleanup on OnRuntimeStop / OnPreScriptReload.
            scene.OnPreScriptReload();
            Require(ScenePluginContractBridge::GetSubscriptionCount(scene.GetInstanceId()) == 0u,
                    "OnPreScriptReload must clear script plugin event subscriptions");

            // Re-subscribe and verify OnRuntimeStop clears too.
            Require(script.SubscribePluginEventRaw(kTopic, &TestConsumerScript::OnScriptEvent, &script),
                    "Re-subscribe failed");
            scene.OnRuntimeStop();
            Require(ScenePluginContractBridge::GetSubscriptionCount(scene.GetInstanceId()) == 0u,
                    "OnRuntimeStop must clear script plugin event subscriptions");

            // Re-subscribe and verify Scene::~Scene() clears automatically.
            Require(script.SubscribePluginEventRaw(kTopic, &TestConsumerScript::OnScriptEvent, &script),
                    "Re-subscribe before destructor failed");
            const std::uint64_t doomedSceneId = scene.GetInstanceId();
            Require(ScenePluginContractBridge::GetSubscriptionCount(doomedSceneId) == 1u,
                    "Expected 1 subscription before Scene destruction");
        }
        Require(ScenePluginContractBridge::GetSubscriptionCount() == 0u,
                "Scene::~Scene must clear remaining script plugin event subscriptions");

        plugin.Stop();
        services.Stop();
    }

    // 2. Plugins/Vehicle v1 dogfood check.
    const std::filesystem::path srcRoot(KITE_SOURCE_DIR);
    {
        const auto vehicleScenePath = srcRoot / "Plugins/Vehicle/Content/Scenes/SampleVehicle.kitescene";
        const std::string vehicleSceneText = ReadAllText(vehicleScenePath);
        Require(!vehicleSceneText.empty(), "SampleVehicle.kitescene missing or empty");
        Scene vScene;
        SceneSerializer ser(&vScene);
        Require(ser.DeserializeFromString(vehicleSceneText), "SampleVehicle.kitescene failed to deserialize");
        const std::string vRt = ReadAllText(srcRoot / "Plugins/Vehicle/Runtime/src/VehiclePluginRuntime.cpp") +
                                ReadAllText(srcRoot / "Plugins/Vehicle/Runtime/src/VehicleModularRuntime.cpp");
        const std::string vEd = ReadAllText(srcRoot / "Plugins/Vehicle/Editor/src/VehiclePluginEditor.cpp");
        Require(vRt.find("ComponentSchemaDescPOD") != std::string::npos &&
                vRt.find("RegisterComponentEx") != std::string::npos &&
                vRt.find("KITE_SDK_FIELD") != std::string::npos,
                "VehiclePluginRuntime missing Plugin 2.0 schema/handle usage");
        Require(vEd.find("ResolveComponentType") != std::string::npos &&
                vEd.find("GetComponentByHandle") != std::string::npos,
                "VehiclePluginEditor missing handle resolution");
    }

    const auto tmpRoot = std::filesystem::temp_directory_path() / "kite_m65_wave4";
    std::error_code ec;
    std::filesystem::remove_all(tmpRoot, ec);
    std::filesystem::create_directories(tmpRoot);

    // 3. Templates/ProjectPlugin 2.0 generation via scripts/create_project_plugin.py.
    const auto projDir = tmpRoot / "DemoProj";
    const auto projFile = projDir / "DemoProj.kiteproj";
    WriteText(projFile, "Project:\n  SchemaVersion: 2\n  Name: DemoProj\n  AssetDirectory: Content\n  SelectedPlugins: []\n");
    {
        std::string cmdOut;
        const std::string pyCmd = "python \"" + (srcRoot / "scripts/create_project_plugin.py").generic_string() +
                                  "\" \"" + projFile.generic_string() +
                                  "\" --id studio.mover --module StudioMover --name \"Studio Mover\"";
        const int rc = RunCommandCapture(pyCmd, cmdOut);
        Require(rc == 0, ("create_project_plugin.py failed: " + cmdOut).c_str());

        const auto generated = projDir / "Plugins/StudioMover";
        const std::string contracts = ReadAllText(generated / "Include/Contracts.hpp");
        const std::string mover = ReadAllText(generated / "Runtime/Mover.cpp");
        const std::string inspector = ReadAllText(generated / "Editor/Inspector.cpp");
        const std::string manifest = ReadAllText(generated / "StudioMover.kiteplugin");
        Require(!contracts.empty() && contracts.find("StudioMoverContractV1") != std::string::npos,
                "Generated Include/Contracts.hpp missing contract placeholder substitution");
        Require(mover.find("KITE_SDK_FIELD") != std::string::npos &&
                mover.find("RegisterComponentEx") != std::string::npos &&
                mover.find("UpdateBatch") != std::string::npos &&
                mover.find("__declspec(dllimport)") == std::string::npos &&
                mover.find("__declspec(dllexport)") == std::string::npos,
                "Generated Mover.cpp does not conform to Plugin 2.0 template");
        Require(inspector.find("ResolveComponentType") != std::string::npos &&
                inspector.find("__declspec(dllimport)") == std::string::npos,
                "Generated Inspector.cpp still uses __declspec(dllimport) or lacks ResolveComponentType");
        Require(manifest.find("\"id\": \"studio.mover\"") != std::string::npos,
                "Generated .kiteplugin manifest invalid");
    }

    // 4. AssetLinter P006, P007, P008 checks.
    {
        // P006: corrupted POD TypeDescriptor (overlapping + misaligned).
        TypeDescriptor badDesc;
        badDesc.TypeName = "lint.bad/Overlap";
        PropertyMeta f1;
        f1.Name = "A"; f1.Type = PropertyType::Float; f1.SizeBytes = 4u; f1.ByteOffset = 0u; f1.UseByteOffset = true;
        PropertyMeta f2;
        f2.Name = "B"; f2.Type = PropertyType::Float; f2.SizeBytes = 4u; f2.ByteOffset = 2u; f2.UseByteOffset = true;
        badDesc.Properties = {f1, f2};
        Require(ReflectionRegistry::Get().RegisterType(badDesc), "Register bad lint descriptor failed");
        std::vector<CookGraphDiagnostic> p006Diags;
        AssetLinter::ValidateReflectedPodSchemas(p006Diags);
        ReflectionRegistry::Get().UnregisterType("lint.bad/Overlap");
        bool sawP006 = false;
        for (const auto& d : p006Diags) if (d.Code == "P006") sawP006 = true;
        Require(sawP006, "AssetLinter failed to emit P006 for invalid POD schema layout");

        // P007: cyclic plugin manifests.
        const auto cycProj = tmpRoot / "CycleProj";
        const auto cycProjFile = cycProj / "CycleProj.kiteproj";
        WriteText(cycProjFile, "Project:\n  SchemaVersion: 2\n  Name: CycleProj\n  AssetDirectory: Content\n  SelectedPlugins: [cyc.a]\n");
        WriteText(cycProj / "Plugins/A/A.kiteplugin",
                  "{\"schema\":1,\"id\":\"cyc.a\",\"name\":\"A\",\"version\":\"1.0.0\",\"engineApi\":1,"
                  "\"platforms\":[\"windows-x64\"],\"dependencies\":[{\"id\":\"cyc.b\",\"version\":\"1.0.0\"}],"
                  "\"modules\":[{\"name\":\"ModA\",\"kind\":\"runtime\",\"sourceRoot\":\"Runtime\"}]}\n");
        WriteText(cycProj / "Plugins/B/B.kiteplugin",
                  "{\"schema\":1,\"id\":\"cyc.b\",\"name\":\"B\",\"version\":\"1.0.0\",\"engineApi\":1,"
                  "\"platforms\":[\"windows-x64\"],\"dependencies\":[{\"id\":\"cyc.a\",\"version\":\"1.0.0\"}],"
                  "\"modules\":[{\"name\":\"ModB\",\"kind\":\"runtime\",\"sourceRoot\":\"Runtime\"}]}\n");

        // P008: scene with unknown key on registered reflected component & optional unloaded plugin.
        TypeDescriptor knownDesc;
        knownDesc.TypeName = "lint.known/Widget";
        PropertyMeta kw;
        kw.Name = "Speed"; kw.Type = PropertyType::Float; kw.SizeBytes = 4u; kw.ByteOffset = 0u; kw.UseByteOffset = true;
        knownDesc.Properties = {kw};
        Require(ReflectionRegistry::Get().RegisterType(knownDesc), "Register known lint descriptor failed");

        std::ostringstream extOut;
        ExtensionDocument docUnknownKey{"lint.known/Widget", 1u, false, false, "Speed: 5\nBogusKey: 9\n"};
        WriteExtensionDocument(extOut, docUnknownKey);
        const auto sceneFile = cycProj / "Content/Scenes/LintScene.kitescene";
        WriteText(sceneFile,
                  "# Kite Scene Definition File\nScene: Lint\nEntities:\n  - Entity: 1\n"
                  "    TagComponent:\n      Tag: Root\n"
                  "    TransformComponent:\n"
                  "      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
                  "    HierarchyComponent:\n      Parent: 0\n" + extOut.str());

        CookSnapshot snap;
        snap.ProjectDirectory = cycProj;
        snap.AssetDirectory = cycProj / "Content";
        snap.Config.SelectedPlugins = {"cyc.a"};
        snap.Files.push_back({"scenes/lintscene.kitescene", "Scenes/LintScene.kitescene", sceneFile, UUID(1u), false, "", 100u});
        snap.FileIndexByKey["scenes/lintscene.kitescene"] = 0u;
        CookGraph graph;
        graph.ReachableRuntimeAssets.push_back("Scenes/LintScene.kitescene");
        const AssetLintReport report = AssetLinter::LintSnapshot(snap, graph);
        ReflectionRegistry::Get().UnregisterType("lint.known/Widget");

        bool sawP007 = false, sawP008 = false;
        for (const auto& d : report.Diagnostics) {
            if (d.Code == "P007" && d.Message.find("cycle") != std::string::npos) sawP007 = true;
            if (d.Code == "P008") sawP008 = true;
        }
        Require(sawP007, "AssetLinter failed to emit P007 for cyclic plugin dependencies");
        Require(sawP008, "AssetLinter failed to emit P008 for unknown key / optional plugin");
    }

    // 5. KiteCooker plugin-inspect --format text and --format json.
    {
        const std::string cookerExe(KITE_COOKER_EXE);
        const std::string sampleScene = (srcRoot / "Plugins/Vehicle/Content/Scenes/SampleVehicle.kitescene").generic_string();
        std::string outJson, outText;
        const int rcJson = RunCommandCapture("\"" + cookerExe + "\" plugin-inspect \"" + sampleScene + "\" --format json", outJson);
        Require(rcJson == 0 && outJson.find("\"ok\":true") != std::string::npos &&
                outJson.find("kite.vehicle/VehicleAssembly") != std::string::npos &&
                outJson.find("\"resolvedOrder\"") != std::string::npos,
                ("plugin-inspect json failed: " + outJson).c_str());

        const int rcText = RunCommandCapture("\"" + cookerExe + "\" plugin-inspect \"" + projFile.generic_string() + "\" --format text", outText);
        Require(rcText == 0 && outText.find("studio.mover") != std::string::npos,
                ("plugin-inspect text failed: " + outText).c_str());
    }

    std::filesystem::remove_all(tmpRoot, ec);
    std::cout << "[PASS] KiteM65ScriptContractAndTemplateTests\n";
    return 0;
}
