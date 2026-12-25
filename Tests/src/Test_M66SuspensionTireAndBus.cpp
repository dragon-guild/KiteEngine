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

#include <Kite/Components.hpp>
#include <Kite/Contracts/WorldPluginContracts.hpp>
#include <Kite/Entity.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/PluginRuntime.hpp>
#include <Kite/PluginSDK.hpp>
#include <Kite/PluginServices.hpp>
#include <Kite/Scene.hpp>

#include "KiteVehicle/VehicleModularRuntime.hpp"
#include "KiteVehicle/VehiclePowertrainRuntime.hpp"
#include "KiteVehicle/VehiclePowertrainSolver.hpp"
#include "KiteVehicle/VehiclePowertrainTypes.hpp"
#include "KiteVehicle/VehicleWheelRuntime.hpp"
#include "KiteVehicle/VehicleWheelSolver.hpp"
#include "KiteVehicle/VehicleWheelTypes.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <new>
#include <string>
#include <vector>

namespace {

thread_local bool g_TrackAllocs = false;
std::atomic<std::size_t> g_AllocCount{ 0u };

} // namespace

void* operator new(std::size_t sz) {
    if (g_TrackAllocs) g_AllocCount.fetch_add(1u, std::memory_order_relaxed);
    void* p = std::malloc(sz ? sz : 1u);
    if (!p) throw std::bad_alloc();
    return p;
}

void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {

using namespace Kite;
using namespace KiteVehicle;

struct TestFail {
    std::string Message;
};

void Require(bool cond, const char* msg) {
    if (!cond) {
        throw TestFail{ msg ? msg : "Assertion failed" };
    }
}

bool Near(float a, float b, float eps = 1e-2f) {
    return std::fabs(a - b) <= eps;
}

const SDK::RuntimeServices* g_Runtime = nullptr;
const SDK::PhysicsService* g_Physics = nullptr;
const SDK::PluginBusService* g_Bus = nullptr;
std::uint64_t g_Owner = 0u;

struct MockWeatherState {
    float Wetness = 0.0f;
    float SnowCoverage = 0.0f;
} g_MockWeather;

bool MockQueryGlobalWeather(void* user, std::uint64_t, SDK::Contracts::WeatherStateSampleV1* outSample) {
    if (!outSample) return false;
    const auto* st = static_cast<const MockWeatherState*>(user);
    *outSample = {};
    outSample->StructSize = sizeof(*outSample);
    outSample->Version = SDK::Version;
    outSample->Wetness = st->Wetness;
    outSample->SnowCoverage = st->SnowCoverage;
    outSample->Valid = 1u;
    return true;
}

const PluginRuntime::PluginDescriptor* GetTestDesc() noexcept {
    static const PluginRuntime::PluginDescriptor d{
        sizeof(PluginRuntime::PluginDescriptor),
        PluginRuntime::kPluginAbiVersion,
        "kite.vehicle",
        "VehicleWheelTestRuntime",
        KITE_PLUGIN_BUILD_CONFIGURATION,
        KITE_PLUGIN_SDK_FINGERPRINT,
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT
    };
    return &d;
}

bool StartTestPlugin(const PluginRuntime::PluginHostApi* host) noexcept {
    if (!host) return false;
    g_Owner = host->owner_id;
    g_Runtime = static_cast<const SDK::RuntimeServices*>(
        host->get_service(host->user_data, SDK::RuntimeService, sizeof(SDK::RuntimeServices)));
    g_Physics = static_cast<const SDK::PhysicsService*>(
        host->get_service(host->user_data, SDK::PhysicsServiceId, sizeof(SDK::PhysicsService)));
    g_Bus = static_cast<const SDK::PluginBusService*>(
        host->get_service(host->user_data, SDK::PluginBusServiceId, sizeof(SDK::PluginBusService)));
    if (!g_Runtime || !g_Physics) return false;
    if (!RegisterModularVehicleComponents(g_Runtime, g_Physics, g_Owner)) return false;
    if (!RegisterPowertrainComponents(g_Runtime, g_Physics, g_Owner)) return false;
    return RegisterWheelAndBusComponents(g_Runtime, g_Physics, g_Bus, g_Owner);
}

void StopTestPlugin() noexcept {
    UnregisterWheelAndBusState();
    UnregisterPowertrainState();
    UnregisterModularVehicleState();
    g_Bus = nullptr;
    g_Physics = nullptr;
    g_Runtime = nullptr;
    g_Owner = 0u;
}

} // namespace

int main(int argc, char** argv) {
    int benchFrames = 120;
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::strcmp(argv[i], "--frames") == 0) {
            benchFrames = std::max(10, std::atoi(argv[i + 1]));
        }
    }

    Log::Init();
    try {
        // 1. N-Wheel assemblies (2, 3, 4, 6, 8 wheels): equilibrium load sum, bump-stop, ARB.
        {
            const std::uint32_t counts[5] = { 2u, 3u, 4u, 6u, 8u };
            for (std::uint32_t nWheels : counts) {
                const float totalWeight = 1600.0f * 9.81f;
                const float perWheelTarget = totalWeight / static_cast<float>(nWheels);
                std::vector<WheelModuleComponent> wheels(nWheels);
                float sumForce = 0.0f;
                for (std::uint32_t i = 0u; i < nWheels; ++i) {
                    wheels[i].RestLength = 0.35f;
                    wheels[i].MinLength = 0.10f;
                    wheels[i].MaxLength = 0.45f;
                    wheels[i].Radius = 0.35f;
                    wheels[i].SpringStiffness = 40000.0f;
                    wheels[i].BumpDamping = 0.0f;
                    wheels[i].ReboundDamping = 0.0f;
                    const float comp = perWheelTarget / wheels[i].SpringStiffness;
                    wheels[i].CurrentLength = wheels[i].RestLength - comp;
                    const float hitDist = wheels[i].CurrentLength + wheels[i].Radius;
                    sumForce += EvaluateSuspensionForce(wheels[i], hitDist, true, 0.0f, 1.0f / 60.0f);
                }
                Require(Near(sumForce, totalWeight, 1.0f), "N-wheel equilibrium suspension force must equal vehicle weight");
            }

            // Bump-stop & ARB verification.
            WheelModuleComponent w{};
            w.RestLength = 0.35f; w.MinLength = 0.10f; w.MaxLength = 0.45f; w.Radius = 0.35f;
            w.SpringStiffness = 30000.0f; w.BumpDamping = 0.0f; w.ReboundDamping = 0.0f;
            w.BumpStopStiffness = 150000.0f; w.AntiRollStiffness = 8000.0f;
            w.CurrentLength = 0.10f;
            const float fNoBump = EvaluateSuspensionForce(w, 0.14f + 0.35f, true, 0.0f, 1.0f / 60.0f);
            w.CurrentLength = 0.08f;
            const float fBump = EvaluateSuspensionForce(w, 0.08f + 0.35f, true, 0.05f, 1.0f / 60.0f);
            Require(fBump > fNoBump + 3000.0f, "Bump-stop and ARB must add restoring force on deep compression");

            const float mountGood[3] = { 0.95f, 0.0f, 1.4f };
            const float mountBad[3] = { 0.1f, 0.0f, 0.0f };
            const float axis[3] = { 0.0f, -1.0f, 0.0f };
            const float chassisHalf[3] = { 0.7f, 0.25f, 2.0f };
            Require(ValidateWheelChassisClearance(mountGood, axis, 0.10f, 0.35f, chassisHalf), "Valid outboard wheel rejected");
            Require(!ValidateWheelChassisClearance(mountBad, axis, 0.10f, 0.35f, chassisHalf), "Intersecting wheel must fail clearance");
        }

        // 2. Hill-Hold Stiction: 20 deg incline, handbrake engaged for 180 ticks -> displacement < 0.01 m.
        {
            const float angleRad = 20.0f * 0.01745329252f;
            const float gSlope = 9.81f * std::sin(angleRad);
            const float gNormal = 9.81f * std::cos(angleRad);
            const float cornerMass = 375.0f;
            const float fNormal = cornerMass * gNormal;
            WheelModuleComponent w{};
            w.Radius = 0.35f; w.WheelInertia = 1.2f; w.LongitudinalGrip = 1.0f; w.LateralGrip = 1.0f;
            float pos = 0.0f, vel = 0.0f;
            constexpr float dt = 1.0f / 60.0f;
            for (int t = 0; t < 180; ++t) {
                float fx = 0.0f, fy = 0.0f;
                EvaluateCombinedSlipTire(w, fNormal, vel, 0.0f, 0.0f, 4000.0f, 1.0f, dt, fx, fy);
                const float acc = gSlope + (fx / cornerMass);
                vel += acc * dt;
                pos += vel * dt;
            }
            Require(std::fabs(pos) < 0.01f, "Hill-hold stiction failed: parked vehicle crept > 1 cm on 20 deg slope");
        }

        // 3. Weather wetness/snow grip scaling + Combined-Slip friction ellipse invariant.
        {
            const float muDry = ComputeSurfaceAndWeatherGrip(1.0f, 0u, 0.0f, 0.0f);
            const float muWet = ComputeSurfaceAndWeatherGrip(1.0f, 0u, 1.0f, 0.0f);
            const float muSnow = ComputeSurfaceAndWeatherGrip(1.0f, 0u, 0.5f, 1.0f);
            Require(muDry > muWet && muWet > muSnow, "Grip must strictly decrease from dry -> wet -> snow");

            WheelModuleComponent w{};
            w.LongitudinalGrip = 1.0f; w.LateralGrip = 1.0f; w.RollingResistance = 0.0f;
            w.AngularVelocity = 80.0f; w.Radius = 0.35f;
            float fx = 0.0f, fy = 0.0f;
            for (int s = 0; s < 30; ++s) {
                EvaluateCombinedSlipTire(w, 4000.0f, 12.0f, 8.0f, 800.0f, 0.0f, muDry, 1.0f / 60.0f, fx, fy);
            }
            const float ellipse = std::sqrt(fx * fx + fy * fy);
            Require(ellipse <= muDry * 4000.0f + 1e-2f, "Combined-slip tire force exceeded mu * Fz friction ellipse");
        }

        // 4. CoM-relative Ackermann & Multi-Axle steering geometry.
        {
            const float maxRad = 35.0f * 0.01745329252f;
            const float innerRight = ComputeAckermannSteerAngle(1.0f, maxRad, 0.85f, 1.4f, 0.0f, 2.8f, 1.7f, SteeringMode::Ackermann);
            const float outerLeft = ComputeAckermannSteerAngle(1.0f, maxRad, -0.85f, 1.4f, 0.0f, 2.8f, 1.7f, SteeringMode::Ackermann);
            Require(innerRight > outerLeft && outerLeft > 0.0f, "Inner wheel must steer tighter than outer wheel in Ackermann");

            const float frontMulti = ComputeAckermannSteerAngle(1.0f, maxRad, 0.85f, 1.4f, 0.0f, 2.8f, 1.7f, SteeringMode::MultiAxle);
            const float rearMulti = ComputeAckermannSteerAngle(1.0f, maxRad, 0.85f, -1.4f, 0.0f, 2.8f, 1.7f, SteeringMode::MultiAxle);
            Require(frontMulti > 0.0f && rearMulti < 0.0f, "MultiAxle rear wheels must counter-steer relative to CoM");
        }

        // 5. Plugin integration: M62 WeatherStateInterfaceV1, ResourceTank depletion/regen, M65 auto-Clone.
        {
            PluginRuntime::RegistrationRegistry reg;
            PluginServiceSession services(reg);
            std::string err;
            Require(services.Bind(err), ("PluginServiceSession Bind failed: " + err).c_str());

            PluginRuntime::LoadRequest req{};
            req.Expected.PluginId = "kite.vehicle";
            req.Expected.ModuleName = "VehicleWheelTestRuntime";
            req.Expected.Product = Plugin::ProductKind::Runtime;
            req.Expected.Configuration = KITE_PLUGIN_BUILD_CONFIGURATION;
            req.Expected.SdkFingerprint = KITE_PLUGIN_SDK_FINGERPRINT;
            req.Expected.ToolchainFingerprint = KITE_PLUGIN_TOOLCHAIN_FINGERPRINT;
            services.Attach(req);

            PluginRuntime::NativePlugin plugin;
            Require(plugin.LoadStatic(req, { &GetTestDesc, &StartTestPlugin, &StopTestPlugin }, reg, err),
                    ("LoadStatic failed: " + err).c_str());

            // Register mock M62 WeatherStateInterfaceV1 provider on PluginBus.
            SDK::Contracts::WeatherStateInterfaceV1 mockWeatherIface{};
            mockWeatherIface.StructSize = sizeof(mockWeatherIface);
            mockWeatherIface.Version = SDK::Version;
            mockWeatherIface.User = &g_MockWeather;
            mockWeatherIface.QueryGlobalState = &MockQueryGlobalWeather;
            Require(g_Bus->RegisterPluginInterface(g_Bus->User, g_Owner,
                        SDK::Contracts::kWeatherStateInterfaceV1, &mockWeatherIface, sizeof(mockWeatherIface)) == SDK::PluginBusStatus::Ok,
                    "Failed to register mock weather interface");

            Scene scene;
            const std::uint64_t sceneId = scene.GetInstanceId();
            Entity root = scene.CreateEntity("BusRig");
            const std::uint64_t rootId = static_cast<std::uint64_t>(root.GetUUID());
            const SDK::EntityRef rootRef{ sceneId, rootId };

            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, rootRef, kWheelModuleTypeId, "", 0u), "Set WheelModule failed");
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, rootRef, kControlSeatTypeId, "", 0u), "Set ControlSeat failed");
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, rootRef, kResourceTankTypeId, "", 0u), "Set ResourceTank failed");
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, rootRef, kPowerSourceTypeId, "", 0u), "Set PowerSource failed");

            auto* wheel = static_cast<WheelModuleComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, rootRef, GetWheelModuleHandle()));
            auto* seat = static_cast<ControlSeatComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, rootRef, GetControlSeatHandle()));
            auto* tank = static_cast<ResourceTankComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, rootRef, GetResourceTankHandle()));
            auto* src = static_cast<PowerSourceComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, rootRef, GetPowerSourceHandle()));
            Require(wheel && seat && tank && src, "Failed to resolve wheel/seat/tank/source handles");

            wheel->AssemblyRootEntity = rootId;
            wheel->DriveInputEntity = rootId;
            wheel->AntiRollPartnerEntity = rootId;
            seat->AssemblyRootEntity = rootId;
            seat->DriverEntity = rootId;
            seat->Throttle = 1.0f;
            seat->Brake = 0.0f;
            tank->AssemblyRootEntity = rootId;
            tank->ResourceKind = static_cast<std::uint32_t>(ResourceKind::Fuel);
            tank->Capacity = 10.0f;
            tank->CurrentAmount = 0.005f;
            src->AssemblyRootEntity = rootId;
            src->Kind = static_cast<std::uint32_t>(PowerSourceKind::ICE);
            src->CurrentRpm = 5000.0f;
            src->RedlineRpm = 7000.0f;
            src->MaxTorqueNm = 350.0f;
            src->ThrottleInput = 1.0f;
            src->IsRunning = 1u;

            // Verify M65 auto-Clone UUID remap.
            Entity dup = scene.DuplicateEntity(root, nullptr);
            Require(dup, "DuplicateEntity failed");
            const std::uint64_t dupId = static_cast<std::uint64_t>(dup.GetUUID());
            const SDK::EntityRef dupRef{ sceneId, dupId };
            auto* dupW = static_cast<WheelModuleComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, dupRef, GetWheelModuleHandle()));
            auto* dupS = static_cast<ControlSeatComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, dupRef, GetControlSeatHandle()));
            auto* dupT = static_cast<ResourceTankComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, dupRef, GetResourceTankHandle()));
            Require(dupW && dupW->AssemblyRootEntity == dupId && dupW->DriveInputEntity == dupId && dupW->AntiRollPartnerEntity == dupId,
                    "WheelModule UUID remap failed");
            Require(dupS && dupS->AssemblyRootEntity == dupId && dupS->DriverEntity == dupId,
                    "ControlSeat UUID remap failed");
            Require(dupT && dupT->AssemblyRootEntity == dupId, "ResourceTank UUID remap failed");
            scene.DestroyEntity(dup, nullptr);

            // Verify Fuel depletion stops engine via live FixedControls tick.
            scene.OnRuntimeStart(nullptr);
            scene.ExecuteFixedControlsPhase(Timestep(1.0f / 60.0f));
            Require(tank->IsEmpty == 1u && src->IsRunning == 0u, "Depleted Fuel tank must mark IsEmpty and stop ICE");

            // Verify EV regen recharges ElectricCharge tank via live braking command.
            seat->Throttle = 0.0f;
            seat->Brake = 1.0f;
            tank->ResourceKind = static_cast<std::uint32_t>(ResourceKind::ElectricCharge);
            tank->Capacity = 100.0f;
            tank->CurrentAmount = 50.0f;
            tank->IsEmpty = 0u;
            src->Kind = static_cast<std::uint32_t>(PowerSourceKind::Electric);
            src->IsRunning = 1u;
            src->IsStalled = 0u;
            src->ThrottleInput = -1.0f;
            src->CurrentRpm = 4000.0f;
            src->PeakTorqueRpm = 3500.0f;
            src->RedlineRpm = 12000.0f;
            src->MaxTorqueNm = 400.0f;
            src->RegenEfficiency = 0.9f;
            scene.ExecuteFixedControlsPhase(Timestep(1.0f / 60.0f));
            Require(tank->CurrentAmount > 50.0f, "EV regen must recharge ElectricCharge ResourceTank");

            scene.OnRuntimeStop(nullptr);
            g_Bus->UnregisterPluginInterface(g_Bus->User, g_Owner, SDK::Contracts::kWeatherStateInterfaceV1);
            plugin.Stop();
            services.Stop();
        }

        // 6. 50-Vehicle Benchmark (200 wheels + 50 powertrains): 0 allocs; <= 1.0 ms/step in Release.
        {
            constexpr std::uint32_t kNumVehicles = 50u;
            constexpr std::uint32_t kWheelsPerVehicle = 4u;
            constexpr std::uint32_t kTotalWheels = kNumVehicles * kWheelsPerVehicle;
            std::vector<WheelModuleComponent> wheels(kTotalWheels);
            std::vector<float> hitDists(kTotalWheels, 0.62f);
            std::vector<std::uint8_t> hasHits(kTotalWheels, 1u);
            std::vector<std::uint32_t> surfTags(kTotalWheels, 0u);
            std::vector<float> vLong(kTotalWheels, 15.0f);
            std::vector<float> vLat(kTotalWheels, 0.4f);
            std::vector<float> dTq(kTotalWheels, 120.0f);
            std::vector<float> bTq(kTotalWheels, 0.0f);
            std::vector<float> outSusp(kTotalWheels), outLong(kTotalWheels), outLat(kTotalWheels);

            std::vector<PowertrainNode> ptNodes(kNumVehicles * 3u);
            std::vector<PowertrainEdge> ptEdges(kNumVehicles * 2u);
            for (std::uint32_t v = 0u; v < kNumVehicles; ++v) {
                auto& eng = ptNodes[v * 3u + 0u];
                eng.Kind = PowertrainNodeKind::PowerSource; eng.Throttle = 0.6f; eng.Omega = 260.0f; eng.Inertia = 0.3f;
                auto& gb = ptNodes[v * 3u + 1u];
                gb.Kind = PowertrainNodeKind::Gearbox; gb.CurrentGear = 3; gb.TargetGear = 3; gb.Omega = 260.0f; gb.Inertia = 0.15f;
                auto& wl = ptNodes[v * 3u + 2u];
                wl.Kind = PowertrainNodeKind::LoadSink; wl.Inertia = 4.0f; wl.ViscousDrag = 10.0f;
                ptEdges[v * 2u + 0u] = { v * 3u + 0u, v * 3u + 1u, 0u, 1u, {}, 12000.0f, 250.0f, 0.0f, 0.0f };
                ptEdges[v * 2u + 1u] = { v * 3u + 1u, v * 3u + 2u, 0u, 1u, {}, 12000.0f, 250.0f, 0.0f, 0.0f };
            }
            PowertrainWorkspace ws;
            ws.Reserve(ptNodes.size());
            const PowertrainStepSettings ptSettings{ 1.0f / 60.0f, 6u, true, false };

            // Warmup once.
            StepPowertrainGraph(ptNodes.data(), ptNodes.size(), ptEdges.data(), ptEdges.size(), ptSettings, ws);
            StepWheelAssemblyDirect(wheels.data(), kTotalWheels, hitDists.data(), hasHits.data(), surfTags.data(),
                                    vLong.data(), vLat.data(), dTq.data(), bTq.data(), 0.25f, 0.0f, 1.0f / 60.0f,
                                    outSusp.data(), outLong.data(), outLat.data());

            g_AllocCount.store(0u, std::memory_order_relaxed);
            g_TrackAllocs = true;
            const auto t0 = std::chrono::steady_clock::now();
            for (int f = 0; f < benchFrames; ++f) {
                StepPowertrainGraph(ptNodes.data(), ptNodes.size(), ptEdges.data(), ptEdges.size(), ptSettings, ws);
                StepWheelAssemblyDirect(wheels.data(), kTotalWheels, hitDists.data(), hasHits.data(), surfTags.data(),
                                        vLong.data(), vLat.data(), dTq.data(), bTq.data(), 0.25f, 0.0f, 1.0f / 60.0f,
                                        outSusp.data(), outLong.data(), outLat.data());
            }
            const auto t1 = std::chrono::steady_clock::now();
            g_TrackAllocs = false;

            const double totalMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
            const double avgMsPerStep = totalMs / static_cast<double>(benchFrames);
            std::cout << "[BENCH] 50-vehicle modular step (" << benchFrames << " frames): "
                      << avgMsPerStep << " ms/step, allocs=" << g_AllocCount.load() << "\n" << std::flush;

            Require(g_AllocCount.load() == 0u, "50-vehicle steady-state step must perform 0 heap allocations");
#ifdef NDEBUG
            Require(avgMsPerStep <= 1.0, "50-vehicle Release benchmark exceeded 1.0 ms/step budget");
#endif
        }

        std::cout << "[PASS] KiteM66SuspensionTireAndBusTests\n" << std::flush;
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
