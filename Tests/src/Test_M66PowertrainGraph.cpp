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

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <new>
#include <string>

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

void operator delete(void* p) noexcept {
    std::free(p);
}

void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}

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
std::uint64_t g_Owner = 0u;

const PluginRuntime::PluginDescriptor* GetTestDesc() noexcept {
    static const PluginRuntime::PluginDescriptor d{
        sizeof(PluginRuntime::PluginDescriptor),
        PluginRuntime::kPluginAbiVersion,
        "kite.vehicle",
        "VehiclePowertrainTestRuntime",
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
    if (!g_Runtime || !g_Physics) return false;
    if (!RegisterModularVehicleComponents(g_Runtime, g_Physics, g_Owner)) return false;
    return RegisterPowertrainComponents(g_Runtime, g_Physics, g_Owner);
}

void StopTestPlugin() noexcept {
    UnregisterPowertrainState();
    UnregisterModularVehicleState();
    g_Physics = nullptr;
    g_Runtime = nullptr;
    g_Owner = 0u;
}

} // namespace

int main() {
    Log::Init();
    try {
        // 1. Zero-alloc sub-stepping + Torque/gear-ratio conservation + Neutral decouple.
        {
            PowertrainNode nodes[6]{};
            // 0: PowerSource (ICE, flat torque curve = 1.0 -> 200 N*m)
            nodes[0].Kind = PowertrainNodeKind::PowerSource;
            nodes[0].SubKind = static_cast<std::uint8_t>(PowerSourceKind::ICE);
            nodes[0].Inertia = 0.35f;
            nodes[0].Omega = 300.0f;
            nodes[0].MaxTorqueNm = 200.0f;
            nodes[0].Throttle = 1.0f;
            nodes[0].RedlineRpm = 7000.0f;
            for (float& c : nodes[0].TorqueCurve) c = 1.0f;

            // 1: Clutch
            nodes[1].Kind = PowertrainNodeKind::Clutch;
            nodes[1].Inertia = 0.1f;
            nodes[1].Omega = 300.0f;
            nodes[1].MaxTorqueNm = 1200.0f;
            nodes[1].ClutchEngagement = 1.0f;

            // 2: Gearbox (G1=3.5 * Final=4.0 => 14.0, eff=0.95)
            nodes[2].Kind = PowertrainNodeKind::Gearbox;
            nodes[2].Inertia = 0.18f;
            nodes[2].Omega = 300.0f;
            nodes[2].CurrentGear = 1;
            nodes[2].TargetGear = 1;
            nodes[2].GearCount = 5u;
            nodes[2].GearRatios[0] = 3.5f;
            nodes[2].FinalDriveRatio = 4.0f;
            nodes[2].Efficiency = 0.95f;
            nodes[2].ShiftDurationSec = 0.0f;

            // 3: Open Differential (50/50 split)
            nodes[3].Kind = PowertrainNodeKind::Differential;
            nodes[3].SubKind = static_cast<std::uint8_t>(DifferentialKind::Open);
            nodes[3].Inertia = 0.12f;
            nodes[3].Omega = 300.0f / 14.0f;
            nodes[3].FrontRearSplit = 0.5f;
            nodes[3].Efficiency = 1.0f;

            // 4, 5: Wheel loads with high viscous drag to settle near steady equilibrium
            for (int w = 4; w <= 5; ++w) {
                nodes[w].Kind = PowertrainNodeKind::LoadSink;
                nodes[w].Inertia = 1.2f;
                nodes[w].Omega = 300.0f / 14.0f;
                nodes[w].ViscousDrag = 60.0f;
            }

            PowertrainEdge edges[5]{
                { 0u, 1u, 0u, 1u, {}, 12000.0f, 250.0f, 0.0f, 0.0f },
                { 1u, 2u, 0u, 1u, {}, 12000.0f, 250.0f, 0.0f, 0.0f },
                { 2u, 3u, 0u, 1u, {}, 12000.0f, 250.0f, 0.0f, 0.0f },
                { 3u, 4u, 0u, 1u, {}, 10000.0f, 200.0f, 0.0f, 0.0f },
                { 3u, 5u, 1u, 1u, {}, 10000.0f, 200.0f, 0.0f, 0.0f },
            };

            PowertrainWorkspace ws;
            ws.Reserve(6u);
            PowertrainStepSettings settings{ 1.0f / 60.0f, 6u, true, true };
            // Warmup once to size workspace vectors.
            StepPowertrainGraph(nodes, 6u, edges, 5u, settings, ws);

            g_AllocCount.store(0u, std::memory_order_relaxed);
            g_TrackAllocs = true;
            for (int i = 0; i < 240; ++i) {
                StepPowertrainGraph(nodes, 6u, edges, 5u, settings, ws);
            }
            g_TrackAllocs = false;
            Require(g_AllocCount.load() == 0u, "PowertrainSolver::Step must perform 0 heap allocations after warmup");

            const float ratio = GetGearboxTotalRatio(nodes[2]);
            Require(Near(ratio, 14.0f), "Gearbox total ratio mismatch");
            Require(nodes[2].TransmittedTorqueA > 10.0f * nodes[0].CurrentTorqueNm,
                    "Expected significant torque multiplication through 14:1 gearbox");
            Require(Near(nodes[3].TransmittedTorqueA, nodes[3].TransmittedTorqueB,
                         std::max(1.0f, 0.05f * std::fabs(nodes[3].TransmittedTorqueA))),
                    "Open differential must split torque 50/50 on symmetric wheel loads");

            // Neutral decouples output torque.
            nodes[2].CurrentGear = 0;
            nodes[2].TargetGear = 0;
            StepPowertrainGraph(nodes, 6u, edges, 5u, settings, ws);
            Require(Near(nodes[2].TransmittedTorqueA, 0.0f, 1e-4f), "Neutral gear must transmit zero torque");
        }

        // 2. ICE Stall vs Anti-Stall & EV Regenerative Braking.
        {
            PowertrainWorkspace ws;
            ws.Reserve(1u);
            PowertrainNode ice{};
            ice.Kind = PowertrainNodeKind::PowerSource;
            ice.SubKind = static_cast<std::uint8_t>(PowerSourceKind::ICE);
            ice.StallRpm = 600.0f;
            ice.IdleRpm = 900.0f;
            ice.Omega = 20.0f; // ~191 rpm < 600 rpm stall
            ice.Throttle = 0.0f;
            StepPowertrainGraph(&ice, 1u, nullptr, 0u, { 1.0f / 60.0f, 4u, false, false }, ws);
            Require(ice.IsStalled == 1u && ice.IsRunning == 0u, "ICE must stall in FullMechanical below StallRpm");

            ice.IsStalled = 0u;
            ice.IsRunning = 1u;
            ice.Omega = 20.0f;
            StepPowertrainGraph(&ice, 1u, nullptr, 0u, { 1.0f / 60.0f, 4u, true, false }, ws);
            Require(ice.IsStalled == 0u && ice.IsRunning == 1u, "ArcadeAssist must prevent ICE stall");

            PowertrainNode ev{};
            ev.Kind = PowertrainNodeKind::PowerSource;
            ev.SubKind = static_cast<std::uint8_t>(PowerSourceKind::Electric);
            ev.MaxTorqueNm = 400.0f;
            ev.PeakTorqueRpm = 3500.0f;
            ev.RedlineRpm = 12000.0f;
            ev.RegenEfficiency = 0.85f;
            ev.Omega = 200.0f;
            ev.Throttle = -0.8f;
            StepPowertrainGraph(&ev, 1u, nullptr, 0u, { 1.0f / 60.0f, 4u, true, false }, ws);
            Require(ev.CurrentTorqueNm < 0.0f && ev.RegenPowerKw > 1.0f, "Electric motor regen must produce negative torque and positive kW");
        }

        // 3. Cycle Safety: Dual-Engine + Locked 4x4 Center/Front/Rear Differential Loop.
        {
            PowertrainNode nodes[10]{};
            // 0, 1: Dual engines feeding Gearbox 2
            for (int e = 0; e <= 1; ++e) {
                nodes[e].Kind = PowertrainNodeKind::PowerSource;
                nodes[e].MaxTorqueNm = 220.0f;
                nodes[e].Throttle = 0.8f;
                nodes[e].Omega = 250.0f;
                nodes[e].Inertia = 0.3f;
            }
            // 2: Gearbox
            nodes[2].Kind = PowertrainNodeKind::Gearbox;
            nodes[2].CurrentGear = 2; nodes[2].TargetGear = 2; nodes[2].FinalDriveRatio = 3.7f;
            nodes[2].Inertia = 0.2f; nodes[2].Omega = 250.0f;
            // 3: Center TransferCase (Locked)
            nodes[3].Kind = PowertrainNodeKind::Differential;
            nodes[3].SubKind = static_cast<std::uint8_t>(DifferentialKind::TransferCase);
            nodes[3].LockDiff = 1u; nodes[3].Inertia = 0.15f;
            // 4, 5: Front & Rear Locked Differentials
            nodes[4].Kind = PowertrainNodeKind::Differential;
            nodes[4].SubKind = static_cast<std::uint8_t>(DifferentialKind::Locked);
            nodes[4].LockDiff = 1u; nodes[4].Inertia = 0.12f;
            nodes[5].Kind = PowertrainNodeKind::Differential;
            nodes[5].SubKind = static_cast<std::uint8_t>(DifferentialKind::Locked);
            nodes[5].LockDiff = 1u; nodes[5].Inertia = 0.12f;
            // 6..9: 4 Wheels with asymmetric drag
            for (int w = 6; w <= 9; ++w) {
                nodes[w].Kind = PowertrainNodeKind::LoadSink;
                nodes[w].Inertia = 1.0f;
                nodes[w].ViscousDrag = (w % 2 == 0) ? 40.0f : 10.0f;
            }
            PowertrainEdge edges[9]{
                { 0u, 2u, 0u, 1u, {}, 10000.0f, 200.0f, 0.0f, 0.0f },
                { 1u, 2u, 0u, 1u, {}, 10000.0f, 200.0f, 0.0f, 0.0f },
                { 2u, 3u, 0u, 1u, {}, 10000.0f, 200.0f, 0.0f, 0.0f },
                { 3u, 4u, 0u, 1u, {}, 10000.0f, 200.0f, 0.0f, 0.0f },
                { 3u, 5u, 1u, 1u, {}, 10000.0f, 200.0f, 0.0f, 0.0f },
                { 4u, 6u, 0u, 1u, {}, 8000.0f, 180.0f, 0.0f, 0.0f },
                { 4u, 7u, 1u, 1u, {}, 8000.0f, 180.0f, 0.0f, 0.0f },
                { 5u, 8u, 0u, 1u, {}, 8000.0f, 180.0f, 0.0f, 0.0f },
                { 5u, 9u, 1u, 1u, {}, 8000.0f, 180.0f, 0.0f, 0.0f },
            };
            PowertrainWorkspace ws;
            ws.Reserve(10u);
            for (int t = 0; t < 240; ++t) {
                StepPowertrainGraph(nodes, 10u, edges, 9u, { 1.0f / 60.0f, 6u, true, true }, ws);
            }
            for (const auto& n : nodes) {
                Require(std::isfinite(n.Omega) && std::isfinite(n.CurrentTorqueNm) && std::fabs(n.Omega) < 2500.0f,
                        "Dual-engine locked 4x4 topology produced non-finite or unstable state");
            }
            const float avgF = 0.5f * (nodes[6].Omega + nodes[7].Omega);
            Require(std::fabs(nodes[6].Omega - nodes[7].Omega) <= std::max(1.0f, 0.1f * std::fabs(avgF)),
                    "Locked front differential failed to equalize wheel speeds under asymmetric drag");
        }

        // 4. Driveshaft Gimbal & Torque Shear.
        {
            PowertrainWorkspace ws;
            ws.Reserve(3u);
            PowertrainNode nodes[3]{};
            nodes[0].Kind = PowertrainNodeKind::PowerSource; nodes[0].MaxTorqueNm = 400.0f; nodes[0].Throttle = 1.0f; nodes[0].Omega = 200.0f;
            nodes[1].Kind = PowertrainNodeKind::Driveshaft;
            nodes[1].MaxShaftAngleDeg = 35.0f; nodes[1].CurrentGimbalAngleDeg = 42.0f; nodes[1].MaxShaftTorqueNm = 5000.0f;
            nodes[2].Kind = PowertrainNodeKind::LoadSink; nodes[2].Inertia = 2.0f;
            PowertrainEdge edges[2]{
                { 0u, 1u, 0u, 1u, {}, 12000.0f, 250.0f, 0.0f, 0.0f },
                { 1u, 2u, 0u, 1u, {}, 12000.0f, 250.0f, 0.0f, 0.0f },
            };
            StepPowertrainGraph(nodes, 3u, edges, 2u, { 1.0f / 60.0f, 4u, true, true }, ws);
            Require(nodes[1].IsSheared == 1u && Near(edges[1].LastTorqueNm, 0.0f, 1e-4f),
                    "Driveshaft must shear when gimbal angle exceeds MaxShaftAngleDeg");

            nodes[1].IsSheared = 0u;
            nodes[1].CurrentGimbalAngleDeg = 5.0f;
            nodes[1].MaxShaftTorqueNm = 50.0f;
            nodes[2].Omega = 0.0f;
            nodes[1].Omega = 200.0f;
            StepPowertrainGraph(nodes, 3u, edges, 2u, { 1.0f / 60.0f, 4u, true, true }, ws);
            Require(nodes[1].IsSheared == 1u && Near(edges[1].LastTorqueNm, 0.0f, 1e-4f),
                    "Driveshaft must shear when transmitted torque exceeds MaxShaftTorqueNm");

            const float p0[3] = { 0, 0, 0 }, a0[3] = { 0, 0, 1 };
            const float p1[3] = { 1, 0, 1 }, a1[3] = { 0, 0, 1 };
            float len = 0.0f, ang = 0.0f;
            ComputeDriveshaftGeometry(p0, a0, p1, a1, len, ang);
            Require(Near(len, std::sqrt(2.0f), 1e-3f) && Near(ang, 45.0f, 0.1f),
                    "ComputeDriveshaftGeometry analytical mismatch");
        }

        // 5. Cross-device transplant: MarinePropeller thrust (~w^2) & ElectricGenerator kW.
        {
            MechanicalActuatorComponent prop{};
            prop.Kind = static_cast<std::uint32_t>(ActuatorKind::MarinePropeller);
            prop.DragCoeff = 0.5f;
            prop.Efficiency = 0.8f;
            prop.MaxForceOrTorque = 50000.0f;
            float d1 = 0, f1 = 0, kw1 = 0, d2 = 0, f2 = 0, kw2 = 0;
            EvaluateMechanicalActuator(prop, 50.0f, d1, f1, kw1);
            EvaluateMechanicalActuator(prop, 100.0f, d2, f2, kw2);
            Require(f1 > 0.0f && Near(f2 / f1, 4.0f, 0.05f), "MarinePropeller thrust must scale with omega^2");

            MechanicalActuatorComponent gen{};
            gen.Kind = static_cast<std::uint32_t>(ActuatorKind::ElectricGenerator);
            gen.DragCoeff = 0.5f;
            gen.Efficiency = 0.9f;
            EvaluateMechanicalActuator(gen, 120.0f, d1, f1, kw1);
            Require(kw1 > 1.0f && d1 > 0.0f, "ElectricGenerator must output positive kW and drag torque");
        }

        // 6. M65 POD schema registration & auto-Clone EntityUUID remap on all 6 powertrain components.
        {
            PluginRuntime::RegistrationRegistry reg;
            PluginServiceSession services(reg);
            std::string err;
            Require(services.Bind(err), ("PluginServiceSession Bind failed: " + err).c_str());

            PluginRuntime::LoadRequest req{};
            req.Expected.PluginId = "kite.vehicle";
            req.Expected.ModuleName = "VehiclePowertrainTestRuntime";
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
            Entity ent = scene.CreateEntity("PowertrainRig");
            const std::uint64_t origId = static_cast<std::uint64_t>(ent.GetUUID());
            const SDK::EntityRef ref{ sceneId, origId };

            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, ref, kPowerSourceTypeId, "", 0u), "Set PowerSource failed");
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, ref, kClutchTypeId, "", 0u), "Set Clutch failed");
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, ref, kGearboxTypeId, "", 0u), "Set Gearbox failed");
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, ref, kDifferentialTypeId, "", 0u), "Set Differential failed");
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, ref, kDriveshaftTypeId, "", 0u), "Set Driveshaft failed");
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, ref, kMechanicalActuatorTypeId, "", 0u), "Set Actuator failed");

            auto* ps = static_cast<PowerSourceComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, ref, GetPowerSourceHandle()));
            auto* cl = static_cast<ClutchComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, ref, GetClutchHandle()));
            auto* gb = static_cast<GearboxComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, ref, GetGearboxHandle()));
            auto* df = static_cast<DifferentialComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, ref, GetDifferentialHandle()));
            auto* ds = static_cast<DriveshaftComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, ref, GetDriveshaftHandle()));
            auto* ac = static_cast<MechanicalActuatorComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, ref, GetMechanicalActuatorHandle()));
            Require(ps && cl && gb && df && ds && ac, "Failed to resolve powertrain handles");

            ps->AssemblyRootEntity = origId; ps->OutputTargetEntity = origId;
            cl->AssemblyRootEntity = origId; cl->InputEntity = origId; cl->OutputEntity = origId;
            gb->AssemblyRootEntity = origId; gb->InputEntity = origId; gb->OutputEntity = origId;
            df->AssemblyRootEntity = origId; df->InputEntity = origId; df->OutputLeftEntity = origId; df->OutputRightEntity = origId;
            ds->AssemblyRootEntity = origId; ds->SourceEntity = origId; ds->TargetEntity = origId;
            ac->AssemblyRootEntity = origId; ac->InputEntity = origId;

            Entity dup = scene.DuplicateEntity(ent, nullptr);
            Require(dup, "DuplicateEntity failed");
            const std::uint64_t dupId = static_cast<std::uint64_t>(dup.GetUUID());
            const SDK::EntityRef dupRef{ sceneId, dupId };

            auto* dupPs = static_cast<PowerSourceComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, dupRef, GetPowerSourceHandle()));
            auto* dupGb = static_cast<GearboxComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, dupRef, GetGearboxHandle()));
            auto* dupDs = static_cast<DriveshaftComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, dupRef, GetDriveshaftHandle()));
            auto* dupAc = static_cast<MechanicalActuatorComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, dupRef, GetMechanicalActuatorHandle()));
            Require(dupPs && dupPs->AssemblyRootEntity == dupId && dupPs->OutputTargetEntity == dupId, "PowerSource UUID remap failed");
            Require(dupGb && dupGb->InputEntity == dupId && dupGb->OutputEntity == dupId, "Gearbox UUID remap failed");
            Require(dupDs && dupDs->SourceEntity == dupId && dupDs->TargetEntity == dupId, "Driveshaft UUID remap failed");
            Require(dupAc && dupAc->AssemblyRootEntity == dupId && dupAc->InputEntity == dupId, "Actuator UUID remap failed");

            plugin.Stop();
            services.Stop();
        }

        std::cout << "[PASS] KiteM66PowertrainGraphTests\n" << std::flush;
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
