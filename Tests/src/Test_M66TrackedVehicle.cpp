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
#include "KiteVehicle/VehicleTrackRuntime.hpp"
#include "KiteVehicle/VehicleTrackSolver.hpp"
#include "KiteVehicle/VehicleTrackTypes.hpp"
#include "KiteVehicle/VehicleTrackVisuals.hpp"
#include "KiteVehicle/VehicleWheelRuntime.hpp"
#include "KiteVehicle/VehicleWheelTypes.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>

namespace {

using namespace Kite;
using namespace KiteVehicle;

struct TestFail { std::string Message; };

void Require(bool cond, const char* msg) {
    if (!cond) throw TestFail{ msg ? msg : "Assertion failed" };
}

bool Near(float a, float b, float eps = 1e-2f) {
    return std::fabs(a - b) <= eps;
}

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
        "VehicleTrackTestRuntime",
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
    g_ProcGeo = static_cast<const SDK::ProceduralGeometryService*>(
        host->get_service(host->user_data, SDK::ProceduralGeometryServiceId, sizeof(SDK::ProceduralGeometryService)));
    if (!g_Runtime || !g_Physics) return false;
    if (!RegisterModularVehicleComponents(g_Runtime, g_Physics, g_Owner)) return false;
    if (!RegisterPowertrainComponents(g_Runtime, g_Physics, g_Owner)) return false;
    if (!RegisterWheelAndBusComponents(g_Runtime, g_Physics, g_Bus, g_Owner)) return false;
    return RegisterTrackComponents(g_Runtime, g_Physics, g_ProcGeo, g_Owner);
}

void StopTestPlugin() noexcept {
    UnregisterTrackState();
    UnregisterWheelAndBusState();
    UnregisterPowertrainState();
    UnregisterModularVehicleState();
    g_ProcGeo = nullptr;
    g_Bus = nullptr;
    g_Physics = nullptr;
    g_Runtime = nullptr;
    g_Owner = 0u;
}

} // namespace

int main() {
    Log::Init();
    try {
        // 1. Neutral pivot turn kinematics + forward differential turn.
        {
            CrossDriveGearboxComponent gb{};
            gb.CurrentGear = 0; // Neutral
            gb.DriveRatio = 4.0f;
            gb.SteerRatio = 1.6f;
            gb.MaxSteerAngularVel = 18.0f;
            EvaluateCrossDriveMixing(gb, 120.0f, 1.0f);
            Require(gb.IsPivotTurning == 1u && Near(gb.LeftSprocketOmega, -gb.RightSprocketOmega) && gb.LeftSprocketOmega > 0.0f,
                    "Neutral CrossDriveGearbox must pivot turn with omega_L == -omega_R");

            gb.CurrentGear = 2;
            EvaluateCrossDriveMixing(gb, 120.0f, 0.5f);
            Require(gb.IsPivotTurning == 0u && gb.LeftSprocketOmega > gb.RightSprocketOmega && gb.RightSprocketOmega > 0.0f,
                    "Forward CrossDriveGearbox steer must bias left > right > 0");
        }

        // 2. Mid-span sharp-ridge non-penetration & belt-tension load sharing.
        {
            TrackBeltModuleComponent tr{};
            tr.RoadWheelCount = 6u;
            tr.RoadWheelMountY = 0.0f;
            tr.SuspensionRestLength = 0.35f;
            tr.SuspensionMaxLength = 0.50f;
            tr.RoadWheelRadius = 0.30f;

            TrackHitSample roadFlat[kMaxTrackRoadWheels]{};
            for (std::uint32_t i = 0u; i < tr.RoadWheelCount; ++i) {
                roadFlat[i].HasHit = true;
                roadFlat[i].Distance = 0.55f; // Compressed 0.10 m
            }
            TrackHitSample midNone[kMaxTrackRoadWheels]{};
            TrackHitSample midRidge[kMaxTrackRoadWheels]{};
            const float ridgeY = -0.35f; // Protrudes 0.30 m above nominal bottom (-0.65 m)!
            midRidge[2].HasHit = true;
            midRidge[2].LocalPointY = ridgeY;
            midRidge[2].LocalPointZ = 0.0f;

            TrackHitSample noApp{};
            float vLin[3]{}, vAng[3]{}, fFlat[3]{}, tFlat[3]{}, fRidge[3]{}, tRidge[3]{};
            float defl[kMaxTrackRoadWheels]{};
            TrackMidSpanApex apexFlat[kMaxTrackRoadWheels]{}, apexRidge[kMaxTrackRoadWheels]{};

            SolveTrackedGroundContact(tr, roadFlat, midNone, noApp, vLin, vAng, 0.0f, 0.0f, 1.0f, 1.0f / 60.0f, defl, apexFlat, fFlat, tFlat);
            SolveTrackedGroundContact(tr, roadFlat, midRidge, noApp, vLin, vAng, 0.0f, 0.0f, 1.0f, 1.0f / 60.0f, defl, apexRidge, fRidge, tRidge);

            Require(tr.MidSpanDeflectionMax > 0.25f && tr.CurrentBeltTensionN > 5000.0f && fRidge[1] > fFlat[1],
                    "Mid-span ridge must induce belt tension and additional upward lift");

            const TrackHull2DResult hull = SolveTrackHull2D(tr, defl, apexRidge);
            bool sawRidgeApex = false;
            for (std::uint32_t i = 0u; i < hull.PointCount; ++i) {
                if (Near(hull.Points[i].Y, ridgeY, 1e-3f) && Near(hull.Points[i].Z, 0.0f, 1e-3f)) {
                    sawRidgeApex = true;
                }
            }
            Require(sawRidgeApex, "SolveTrackHull2D must wrap around mid-span obstacle apex without penetrating below it");
        }

        // 3. Vertical step climbing via front approach span.
        {
            TrackBeltModuleComponent tr{};
            tr.RoadWheelCount = 6u;
            TrackHitSample road[kMaxTrackRoadWheels]{};
            for (std::uint32_t i = 0u; i < 6u; ++i) { road[i].HasHit = true; road[i].Distance = 0.55f; }
            TrackHitSample mid[kMaxTrackRoadWheels]{};
            TrackHitSample stepHit{};
            stepHit.HasHit = true;
            float vLin[3]{}, vAng[3]{}, fNoStep[3]{}, t0[3]{}, fStep[3]{}, t1[3]{};
            float defl[kMaxTrackRoadWheels]{}; TrackMidSpanApex ap[kMaxTrackRoadWheels]{};
            SolveTrackedGroundContact(tr, road, mid, {}, vLin, vAng, 2500.0f, 0.0f, 1.0f, 1.0f / 60.0f, defl, ap, fNoStep, t0);
            SolveTrackedGroundContact(tr, road, mid, stepHit, vLin, vAng, 2500.0f, 0.0f, 1.0f, 1.0f / 60.0f, defl, ap, fStep, t1);
            Require(fStep[1] > fNoStep[1] + 500.0f && fStep[2] > fNoStep[2],
                    "Front approach step hit must produce upward and forward climbing force");
        }

        // 4. Pinned-to-ground bottom shoe zero-slip accuracy (< 0.005 m drift).
        {
            TrackBeltModuleComponent tr{};
            tr.RoadWheelCount = 6u;
            tr.ShoeCount = 64u;
            tr.SuspensionRestLength = 0.35f;
            tr.RoadWheelRadius = 0.30f;
            tr.UpperSagAmplitude = 0.0f;
            float defl[kMaxTrackRoadWheels]{};
            for (auto& d : defl) d = 0.35f;
            TrackMidSpanApex ap[kMaxTrackRoadWheels]{};
            const TrackHull2DResult hull = SolveTrackHull2D(tr, defl, ap);

            constexpr float v = 6.0f;
            constexpr float dt = 1.0f / 60.0f;
            tr.LinearBeltSpeed = v;
            SDK::Transform w0{ { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f } };
            std::array<SDK::FoliageInstancePOD, kMaxTrackShoes> inst0{}, inst1{};
            std::uint32_t c0 = 0u, c1 = 0u;
            GenerateTrackShoeInstances(tr, hull, w0, 0.0f, inst0.data(), kMaxTrackShoes, c0);

            // Pick a shoe solidly on the bottom contact run (around z in [-0.5, 0.5], lowest y).
            std::uint32_t bottomIdx = 0u;
            float minY = 1e9f;
            for (std::uint32_t i = 0u; i < c0; ++i) {
                const float y = inst0[i].TransformRow1[3];
                const float z = inst0[i].TransformRow2[3];
                if (z > -0.5f && z < 0.5f && y < minY) { minY = y; bottomIdx = i; }
            }
            const float zBefore = inst0[bottomIdx].TransformRow2[3];

            SDK::Transform w1 = w0;
            w1.Position[2] += v * dt;
            GenerateTrackShoeInstances(tr, hull, w1, dt, inst1.data(), kMaxTrackShoes, c1);
            const float zAfter = inst1[bottomIdx].TransformRow2[3];
            Require(std::fabs(zAfter - zBefore) < 0.005f,
                    "Bottom grounded track shoe drifted in world Z (must remain pinned to ground)");
        }

        // 5. Catenary sag + impact detracking & repair.
        {
            TrackBeltModuleComponent tr{};
            tr.BeltTotalLength = 12.0f;
            tr.UpperSagAmplitude = 0.0f;
            tr.UpperSagVelocity = 0.0f;
            for (int t = 0; t < 40; ++t) {
                UpdateTrackCatenarySag(tr, 10.5f, 0.0f, 1.0f / 60.0f);
            }
            Require(tr.UpperSagAmplitude > 0.05f, "Slack track belt must develop positive upper-run catenary sag");

            tr.DetrackImpulseThreshold = 30000.0f;
            Require(!HandleTrackDetrackImpact(tr, 10000.0f) && tr.IsDetracked == 0u, "Low impulse must not detrack");
            Require(HandleTrackDetrackImpact(tr, 35000.0f) && tr.IsDetracked == 1u, "High impulse must detrack belt");

            float defl[kMaxTrackRoadWheels]{}; for (auto& d : defl) d = 0.35f;
            TrackMidSpanApex ap[kMaxTrackRoadWheels]{};
            const TrackHull2DResult hull = SolveTrackHull2D(tr, defl, ap);
            SDK::Transform w{ { 0, 1, 0 }, { 1, 0, 0, 0 }, { 1, 1, 1 } };
            std::array<SDK::FoliageInstancePOD, kMaxTrackShoes> inst{};
            std::uint32_t cnt = 0u;
            GenerateTrackShoeInstances(tr, hull, w, 1.0f / 60.0f, inst.data(), kMaxTrackShoes, cnt);
            Require(cnt == tr.ShoeCount, "Detracked belt must still emit draped shoe instances");
            // All draped ribbon shoes lie flat near lowest Y.
            const float expectedGroundY = w.Position[1] + tr.RoadWheelMountY - tr.SuspensionMaxLength - tr.RoadWheelRadius;
            for (std::uint32_t i = 0u; i < cnt; ++i) {
                Require(Near(inst[i].TransformRow1[3], expectedGroundY, 1e-2f), "Detracked shoes must drape flat on ground");
            }
            RepairTrackBelt(tr);
            Require(tr.IsDetracked == 0u, "RepairTrackBelt must clear IsDetracked");
        }

        // 6. Half-track hybrid + ProceduralGeometryService::UpsertInstancedBatch + M65 auto-Clone UUID remap.
        {
            PluginRuntime::RegistrationRegistry reg;
            PluginServiceSession services(reg);
            std::string err;
            Require(services.Bind(err), ("PluginServiceSession Bind failed: " + err).c_str());

            PluginRuntime::LoadRequest req{};
            req.Expected.PluginId = "kite.vehicle";
            req.Expected.ModuleName = "VehicleTrackTestRuntime";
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
            Entity rig = scene.CreateEntity("HalfTrackRig");
            const std::uint64_t rigId = static_cast<std::uint64_t>(rig.GetUUID());
            const SDK::EntityRef rigRef{ sceneId, rigId };

            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, rigRef, kCrossDriveGearboxTypeId, "", 0u), "Set CrossDrive failed");
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, rigRef, kTrackBeltModuleTypeId, "", 0u), "Set TrackBelt failed");
            Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, rigRef, kWheelModuleTypeId, "", 0u), "Set WheelModule failed");

            auto* cd = static_cast<CrossDriveGearboxComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, rigRef, GetCrossDriveGearboxHandle()));
            auto* tb = static_cast<TrackBeltModuleComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, rigRef, GetTrackBeltModuleHandle()));
            Require(cd && tb, "Failed to resolve track handles");
            cd->AssemblyRootEntity = rigId; cd->InputEntity = rigId; cd->LeftTrackEntity = rigId; cd->RightTrackEntity = rigId;
            tb->AssemblyRootEntity = rigId; tb->DriveInputEntity = rigId;

            // M65 auto-Clone UUID remap.
            Entity dup = scene.DuplicateEntity(rig, nullptr);
            Require(dup, "DuplicateEntity failed");
            const std::uint64_t dupId = static_cast<std::uint64_t>(dup.GetUUID());
            const SDK::EntityRef dupRef{ sceneId, dupId };
            auto* dupCd = static_cast<CrossDriveGearboxComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, dupRef, GetCrossDriveGearboxHandle()));
            auto* dupTb = static_cast<TrackBeltModuleComponent*>(g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, dupRef, GetTrackBeltModuleHandle()));
            Require(dupCd && dupCd->AssemblyRootEntity == dupId && dupCd->LeftTrackEntity == dupId && dupCd->RightTrackEntity == dupId,
                    "CrossDriveGearbox UUID remap failed");
            Require(dupTb && dupTb->AssemblyRootEntity == dupId && dupTb->DriveInputEntity == dupId,
                    "TrackBeltModule UUID remap failed");
            scene.DestroyEntity(dup, nullptr);

            // Live FixedControls step submits 64-byte track-shoe batch via ProceduralGeometryService.
            scene.OnRuntimeStart(nullptr);
            scene.ExecuteFixedControlsPhase(Timestep(1.0f / 60.0f));
            Require(!g_ProcGeo || tb->ProceduralBatchId != 0u, "Expected TrackBeltModule to register GPU instanced batch");
            scene.OnRuntimeStop(nullptr);

            plugin.Stop();
            services.Stop();
        }

        std::cout << "[PASS] KiteM66TrackedVehicleTests\n" << std::flush;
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
