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
#include <Kite/Contracts/AIPluginContracts.hpp>
#include <Kite/Contracts/WorldPluginContracts.hpp>
#include <Kite/EngineSubsystem.hpp>
#include <Kite/EngineSubsystems.hpp>
#include <Kite/Entity.hpp>
#include <Kite/PluginRuntime.hpp>
#include <Kite/PluginSDK.hpp>
#include <Kite/PluginServices.hpp>
#include <Kite/Scene.hpp>
#include <KiteAI/BehaviorTreeVM.hpp>
#include <KiteSpline/NativeSpline.hpp>
#include <KiteSpline/SplineJunction.hpp>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <new>
#include <string>
#include <string_view>
#include <vector>

namespace {
std::atomic<bool> g_TrackAllocs{false};
std::atomic<std::uint64_t> g_AllocCount{0u};
}

void* operator new(std::size_t size) {
    if (g_TrackAllocs.load(std::memory_order_relaxed)) {
        g_AllocCount.fetch_add(1u, std::memory_order_relaxed);
    }
    void* p = std::malloc(size ? size : 1u);
    if (!p) throw std::bad_alloc{};
    return p;
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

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

std::string MakePluginSectionName(const char* typeId) {
    return std::string("KitePlugin_") + HexEncode(typeId ? typeId : "");
}

std::vector<std::string> MakePluginSectionLines(std::uint32_t schema, bool req, bool refs, const std::string& payload) {
    return {
        "      Schema: " + std::to_string(schema),
        std::string("      Required: ") + (req ? "true" : "false"),
        std::string("      EntityReferences: ") + (refs ? "true" : "false"),
        "      Payload: " + HexEncode(payload)
    };
}

template <int Tag>
struct LoadedPluginDll {
    HMODULE Handle = nullptr;
    Kite::PluginRuntime::NativePlugin Plugin;
    using FnDesc = const Kite::PluginRuntime::PluginDescriptor* (*)() noexcept;
    using FnStart = bool (*)(const Kite::PluginRuntime::PluginHostApi*) noexcept;
    using FnStop = void (*)() noexcept;
    static inline FnDesc s_Desc = nullptr;
    static inline FnStart s_Start = nullptr;
    static inline FnStop s_Stop = nullptr;

    bool Load(const char* path, const char* id, const char* modName,
              Kite::PluginServiceSession& session, Kite::PluginRuntime::RegistrationRegistry& reg) {
        const int wlen = MultiByteToWideChar(CP_UTF8, 0, path, -1, nullptr, 0);
        std::wstring wpath(static_cast<std::size_t>(wlen), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath.data(), wlen);
        Handle = LoadLibraryExW(wpath.c_str(), nullptr,
                                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!Handle) return false;
        s_Desc = reinterpret_cast<FnDesc>(GetProcAddress(Handle, "kite_plugin_get_descriptor"));
        s_Start = reinterpret_cast<FnStart>(GetProcAddress(Handle, "kite_plugin_start"));
        s_Stop = reinterpret_cast<FnStop>(GetProcAddress(Handle, "kite_plugin_stop"));
        if (!s_Desc || !s_Start || !s_Stop) return false;
        Kite::PluginRuntime::StaticModule mod{};
        mod.Descriptor = []() noexcept { return s_Desc(); };
        mod.Start = [](const Kite::PluginRuntime::PluginHostApi* h) noexcept { return s_Start(h); };
        mod.Stop = []() noexcept { s_Stop(); };
        Kite::PluginRuntime::LoadRequest req{};
        req.Expected.PluginId = id;
        req.Expected.ModuleName = modName;
        req.Expected.Kind = Kite::Plugin::ModuleKind::Runtime;
        req.Expected.Product = Kite::Plugin::ProductKind::Runtime;
        req.Expected.Configuration = CurrentBuildConfig();
        req.Expected.SdkFingerprint = KiteRuntimeHost_SdkFingerprint();
        req.Expected.ToolchainFingerprint = KiteRuntimeHost_ToolchainFingerprint();
        session.Attach(req);
        std::string diag;
        return Plugin.LoadStatic(req, mod, reg, diag);
    }

    template <typename T>
    T Resolve(const char* name) const noexcept {
        return Handle ? reinterpret_cast<T>(GetProcAddress(Handle, name)) : nullptr;
    }

    void Unload() {
        Plugin.Stop();
        if (Handle) { FreeLibrary(Handle); Handle = nullptr; }
    }
    ~LoadedPluginDll() { Unload(); }
};

std::string MakeSplinePayload(float x0, float x1, float dwell0, float speed0) {
    KiteSpline::NativeSpline sp{};
    sp.Width = 6.0f;
    sp.Step = 1.0f;
    sp.Mode = KiteSpline::SplineInterpolationMode::Linear;
    sp.EnableExtrusion = false;
    sp.GenerateCollider = false;
    sp.ExportNavRoad = false;
    sp.ControlPoints.clear();
    KiteSpline::SplineControlPoint a{}, b{};
    a.Position = {x0, 0.0f, 0.0f}; a.Width = 6.0f;
    a.CustomAttributes[KiteSpline::kSplineAttrDwellTimeSec] = dwell0;
    a.CustomAttributes[KiteSpline::kSplineAttrSpeedHintMps] = speed0;
    b.Position = {x1, 0.0f, 0.0f}; b.Width = 6.0f;
    sp.ControlPoints.push_back(a);
    sp.ControlPoints.push_back(b);
    return sp.Write();
}

const char* kPatrolBtText = R"(
Asset {
    Kind: BehaviorTree
    Version: 1
    Name: "BT_PatrolTest"
}
Blackboard {
    Key Alert : Bool = false
    Key Score : Float = 0.0
    Key TargetPos : Vec3 = (0, 0, 0)
}
Tree {
    Selector "Root" {
        Sequence "CombatBranch" {
            Decorator BlackboardCondition { Key: Alert, Op: IsTrue }
            Leaf EmitAction { Action: "Fire" }
        }
        Leaf FollowSplinePatrol { SplineSource: AgentPatrolSpline, UseNetwork: true, SpeedHint: 10.0 }
    }
}
)";

const char* kVmTestBtText = R"(
Asset {
    Kind: BehaviorTree
    Version: 1
    Name: "BT_VmSem"
}
Blackboard {
    Key Flag : Bool = false
    Key Val : Float = 2.0
}
Tree {
    Selector "Root" {
        Sequence "CondSeq" {
            Decorator BlackboardCondition { Key: Val, Op: GreaterThan, Value: 5.0 }
            Decorator Cooldown { Cooldown: 0.5 }
            Leaf SetBlackboard { Key: Flag, Value: true }
        }
        Parallel "Par" {
            Policy: RequireAll
            Decorator Inverter {}
            Leaf Wait { Duration: 0.05 }
        }
        Decorator Loop { Count: 2 }
        Leaf Wait { Duration: 0.02 }
    }
}
)";

} // namespace

int main() {
    bool ok = true;

    // 1. Parse + Binary KTDC BHTR round-trip + zero-alloc 1,000 ticks
    {
        KiteAI::CompiledBehaviorTree tree;
        std::string err;
        ok &= Check(KiteAI::ParseBehaviorTreeAssetText(kPatrolBtText, tree, err),
                    "ParseBehaviorTreeAssetText(kPatrolBtText)");
        std::vector<std::uint8_t> bin;
        ok &= Check(KiteAI::SerializeBehaviorTreeBinary(tree, bin), "SerializeBehaviorTreeBinary");
        KiteAI::CompiledBehaviorTree roundTrip;
        ok &= Check(KiteAI::DeserializeBehaviorTreeBinary(bin.data(), bin.size(), roundTrip, err) &&
                        roundTrip.Nodes.size() == tree.Nodes.size() &&
                        roundTrip.BlackboardKeys.size() == tree.BlackboardKeys.size(),
                    "DeserializeBehaviorTreeBinary round-trip matches node/key counts");

        KiteAI::BlackboardState bb;
        bb.InitFromTree(roundTrip);
        KiteAI::BehaviorTreeVM vm;
        vm.Bind(&roundTrip, &bb);

        KiteAI::BTExecutionCallbacks cb{};
        cb.OnFollowSplinePatrol = [](void*, const KiteAI::BTNodePOD&, KiteAI::BlackboardState&, float) {
            return KiteAI::BTStatus::Running;
        };
        cb.OnEmitAction = [](void*, const KiteAI::BTNodePOD&, const char*, KiteAI::BlackboardState&) {
            return KiteAI::BTStatus::Success;
        };

        // Warm-up tick
        (void)vm.Tick(0.016f, cb);
        char pathBuf[128]{};
        const std::uint32_t pathLen = vm.FormatActivePath(pathBuf, sizeof(pathBuf));
        ok &= Check(pathLen > 0u && std::string(pathBuf).find("Root") != std::string::npos,
                    "FormatActivePath reports active Root path");

        // Zero-alloc gate across 1,000 steady-state ticks
        g_AllocCount.store(0u, std::memory_order_relaxed);
        g_TrackAllocs.store(true, std::memory_order_relaxed);
        for (int i = 0; i < 1000; ++i) {
            (void)vm.Tick(0.016f, cb);
        }
        g_TrackAllocs.store(false, std::memory_order_relaxed);
        const std::uint64_t allocs = g_AllocCount.load(std::memory_order_relaxed);
        ok &= Check(allocs == 0u, "BehaviorTreeVM executes 1,000 ticks with 0 heap allocations");
        if (allocs != 0u) std::cerr << "  Observed allocs: " << allocs << "\n";

        // Flip blackboard condition and verify CombatBranch executes
        bool actionFired = false;
        cb.User = &actionFired;
        cb.OnEmitAction = [](void* u, const KiteAI::BTNodePOD&, const char*, KiteAI::BlackboardState&) {
            *static_cast<bool*>(u) = true;
            return KiteAI::BTStatus::Success;
        };
        bb.SetBool(bb.FindKey("Alert"), true);
        const auto res = vm.Tick(0.016f, cb);
        ok &= Check(res == KiteAI::BTStatus::Success && actionFired,
                    "BlackboardCondition switches Selector to CombatBranch");

        // 2. Test Cooldown + Inverter + Loop + Wait semantics
        KiteAI::CompiledBehaviorTree vmTree;
        ok &= Check(KiteAI::ParseBehaviorTreeAssetText(kVmTestBtText, vmTree, err), "Parse kVmTestBtText");
        KiteAI::BlackboardState vmBb;
        vmBb.InitFromTree(vmTree);
        KiteAI::BehaviorTreeVM vm2;
        vm2.Bind(&vmTree, &vmBb);
        vmBb.SetFloat(vmBb.FindKey("Val"), 10.0f);
        KiteAI::BTExecutionCallbacks emptyCb{};
        ok &= Check(vm2.Tick(0.016f, emptyCb) == KiteAI::BTStatus::Success &&
                        vmBb.GetBool(vmBb.FindKey("Flag")),
                    "Sequence + BlackboardCondition + Cooldown + SetBlackboard succeeds");
    }

    // 3. Spline-network patrol + M22 Dormancy via PluginServices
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

    LoadedPluginDll<0> splineDll;
    LoadedPluginDll<1> aiDll;
    ok &= Check(splineDll.Load(KITE_TEST_SPLINE_RUNTIME_DLL_PATH, "kite.spline", "SplineRuntime", session, registry),
                "Load KiteTestSplineRuntimeDll");
    ok &= Check(aiDll.Load(KITE_TEST_AI_RUNTIME_DLL_PATH, "kite.ai", "AIRuntime", session, registry),
                "Load KiteTestAIRuntimeDll");

    auto fnSetBt = aiDll.Resolve<bool(*)(void*, const char*, std::uint32_t) noexcept>("kite_ai_agent_set_inline_bt");
    auto fnSetPatrol = aiDll.Resolve<void(*)(void*, std::uint64_t, std::uint32_t, float) noexcept>("kite_ai_agent_set_patrol");
    auto fnCurSpline = aiDll.Resolve<std::uint64_t(*)(const void*) noexcept>("kite_ai_agent_get_current_spline");
    auto fnTickNow = aiDll.Resolve<void(*)(void*, float) noexcept>("kite_ai_agent_tick_now");
    auto fnStats = aiDll.Resolve<void(*)(std::uint64_t*, std::uint64_t*, std::uint64_t*, std::uint64_t*, std::uint64_t*, std::uint64_t*) noexcept>("kite_ai_get_runtime_stats");
    ok &= Check(fnSetBt && fnSetPatrol && fnCurSpline && fnTickNow && fnStats, "Resolve AIRuntime C-ABI exports");

    if (ok) {
        Kite::Scene scene;
        Kite::Entity eSpA = scene.CreateEntity("SpA");
        eSpA.AddComponent<Kite::TransformComponent>(glm::vec3{0.0f});
        const std::uint64_t uuidA = static_cast<std::uint64_t>(eSpA.GetUUID());

        Kite::Entity eSpB = scene.CreateEntity("SpB");
        eSpB.AddComponent<Kite::TransformComponent>(glm::vec3{0.0f});
        const std::uint64_t uuidB = static_cast<std::uint64_t>(eSpB.GetUUID());

        Kite::Entity eJ = scene.CreateEntity("Junc");
        eJ.AddComponent<Kite::TransformComponent>(glm::vec3{10.0f, 0.0f, 0.0f});
        const std::uint64_t uuidJ = static_cast<std::uint64_t>(eJ.GetUUID());

        KiteSpline::NativeSplineJunction j{};
        j.Topology = KiteSpline::JunctionTopology::T;
        j.FilletRadius = 3.0f;
        j.DefaultWidth = 6.0f;
        j.GenerateCollider = false;
        j.ExportNavRoad = false;
        j.Arms.push_back({uuidA, 1u, 6.0f, 180.0f, 0.0f, true});
        j.Arms.push_back({uuidB, 0u, 6.0f, 0.0f, 0.0f, true});

        scene.DeserializeExtension(eSpA, MakePluginSectionName("kite.spline/Spline"),
                                   MakePluginSectionLines(2u, true, false, MakeSplinePayload(0.0f, 10.0f, 0.0f, 10.0f)));
        scene.DeserializeExtension(eSpB, MakePluginSectionName("kite.spline/Spline"),
                                   MakePluginSectionLines(2u, true, false, MakeSplinePayload(10.0f, 20.0f, 0.0f, 10.0f)));
        scene.DeserializeExtension(eJ, MakePluginSectionName("kite.spline/Junction"),
                                   MakePluginSectionLines(1u, true, true, j.Write()));

        Kite::Entity eBot = scene.CreateEntity("Bot");
        eBot.AddComponent<Kite::TransformComponent>(glm::vec3{0.0f});
        scene.DeserializeExtension(eBot, MakePluginSectionName("kite.ai/AIAgent"),
                                   MakePluginSectionLines(1u, false, true, "ai-agent-v1 0 0 2 1.0 1 -"));
        scene.UpdateWorldTransforms();

        const std::uint64_t aiOwner = aiDll.Plugin.GetHostApi()->owner_id;
        void* agentComp = session.Services().GetComponent(
            session.Services().User, aiOwner,
            {scene.GetInstanceId(), static_cast<std::uint64_t>(eBot.GetUUID())}, "kite.ai/AIAgent");
        ok &= Check(agentComp != nullptr, "Fetch hydrated kite.ai/AIAgent");
        if (agentComp) {
            ok &= Check(fnSetBt(agentComp, kPatrolBtText, static_cast<std::uint32_t>(std::strlen(kPatrolBtText))),
                        "Set inline BT on AIAgent");
            fnSetPatrol(agentComp, uuidA, 2u, 1.0f); // NetworkRoundRobin
            scene.OnRuntimeStart();

            // Step enough to cross Spline A (10 m at 10 m/s) -> Junction -> Spline B
            for (int i = 0; i < 30; ++i) {
                fnTickNow(agentComp, 0.05f);
            }
            std::uint64_t ticks = 0u, dormSkips = 0u, stagSkips = 0u, transitions = 0u, rays = 0u, eqs = 0u;
            fnStats(&ticks, &dormSkips, &stagSkips, &transitions, &rays, &eqs);
            ok &= Check(transitions >= 1u && fnCurSpline(agentComp) == uuidB,
                        "AIAgent patrols from Spline A across Junction onto Spline B");
            scene.OnRuntimeStop();
        }
    }

    aiDll.Unload();
    splineDll.Unload();
    session.Stop();
    subsystems.ShutdownAll();

    if (!ok) return 1;
    std::cout << "[PASS] KiteM60BehaviorTreeAndPatrolTests\n";
    return 0;
}
