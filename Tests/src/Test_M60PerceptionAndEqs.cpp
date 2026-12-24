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
#include <Kite/PhysicsComponents.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/Contracts/AIPluginContracts.hpp>
#include <Kite/EngineSubsystem.hpp>
#include <Kite/EngineSubsystems.hpp>
#include <Kite/Entity.hpp>
#include <Kite/PluginRuntime.hpp>
#include <Kite/PluginSDK.hpp>
#include <Kite/PluginServices.hpp>
#include <Kite/Scene.hpp>
#include <Kite/ScriptableEntity.hpp>
#include <Kite/WorldQueryRegistry.hpp>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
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

struct LoadedAIDll {
    HMODULE Handle = nullptr;
    Kite::PluginRuntime::NativePlugin Plugin;
    using FnDesc = const Kite::PluginRuntime::PluginDescriptor* (*)() noexcept;
    using FnStart = bool (*)(const Kite::PluginRuntime::PluginHostApi*) noexcept;
    using FnStop = void (*)() noexcept;
    static inline FnDesc s_Desc = nullptr;
    static inline FnStart s_Start = nullptr;
    static inline FnStop s_Stop = nullptr;

    bool Load(const char* path, Kite::PluginServiceSession& session, Kite::PluginRuntime::RegistrationRegistry& reg) {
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
        req.Expected.PluginId = "kite.ai";
        req.Expected.ModuleName = "AIRuntime";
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
    ~LoadedAIDll() { Unload(); }
};

struct EventCounts {
    std::uint32_t Spotted = 0u;
    std::uint32_t Lost = 0u;
    std::uint32_t Actions = 0u;
    std::string LastAction;
};

void OnBusEvent(void* user, std::uint64_t, const char* topic, const void* payload, std::uint32_t bytes) noexcept {
    auto* counts = static_cast<EventCounts*>(user);
    if (!counts || !topic) return;
    const std::string_view t(topic);
    if (t == Kite::SDK::Contracts::kAITargetSpottedTopic) {
        ++counts->Spotted;
    } else if (t == Kite::SDK::Contracts::kAITargetLostTopic) {
        ++counts->Lost;
    } else if (t == Kite::SDK::Contracts::kAIActionTriggeredTopic &&
               payload && bytes >= sizeof(Kite::SDK::Contracts::AIActionEventV1)) {
        const auto* ev = static_cast<const Kite::SDK::Contracts::AIActionEventV1*>(payload);
        ++counts->Actions;
        counts->LastAction = ev->ActionName;
    }
}

const char* kCombatBtText = R"(
Asset {
    Kind: BehaviorTree
    Version: 1
    Name: "BT_PerceptionEqsTest"
}
Blackboard {
    Key TargetEntity : Entity = 0
    Key HasLOS : Bool = false
    Key AlertLevel : Float = 0.0
    Key LastKnownPos : Vec3 = (0, 0, 0)
    Key CoverPos : Vec3 = (0, 0, 0)
    Key TestFlag : Bool = false
    Key TestScalar : Float = 0.0
}
Tree {
    Selector "Root" {
        Service UpdatePerception { Interval: 0.01 }
        Sequence "AlertSeq" {
            Decorator BlackboardCondition { Key: HasLOS, Op: IsTrue }
            Service RunEQS { Interval: 0.01, OutKey: CoverPos }
            Leaf EmitAction { Action: "TakeCover" }
        }
        Leaf Wait { Duration: 0.1 }
    }
}
)";

const char* kEqsOnlyBtText = R"(
Asset {
    Kind: BehaviorTree
    Version: 1
    Name: "BT_EqsOnly"
}
Blackboard {
    Key TargetEntity : Entity = 0
    Key HasLOS : Bool = false
    Key AlertLevel : Float = 0.0
    Key LastKnownPos : Vec3 = (0, 0, 0)
    Key CoverPos : Vec3 = (0, 0, 0)
}
Tree {
    Selector "Root" {
        Service RunEQS { Interval: 0.01, OutKey: CoverPos }
        Leaf Wait { Duration: 0.1 }
    }
}
)";

const char* kBenchBtText = R"(
Asset {
    Kind: BehaviorTree
    Version: 1
    Name: "BT_Bench"
}
Blackboard {
    Key TargetEntity : Entity = 0
    Key HasLOS : Bool = false
    Key AlertLevel : Float = 0.0
    Key LastKnownPos : Vec3 = (0, 0, 0)
    Key CoverPos : Vec3 = (0, 0, 0)
}
Tree {
    Selector "Root" {
        Leaf Wait { Duration: 0.5 }
    }
}
)";

class TestBridgeScript final : public Kite::ScriptableEntity {
public:
    void Probe(uint64_t agentId, uint64_t victimId, const glm::vec3& pos) {
        NoiseOk = ReportAINoiseStimulus(pos, 18.0f, 1.0f, victimId);
        DamageOk = ReportAIDamageStimulus(victimId, agentId, 25.0f, pos);
        SetFloatOk = SetAIBlackboardFloat("TestScalar", 42.5f);
        SetBoolOk = SetAIBlackboardBool("TestFlag", true);
        ReadFloat = GetAIBlackboardFloat("TestScalar", -1.0f);
        ReadBool = GetAIBlackboardBool("TestFlag", false);
    }
    bool NoiseOk = false;
    bool DamageOk = false;
    bool SetFloatOk = false;
    bool SetBoolOk = false;
    float ReadFloat = 0.0f;
    bool ReadBool = false;
};

} // namespace

int main() {
    bool ok = true;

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

    LoadedAIDll aiDll;
    ok &= Check(aiDll.Load(KITE_TEST_AI_RUNTIME_DLL_PATH, session, registry), "Load KiteTestAIRuntimeDll");

    auto fnSetBt = aiDll.Resolve<bool(*)(void*, const char*, std::uint32_t) noexcept>("kite_ai_agent_set_inline_bt");
    auto fnTickNow = aiDll.Resolve<void(*)(void*, float) noexcept>("kite_ai_agent_tick_now");
    auto fnGetBbCount = aiDll.Resolve<std::uint32_t(*)(const void*) noexcept>("kite_ai_agent_get_bb_count");
    auto fnGetBbEntry = aiDll.Resolve<bool(*)(const void*, std::uint32_t, char*, std::uint32_t, std::uint32_t*, float*, bool*, std::uint64_t*) noexcept>("kite_ai_agent_get_bb_entry");
    auto fnStats = aiDll.Resolve<void(*)(std::uint64_t*, std::uint64_t*, std::uint64_t*, std::uint64_t*, std::uint64_t*, std::uint64_t*) noexcept>("kite_ai_get_runtime_stats");
    ok &= Check(fnSetBt && fnTickNow && fnGetBbCount && fnGetBbEntry && fnStats, "Resolve AIRuntime C-ABI exports");

    if (ok) {
        const std::uint64_t aiOwner = aiDll.Plugin.GetHostApi()->owner_id;
        const auto* bus = static_cast<const Kite::SDK::PluginBusService*>(
            session.Services().User ? nullptr : nullptr);
        (void)bus;
        const auto* busApi = static_cast<const Kite::SDK::PluginBusService*>(
            aiDll.Plugin.GetHostApi()->get_service(
                aiDll.Plugin.GetHostApi()->user_data,
                Kite::SDK::PluginBusServiceId,
                sizeof(Kite::SDK::PluginBusService)));
        ok &= Check(busApi != nullptr, "Acquire PluginBusService");

        EventCounts events{};
        std::uint64_t subSpotted = 0u, subLost = 0u, subAction = 0u;
        if (busApi && busApi->SubscribePluginEvent) {
            busApi->SubscribePluginEvent(busApi->User, aiOwner,
                Kite::SDK::Contracts::kAITargetSpottedTopic, &OnBusEvent, &events, &subSpotted);
            busApi->SubscribePluginEvent(busApi->User, aiOwner,
                Kite::SDK::Contracts::kAITargetLostTopic, &OnBusEvent, &events, &subLost);
            busApi->SubscribePluginEvent(busApi->User, aiOwner,
                Kite::SDK::Contracts::kAIActionTriggeredTopic, &OnBusEvent, &events, &subAction);
        }

        const auto* percIface = busApi && busApi->QueryPluginInterface
            ? static_cast<const Kite::SDK::Contracts::AIPerceptionInterfaceV1*>(
                  busApi->QueryPluginInterface(busApi->User, aiOwner,
                      Kite::SDK::Contracts::kAIPerceptionInterfaceV1,
                      sizeof(Kite::SDK::Contracts::AIPerceptionInterfaceV1)))
            : nullptr;
        const auto* agentIface = busApi && busApi->QueryPluginInterface
            ? static_cast<const Kite::SDK::Contracts::AIAgentInterfaceV1*>(
                  busApi->QueryPluginInterface(busApi->User, aiOwner,
                      Kite::SDK::Contracts::kAIAgentInterfaceV1,
                      sizeof(Kite::SDK::Contracts::AIAgentInterfaceV1)))
            : nullptr;
        ok &= Check(percIface != nullptr && agentIface != nullptr,
                    "Query kAIPerceptionInterfaceV1 and kAIAgentInterfaceV1");

        // --- Test 1: Sight Cone + Jolt Occlusion ---
        {
            Kite::Scene scene;
            Kite::Entity agent = scene.CreateEntity("Guard");
            agent.AddComponent<Kite::TransformComponent>(glm::vec3{0.0f, 0.0f, 0.0f});
            scene.DeserializeExtension(agent, MakePluginSectionName("kite.ai/AIAgent"),
                                       MakePluginSectionLines(1u, false, true, "ai-agent-v1 0 0 0 1.0 1 -"));
            scene.DeserializeExtension(agent, MakePluginSectionName("kite.ai/AIPerception"),
                                       MakePluginSectionLines(1u, false, false,
                                           "ai-perception-v1 25.0 8.0 110.0 1.6 3.0 0.5 1.2 1.0 1"));

            Kite::Entity target = scene.CreateEntity("Player");
            // Local forward is -Z, place target directly ahead at (0, 0, -10)
            target.AddComponent<Kite::TransformComponent>(glm::vec3{0.0f, 0.0f, -10.0f});
            scene.DeserializeExtension(target, MakePluginSectionName("kite.ai/AIStimulusSource"),
                                       MakePluginSectionLines(1u, false, false,
                                           "ai-stimulus-v1 0 1.0 12.0 1 1"));

            scene.UpdateWorldTransforms();
            void* agentComp = session.Services().GetComponent(
                session.Services().User, aiOwner,
                {scene.GetInstanceId(), static_cast<std::uint64_t>(agent.GetUUID())}, "kite.ai/AIAgent");
            ok &= Check(agentComp != nullptr && fnSetBt(agentComp, kCombatBtText, static_cast<std::uint32_t>(std::strlen(kCombatBtText))),
                        "Hydrate Guard agent BT");
            Kite::PhysicsSettings physSettings{};
            {
                Kite::PhysicsScene physScene(physSettings);
                scene.OnRuntimeStart(&physScene);
                if (agentComp && percIface) {
                    // Unobstructed ticks -> should spot target and trigger action
                    for (int i = 0; i < 6; ++i) fnTickNow(agentComp, 0.2f);
                    Kite::SDK::Contracts::AIThreatStateV1 th{};
                    ok &= Check(percIface->QueryThreatState(percIface->User, scene.GetInstanceId(),
                                                            static_cast<std::uint64_t>(agent.GetUUID()), &th) &&
                                    th.HasTarget != 0u && th.HasLineOfSight != 0u &&
                                    th.TargetEntityUUID == static_cast<std::uint64_t>(target.GetUUID()),
                                "Unobstructed Sight cone spots target with LOS");
                    ok &= Check(events.Spotted >= 1u && events.Actions >= 1u && events.LastAction == "TakeCover",
                                "Spotted and TakeCover action events published on PluginBus");
                }
                scene.OnRuntimeStop();
            }

            // Now add a static Jolt wall collider at z=-5 blocking LOS and re-start with a fresh PhysicsScene
            Kite::Entity wall = scene.CreateEntity("Wall");
            wall.AddComponent<Kite::TransformComponent>(glm::vec3{0.0f, 1.5f, -5.0f});
            wall.AddComponent<Kite::RigidBody3D>(Kite::PhysicsBodyHandle{}, Kite::BodyMotionType::Static);
            wall.AddComponent<Kite::CollisionShape3D>(Kite::CollisionShapeType::Box, glm::vec3{4.0f, 3.0f, 0.5f});
            scene.UpdateWorldTransforms();
            {
                Kite::PhysicsScene physScene2(physSettings);
                scene.OnRuntimeStart(&physScene2);
                physScene2.Step(Kite::Timestep(1.0f / 60.0f));
                if (agentComp && percIface) {
                    // Wait for threat memory decay while occluded
                    for (int i = 0; i < 10; ++i) fnTickNow(agentComp, 0.2f);
                    Kite::SDK::Contracts::AIThreatStateV1 occluded{};
                    ok &= Check(percIface->QueryThreatState(percIface->User, scene.GetInstanceId(),
                                                            static_cast<std::uint64_t>(agent.GetUUID()), &occluded) &&
                                    occluded.HasLineOfSight == 0u && occluded.HasTarget == 0u,
                                "Jolt wall collider blocks Sight LOS and target decays after memory expires");
                    ok &= Check(events.Lost >= 1u, "TargetLost event published after memory decay");
                }
                scene.OnRuntimeStop();
            }
        }

        // --- Test 2: Hearing + Damage Stimuli + ScriptableEntity AI Bridge ---
        {
            Kite::Scene scene;
            Kite::Entity agent = scene.CreateEntity("Listener");
            agent.AddComponent<Kite::TransformComponent>(glm::vec3{0.0f, 0.0f, 0.0f});
            scene.DeserializeExtension(agent, MakePluginSectionName("kite.ai/AIAgent"),
                                       MakePluginSectionLines(1u, false, true, "ai-agent-v1 0 0 0 1.0 1 -"));
            scene.DeserializeExtension(agent, MakePluginSectionName("kite.ai/AIPerception"),
                                       MakePluginSectionLines(1u, false, false,
                                           "ai-perception-v1 15.0 4.0 90.0 1.6 2.0 0.5 1.5 2.0 1"));

            Kite::Entity attacker = scene.CreateEntity("Attacker");
            attacker.AddComponent<Kite::TransformComponent>(glm::vec3{4.0f, 0.0f, 4.0f});
            scene.UpdateWorldTransforms();

            void* agentComp = session.Services().GetComponent(
                session.Services().User, aiOwner,
                {scene.GetInstanceId(), static_cast<std::uint64_t>(agent.GetUUID())}, "kite.ai/AIAgent");
            ok &= Check(agentComp != nullptr && fnSetBt(agentComp, kCombatBtText, static_cast<std::uint32_t>(std::strlen(kCombatBtText))),
                        "Hydrate Listener agent BT");
            scene.OnRuntimeStart();
            if (agentComp && percIface) {
                const float noisePos[3]{3.0f, 0.0f, 3.0f};
                ok &= Check(percIface->ReportNoiseStimulus(percIface->User, scene.GetInstanceId(),
                                                           static_cast<std::uint64_t>(attacker.GetUUID()),
                                                           noisePos, 10.0f, 0u),
                            "ReportNoiseStimulus alerts Listener within hearing range");
                Kite::SDK::Contracts::AIThreatStateV1 th{};
                ok &= Check(percIface->QueryThreatState(percIface->User, scene.GetInstanceId(),
                                                        static_cast<std::uint64_t>(agent.GetUUID()), &th) &&
                                th.Awareness > 0.25f && th.HasTarget != 0u,
                            "Noise stimulus raises awareness and sets target");

                // Exercise WorldQueryRegistry / ScriptableEntity AI Bridge
                const uint64_t sId = scene.GetInstanceId();
                const uint64_t aId = static_cast<uint64_t>(agent.GetUUID());
                const uint64_t atkId = static_cast<uint64_t>(attacker.GetUUID());
                ok &= Check(Kite::WorldQueryRegistry::ReportAINoiseStimulus(sId, atkId, {2.0f, 0.0f, 2.0f}, 12.0f, 1.0f),
                            "WorldQueryRegistry::ReportAINoiseStimulus bridges to AIRuntime");
                ok &= Check(Kite::WorldQueryRegistry::ReportAIDamageStimulus(sId, aId, atkId, 20.0f, {1.0f, 1.0f, 1.0f}),
                            "WorldQueryRegistry::ReportAIDamageStimulus bridges to AIRuntime");
                ok &= Check(Kite::WorldQueryRegistry::SetAIBlackboardFloat(sId, aId, "TestScalar", 77.25f),
                            "WorldQueryRegistry::SetAIBlackboardFloat bridges to AIRuntime");
                ok &= Check(Kite::WorldQueryRegistry::SetAIBlackboardBool(sId, aId, "TestFlag", true),
                            "WorldQueryRegistry::SetAIBlackboardBool bridges to AIRuntime");
                float fVal = 0.0f;
                bool bVal = false;
                ok &= Check(Kite::WorldQueryRegistry::GetAIBlackboardFloat(sId, aId, "TestScalar", fVal) &&
                                std::abs(fVal - 77.25f) < 1e-3f,
                            "WorldQueryRegistry::GetAIBlackboardFloat round-trips value");
                ok &= Check(Kite::WorldQueryRegistry::GetAIBlackboardBool(sId, aId, "TestFlag", bVal) && bVal,
                            "WorldQueryRegistry::GetAIBlackboardBool round-trips value");

                // Compile-time & method smoke check for ABI-v5-safe ScriptableEntity AI helpers
                TestBridgeScript scriptProbe;
                scriptProbe.Probe(atkId, aId, {2.0f, 0.0f, 2.0f});
                ok &= Check(!scriptProbe.NoiseOk, "Unbound ScriptableEntity safely returns false for AI bridge");
                ok &= Check(percIface->QueryThreatState(percIface->User, sId, aId, &th) && th.Awareness >= 0.99f,
                            "Damage stimulus via bridge maxes awareness to 1.0");
            }
            scene.OnRuntimeStop();
        }

        // --- Test 3: EQS-lite Cover Scoring picks occluded cover ---
        {
            Kite::Scene scene;
            Kite::Entity agent = scene.CreateEntity("TacticalBot");
            agent.AddComponent<Kite::TransformComponent>(glm::vec3{0.0f, 0.0f, 0.0f});
            scene.DeserializeExtension(agent, MakePluginSectionName("kite.ai/AIAgent"),
                                       MakePluginSectionLines(1u, false, true, "ai-agent-v1 0 0 0 1.0 1 -"));
            scene.DeserializeExtension(agent, MakePluginSectionName("kite.ai/AIPerception"),
                                       MakePluginSectionLines(1u, false, false,
                                           "ai-perception-v1 30.0 5.0 120.0 1.6 2.0 0.2 1.0 10.0 1"));
            scene.DeserializeExtension(agent, MakePluginSectionName("kite.ai/AIEnvironmentQuery"),
                                       MakePluginSectionLines(1u, false, false,
                                           "ai-eqs-v1 2 6.0 16 6.0 0.1 0.0 1.0 0.05 0.0"));

            // Threat sits at (0, 0, -12); wall sits at (0, 1.5, -3) blocking +Z side of wall from threat
            Kite::Entity threat = scene.CreateEntity("Threat");
            threat.AddComponent<Kite::TransformComponent>(glm::vec3{0.0f, 0.0f, -12.0f});
            Kite::Entity wall = scene.CreateEntity("CoverWall");
            wall.AddComponent<Kite::TransformComponent>(glm::vec3{0.0f, 1.5f, -3.0f});
            wall.AddComponent<Kite::RigidBody3D>(Kite::PhysicsBodyHandle{}, Kite::BodyMotionType::Static);
            wall.AddComponent<Kite::CollisionShape3D>(Kite::CollisionShapeType::Box, glm::vec3{2.5f, 3.0f, 0.6f});
            scene.UpdateWorldTransforms();

            void* agentComp = session.Services().GetComponent(
                session.Services().User, aiOwner,
                {scene.GetInstanceId(), static_cast<std::uint64_t>(agent.GetUUID())}, "kite.ai/AIAgent");
            ok &= Check(agentComp != nullptr && fnSetBt(agentComp, kEqsOnlyBtText, static_cast<std::uint32_t>(std::strlen(kEqsOnlyBtText))),
                        "Hydrate TacticalBot EQS BT");
            Kite::PhysicsSettings physSettings{};
            Kite::PhysicsScene physScene(physSettings);
            scene.OnRuntimeStart(&physScene);
            physScene.Step(Kite::Timestep(1.0f / 60.0f));
            if (agentComp && percIface && agentIface) {
                const float threatPos[3]{0.0f, 0.0f, -12.0f};
                percIface->ReportDamageStimulus(percIface->User, scene.GetInstanceId(),
                                                static_cast<std::uint64_t>(agent.GetUUID()),
                                                static_cast<std::uint64_t>(threat.GetUUID()),
                                                threatPos, 10.0f);
                fnTickNow(agentComp, 0.05f);
                float cover[3]{0.0f, 0.0f, 0.0f};
                const bool gotCover = agentIface->GetBlackboardVec3(
                    agentIface->User, scene.GetInstanceId(),
                    static_cast<std::uint64_t>(agent.GetUUID()), "CoverPos", cover);
                // Any candidate behind the wall (z > -3.0) is occluded from threat at z=-12
                ok &= Check(gotCover && cover[2] > -3.0f,
                            "EQS RunEQS selects wall-occluded CoverPos behind CoverWall");
                std::cout << "  [EQS] Selected CoverPos = (" << cover[0] << ", " << cover[1] << ", " << cover[2] << ")\n";
            }
            scene.OnRuntimeStop();
        }

        // --- Test 4: 100 Active & 500 Staggered CPU Benchmarks ---
        {
            auto runBench = [&](int count, bool staggerDormant, double budgetMs, const char* label) -> bool {
                Kite::Scene scene;
                std::vector<void*> comps;
                comps.reserve(static_cast<std::size_t>(count));
                for (int i = 0; i < count; ++i) {
                    Kite::Entity e = scene.CreateEntity("BenchBot");
                    const float x = static_cast<float>(i % 25) * 4.0f;
                    const float z = static_cast<float>(i / 25) * 4.0f;
                    e.AddComponent<Kite::TransformComponent>(glm::vec3{x, 0.0f, z});
                    scene.DeserializeExtension(e, MakePluginSectionName("kite.ai/AIAgent"),
                                               MakePluginSectionLines(1u, false, true, "ai-agent-v1 0 0 0 1.0 1 -"));
                    void* c = session.Services().GetComponent(
                        session.Services().User, aiOwner,
                        {scene.GetInstanceId(), static_cast<std::uint64_t>(e.GetUUID())}, "kite.ai/AIAgent");
                    if (c) {
                        fnSetBt(c, kBenchBtText, static_cast<std::uint32_t>(std::strlen(kBenchBtText)));
                        comps.push_back(c);
                    }
                }
                scene.UpdateWorldTransforms();
                scene.OnRuntimeStart();

                constexpr int kFrames = 60;
                const auto t0 = std::chrono::steady_clock::now();
                for (int f = 0; f < kFrames; ++f) {
                    for (int i = 0; i < static_cast<int>(comps.size()); ++i) {
                        // Simulate M22 staggering: 20% active every frame, 40% every 4 frames, 40% dormant
                        if (staggerDormant) {
                            const int bucket = i % 5;
                            if (bucket >= 3) continue; // dormant
                            if (bucket >= 1 && ((f + i) % 4) != 0) continue; // staggered
                        }
                        fnTickNow(comps[static_cast<std::size_t>(i)], 0.016f);
                    }
                }
                const auto t1 = std::chrono::steady_clock::now();
                scene.OnRuntimeStop();
                const double msPerFrame = std::chrono::duration<double, std::milli>(t1 - t0).count() / kFrames;
                std::cout << "  [BENCH] " << label << ": " << msPerFrame << " ms/frame (budget <= " << budgetMs << " ms)\n";
                return msPerFrame <= budgetMs;
            };

#ifdef NDEBUG
            const double b100 = 1.5;
            const double b500 = 2.5;
#else
            const double b100 = 25.0;
            const double b500 = 40.0;
#endif
            ok &= Check(runBench(100, false, b100, "100 active AI agents"), "100-agent CPU budget");
            ok &= Check(runBench(500, true, b500, "500 staggered/dormant AI agents"), "500-agent CPU budget");
        }

        if (busApi && busApi->UnsubscribePluginEvent) {
            busApi->UnsubscribePluginEvent(busApi->User, aiOwner, subSpotted);
            busApi->UnsubscribePluginEvent(busApi->User, aiOwner, subLost);
            busApi->UnsubscribePluginEvent(busApi->User, aiOwner, subAction);
        }
    }

    aiDll.Unload();
    session.Stop();
    subsystems.ShutdownAll();

    if (!ok) return 1;
    std::cout << "[PASS] KiteM60PerceptionAndEqsTests\n";
    return 0;
}
