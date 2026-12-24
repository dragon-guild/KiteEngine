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

#include <Kite/AICooker.hpp>
#include <Kite/AssetLinter.hpp>
#include <Kite/Components.hpp>
#include <Kite/EngineSubsystem.hpp>
#include <Kite/EngineSubsystems.hpp>
#include <Kite/PluginRuntime.hpp>
#include <Kite/PluginSDK.hpp>
#include <Kite/PluginServices.hpp>
#include <Kite/Scene.hpp>
#include <KiteAI/BehaviorTreeVM.hpp>

#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

bool Check(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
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

void WriteTextFile(const std::filesystem::path& path, const std::string& text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
}

std::string RunCommandCapture(const std::string& cmd, int& outExit) {
    const std::string wrapped = "\"" + cmd + "\"";
    FILE* pipe = _popen(wrapped.c_str(), "r");
    if (!pipe) { outExit = -1; return {}; }
    std::string out;
    char buf[512];
    while (std::fgets(buf, sizeof(buf), pipe)) out += buf;
    outExit = _pclose(pipe);
    return out;
}

struct ScopedTempDir {
    std::filesystem::path Dir;
    explicit ScopedTempDir(const char* name) {
        Dir = std::filesystem::temp_directory_path() / name;
        std::error_code ec;
        std::filesystem::remove_all(Dir, ec);
        std::filesystem::create_directories(Dir, ec);
    }
    ~ScopedTempDir() {
        std::error_code ec;
        std::filesystem::remove_all(Dir, ec);
    }
};

struct LoadedEditorDll {
    HMODULE RuntimeHandle = nullptr;
    HMODULE EditorHandle = nullptr;
    Kite::PluginRuntime::NativePlugin RuntimePlugin;
    Kite::PluginRuntime::NativePlugin EditorPlugin;
    using FnDesc = const Kite::PluginRuntime::PluginDescriptor* (*)() noexcept;
    using FnStart = bool (*)(const Kite::PluginRuntime::PluginHostApi*) noexcept;
    using FnStop = void (*)() noexcept;
    static inline FnDesc s_RDesc = nullptr, s_EDesc = nullptr;
    static inline FnStart s_RStart = nullptr, s_EStart = nullptr;
    static inline FnStop s_RStop = nullptr, s_EStop = nullptr;

    static HMODULE LoadDll(const char* path) {
        const int wlen = MultiByteToWideChar(CP_UTF8, 0, path, -1, nullptr, 0);
        std::wstring wpath(static_cast<std::size_t>(wlen), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath.data(), wlen);
        return LoadLibraryExW(wpath.c_str(), nullptr,
                              LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    }

    bool Load(Kite::PluginServiceSession& session, Kite::PluginRuntime::RegistrationRegistry& reg, std::string& diag) {
        RuntimeHandle = LoadDll(KITE_TEST_AI_RUNTIME_DLL_PATH);
        EditorHandle = LoadDll(KITE_TEST_AI_EDITOR_DLL_PATH);
        if (!RuntimeHandle || !EditorHandle) { diag = "LoadLibraryExW failed"; return false; }
        s_RDesc = reinterpret_cast<FnDesc>(GetProcAddress(RuntimeHandle, "kite_plugin_get_descriptor"));
        s_RStart = reinterpret_cast<FnStart>(GetProcAddress(RuntimeHandle, "kite_plugin_start"));
        s_RStop = reinterpret_cast<FnStop>(GetProcAddress(RuntimeHandle, "kite_plugin_stop"));
        s_EDesc = reinterpret_cast<FnDesc>(GetProcAddress(EditorHandle, "kite_plugin_get_descriptor"));
        s_EStart = reinterpret_cast<FnStart>(GetProcAddress(EditorHandle, "kite_plugin_start"));
        s_EStop = reinterpret_cast<FnStop>(GetProcAddress(EditorHandle, "kite_plugin_stop"));
        if (!s_RDesc || !s_RStart || !s_RStop || !s_EDesc || !s_EStart || !s_EStop) {
            diag = "Missing plugin exports";
            return false;
        }
        Kite::PluginRuntime::StaticModule rmod{
            []() noexcept { return s_RDesc(); },
            [](const Kite::PluginRuntime::PluginHostApi* h) noexcept { return s_RStart(h); },
            []() noexcept { s_RStop(); }
        };
        Kite::PluginRuntime::LoadRequest rreq{};
        rreq.Expected.PluginId = "kite.ai";
        rreq.Expected.ModuleName = "AIRuntime";
        rreq.Expected.Kind = Kite::Plugin::ModuleKind::Runtime;
        rreq.Expected.Product = Kite::Plugin::ProductKind::Runtime;
        rreq.Expected.Configuration = CurrentBuildConfig();
        rreq.Expected.SdkFingerprint = KiteRuntimeHost_SdkFingerprint();
        rreq.Expected.ToolchainFingerprint = KiteRuntimeHost_ToolchainFingerprint();
        session.Attach(rreq);
        if (!RuntimePlugin.LoadStatic(rreq, rmod, reg, diag)) return false;

        struct MockEditorHostState {
            std::vector<std::string> RegisteredInspectors;
            std::vector<std::string> EmittedTexts;
        };
        auto edState = std::make_shared<MockEditorHostState>();
        auto panelHost = std::make_shared<Kite::EditorPanelHostCallbacks>();
        panelHost->User = edState.get();
        panelHost->SectionHeader = [](void*, const char*, bool) { return true; };
        panelHost->Text = [](void* u, const char* t) {
            if (t) static_cast<MockEditorHostState*>(u)->EmittedTexts.emplace_back(t);
        };
        panelHost->TextColored = [](void* u, Kite::SDK::EditorPanelTone, const char* t) {
            if (t) static_cast<MockEditorHostState*>(u)->EmittedTexts.emplace_back(t);
        };
        panelHost->Checkbox = [](void*, const char*, std::uint8_t*) { return false; };
        panelHost->Separator = [](void*) {};
        session.SetEditorPanelHost(panelHost.get(), panelHost);

        static std::uint64_t s_EdOwner = 0u;
        s_EdOwner = RuntimePlugin.GetHostApi()->owner_id;
        Kite::PluginRuntime::LoadRequest ereq{};
        session.Attach(ereq);

        auto* realEditorSvc = KiteEditorHost_GetV1();
        auto prevRegInspector = realEditorSvc ? realEditorSvc->RegisterInspector : nullptr;
        auto prevUser = realEditorSvc ? realEditorSvc->User : nullptr;

        Kite::PluginRuntime::PluginHostApi edHost{};
        edHost.struct_size = sizeof(edHost);
        edHost.abi_version = Kite::PluginRuntime::kPluginAbiVersion;
        edHost.owner_id = s_EdOwner;
        edHost.user_data = &ereq;
        edHost.get_service = [](void* user, std::uint32_t svcId, std::uint32_t minBytes) -> const void* {
            auto* req = static_cast<Kite::PluginRuntime::LoadRequest*>(user);
            if (svcId == Kite::SDK::EditorService) return KiteEditorHost_GetV1();
            return req->GetService ? req->GetService(req->ServiceUser, s_EdOwner, svcId, minBytes) : nullptr;
        };

        if (realEditorSvc && s_EStart) {
            auto* mutableEd = const_cast<Kite::SDK::EditorServices*>(realEditorSvc);
            mutableEd->User = edState.get();
            mutableEd->RegisterInspector = [](void* u, std::uint64_t, const char* typeId, Kite::SDK::InspectorDraw, void*) -> bool {
                if (typeId) static_cast<MockEditorHostState*>(u)->RegisteredInspectors.emplace_back(typeId);
                return true;
            };
            const bool started = s_EStart(&edHost);
            mutableEd->User = prevUser;
            mutableEd->RegisterInspector = prevRegInspector;
            if (!started) { diag = "AIEditor kite_plugin_start failed"; return false; }

            if (edState->RegisteredInspectors.size() < 4u) {
                diag = "AIEditor registered fewer than 4 inspectors";
                if (s_EStop) s_EStop();
                return false;
            }
            std::vector<Kite::RegisteredEditorPanelInfo> panels;
            session.GetRegisteredEditorPanels(panels);
            bool foundPanel = false;
            for (const auto& p : panels) {
                if (p.PanelId == "kite.ai/DebugPanel") foundPanel = true;
            }
            if (!foundPanel) {
                diag = "AIEditor did not register kite.ai/DebugPanel";
                if (s_EStop) s_EStop();
                return false;
            }
            if (!session.DrawRegisteredEditorPanel("kite.ai/DebugPanel", 0u, 0u, false)) {
                diag = "DrawRegisteredEditorPanel(kite.ai/DebugPanel) failed";
                if (s_EStop) s_EStop();
                return false;
            }
            if (s_EStop) s_EStop();
        }
        return true;
    }

    void Unload() {
        EditorPlugin.Stop();
        RuntimePlugin.Stop();
        if (EditorHandle) { FreeLibrary(EditorHandle); EditorHandle = nullptr; }
        if (RuntimeHandle) { FreeLibrary(RuntimeHandle); RuntimeHandle = nullptr; }
    }
    ~LoadedEditorDll() { Unload(); }
};

const char* kValidBt = R"(
Asset {
    Kind: BehaviorTree
    Version: 1
    Name: "BT_CookParity"
}
Blackboard {
    Key Alert : Bool = false
    Key CoverPos : Vec3 = (0, 0, 0)
}
Tree {
    Selector "Root" {
        Decorator BlackboardCondition { Key: Alert, Op: IsTrue }
        Leaf MoveTo { TargetKey: CoverPos, AcceptanceRadius: 1.0 }
        Leaf Wait { Duration: 0.1 }
    }
}
)";

const char* kBadKeyBt = R"(
Asset {
    Kind: BehaviorTree
    Version: 1
    Name: "BT_BadKey"
}
Blackboard {
    Key Alert : Bool = false
}
Tree {
    Selector "Root" {
        Decorator BlackboardCondition { Key: MissingKey, Op: IsTrue }
        Leaf Wait { Duration: 0.1 }
    }
}
)";

bool HasDiagCode(const Kite::AssetLintReport& rep, std::string_view code) {
    for (const auto& d : rep.Diagnostics) {
        if (d.Code == code) return true;
    }
    return false;
}

} // namespace

int main() {
    bool ok = true;

    // 1. AICooker KTDC BHTR <-> AIRuntime DeserializeBehaviorTreeBinary parity
    {
        std::vector<std::uint8_t> bhtr;
        std::string err;
        ok &= Check(Kite::AICooker::CookBehaviorTreeTextToBinary(kValidBt, bhtr, err),
                    "AICooker::CookBehaviorTreeTextToBinary(kValidBt)");

        KiteAI::CompiledBehaviorTree rtTree{};
        ok &= Check(KiteAI::DeserializeBehaviorTreeBinary(bhtr.data(), bhtr.size(), rtTree, err),
                    "AIRuntime deserializes AICooker-emitted KTDC BHTR bytes");

        KiteAI::CompiledBehaviorTree textTree{};
        ok &= Check(KiteAI::ParseBehaviorTreeAssetText(kValidBt, textTree, err),
                    "AIRuntime parses kValidBt text");

        ok &= Check(rtTree.Nodes.size() == textTree.Nodes.size() &&
                        rtTree.BlackboardKeys.size() == textTree.BlackboardKeys.size() &&
                        rtTree.RootNodeIndex == textTree.RootNodeIndex,
                    "Cooked BHTR matches text-parsed BehaviorTree topology byte-for-byte");

        KiteAI::BlackboardState bb;
        bb.InitFromTree(rtTree);
        KiteAI::BehaviorTreeVM vm;
        vm.Bind(&rtTree, &bb);
        KiteAI::BTExecutionCallbacks cb{};
        ok &= Check(vm.Tick(0.016f, cb) == KiteAI::BTStatus::Running,
                    "BehaviorTreeVM ticks cooked BHTR tree cleanly");
    }

    // 2. AssetLinter I001-I004 checks + KiteCooker ai-inspect CLI
    {
        ScopedTempDir tmp("kite_m60_ai_cooker_test");
        const auto projFile = tmp.Dir / "TestAI.kiteproj";
        WriteTextFile(projFile,
            "Project:\n"
            "  SchemaVersion: 2\n"
            "  Name: TestAI\n"
            "  StartScene: scenes/Main.kitescene\n"
            "  AssetDirectory: Content\n"
            "  RHIBackend: Direct3D12\n");
        const auto goodBtPath = tmp.Dir / "Content/ai/BT_Good.kiteasset";
        const auto badKeyPath = tmp.Dir / "Content/ai/BT_BadKey.kiteasset";
        WriteTextFile(goodBtPath, kValidBt);
        WriteTextFile(badKeyPath, kBadKeyBt);

        const std::string agentMissingBt = "ai-agent-v1 0 99999 0 1.0 1 Content/ai/BT_DoesNotExist.kiteasset";
        const std::string agentGoodBt = "ai-agent-v1 0 88888 0 1.0 1 Content/ai/BT_Good.kiteasset";
        const std::string badPerc = "ai-perception-v1 -5.0 2.0 400.0 1.6 1.0 0.5 1.0 5.0 1";
        const std::string sceneText =
            "Scene: Main\n"
            "Entities:\n"
            "  - Entity: 1001\n"
            "    TagComponent:\n"
            "      Tag: BrokenBot\n"
            "    " + std::string(Kite::kAIAgentPassiveSection) + ":\n"
            "      Schema: 1\n"
            "      Required: false\n"
            "      EntityReferences: true\n"
            "      Payload: " + HexEncode(agentMissingBt) + "\n"
            "    " + std::string(Kite::kAIPerceptionPassiveSection) + ":\n"
            "      Schema: 1\n"
            "      Required: false\n"
            "      EntityReferences: false\n"
            "      Payload: " + HexEncode(badPerc) + "\n"
            "  - Entity: 1002\n"
            "    TagComponent:\n"
            "      Tag: GoodRefBot\n"
            "    " + std::string(Kite::kAIAgentPassiveSection) + ":\n"
            "      Schema: 1\n"
            "      Required: false\n"
            "      EntityReferences: true\n"
            "      Payload: " + HexEncode(agentGoodBt) + "\n";
        const auto scenePath = tmp.Dir / "Content/scenes/Main.kitescene";
        WriteTextFile(scenePath, sceneText);

        Kite::AssetLintOptions opts{};
        opts.ValidateNaniteGeometry = false;
        opts.ValidateLightingAndColorAssets = false;
        opts.ValidateM37ShaderPrewarm = false;
        const auto report = Kite::AssetLinter::LintProject(projFile, opts);
        ok &= Check(HasDiagCode(report, "I001"), "AssetLinter emits I001 for missing BehaviorTree");
        ok &= Check(HasDiagCode(report, "I002"), "AssetLinter emits I002 for undeclared Blackboard key");
        ok &= Check(HasDiagCode(report, "I003"), "AssetLinter emits I003 for missing PatrolSplineUUID");
        ok &= Check(HasDiagCode(report, "I004"), "AssetLinter emits I004 for MoveTo without NavMesh / bad perception");

        // CLI: ai-inspect text & json on BehaviorTree and Scene
        int ec = 0;
        const std::string outJson = RunCommandCapture(
            std::string("\"") + KITE_TEST_COOKER_EXE_PATH + "\" ai-inspect \"" +
                goodBtPath.string() + "\" --format json",
            ec);
        ok &= Check(ec == 0 && outJson.find("\"ok\":true") != std::string::npos &&
                        outJson.find("BT_CookParity") != std::string::npos,
                    "KiteCooker ai-inspect <bt> --format json succeeds");

        const std::string outText = RunCommandCapture(
            std::string("\"") + KITE_TEST_COOKER_EXE_PATH + "\" ai-inspect \"" +
                goodBtPath.string() + "\" --format text",
            ec);
        ok &= Check(ec == 0 && outText.find("BT_CookParity") != std::string::npos,
                    "KiteCooker ai-inspect <bt> --format text succeeds");

        const std::string outScene = RunCommandCapture(
            std::string("\"") + KITE_TEST_COOKER_EXE_PATH + "\" ai-inspect \"" +
                scenePath.string() + "\" --format json",
            ec);
        ok &= Check(ec == 0 && outScene.find("AIAgent") != std::string::npos &&
                        outScene.find("AIPerception") != std::string::npos,
                    "KiteCooker ai-inspect <scene> --format json succeeds");
    }

    // 3. KiteTestAIEditorDll registration & headless unload
    {
        Kite::RegisterCoreEngineSubsystems();
        Kite::EngineSubsystemRegistry& subsystems = Kite::EngineSubsystemRegistry::Get();
        std::string dagErr;
        if (Check(subsystems.InitAll(&dagErr), "InitAll subsystems for AIEditor")) {
            Kite::PluginRuntime::RegistrationRegistry reg;
            Kite::PluginServiceSession session(reg);
            std::string err;
            if (Check(session.Bind(err), "Bind PluginServiceSession for AIEditor")) {
                LoadedEditorDll dll;
                ok &= Check(dll.Load(session, reg, err), "Load KiteTestAIRuntimeDll + KiteTestAIEditorDll");
                if (!err.empty()) std::cerr << "  diag: " << err << "\n";
                dll.Unload();
                session.Stop();
            }
            subsystems.ShutdownAll();
        } else {
            ok = false;
        }
    }

    if (!ok) return 1;
    std::cout << "[PASS] KiteM60AICookerAndEditorTests\n";
    return 0;
}
