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

#include <Kite/Contracts/WorldPluginContracts.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/PluginRuntime.hpp>
#include <Kite/PluginSDK.hpp>
#include <Kite/PluginServices.hpp>

#include "KiteVehicle/VehicleEcosystemCoupling.hpp"
#include "KiteVehicle/VehicleNetReplication.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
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

bool Near(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

const SDK::PluginBusService* g_Bus = nullptr;
std::uint64_t g_Owner = 0u;

const PluginRuntime::PluginDescriptor* GetTestDesc() noexcept {
    static const PluginRuntime::PluginDescriptor d{
        sizeof(PluginRuntime::PluginDescriptor),
        PluginRuntime::kPluginAbiVersion,
        "kite.vehicle",
        "VehicleEcoNetTestRuntime",
        KITE_PLUGIN_BUILD_CONFIGURATION,
        KITE_PLUGIN_SDK_FINGERPRINT,
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT
    };
    return &d;
}

bool StartTestPlugin(const PluginRuntime::PluginHostApi* host) noexcept {
    if (!host) return false;
    g_Owner = host->owner_id;
    g_Bus = static_cast<const SDK::PluginBusService*>(
        host->get_service(host->user_data, SDK::PluginBusServiceId, sizeof(SDK::PluginBusService)));
    return g_Bus != nullptr;
}

void StopTestPlugin() noexcept {
    g_Bus = nullptr;
    g_Owner = 0u;
}

struct TerrainEventCapture {
    std::vector<SDK::Contracts::TerrainDeformEventV1> Events;
    static void OnEvent(void* user,
                        std::uint64_t,
                        const char* topic,
                        const void* payload,
                        std::uint32_t size) {
        auto* self = static_cast<TerrainEventCapture*>(user);
        if (!topic || std::strcmp(topic, SDK::Contracts::kTerrainDeformEventTopic) != 0) return;
        if (!payload || size != sizeof(SDK::Contracts::TerrainDeformEventV1)) return;
        SDK::Contracts::TerrainDeformEventV1 ev{};
        std::memcpy(&ev, payload, sizeof(ev));
        self->Events.push_back(ev);
    }
};

struct ProcGeoCapture {
    std::uint32_t FoliageCalls = 0u;
    std::uint32_t WakeCalls = 0u;
    std::uint64_t LastOwner = 0u;
    std::uint64_t LastSceneId = 0u;
    std::vector<SDK::FoliageBendStampPOD> FoliageStamps;
    std::vector<SDK::WaterWakeStampPOD> WakeStamps;

    static SDK::ProceduralGeometryStatus OnFoliage(void* user,
                                                     std::uint64_t owner,
                                                     std::uint64_t sceneId,
                                                     const SDK::FoliageBendStampPOD* stamps,
                                                     std::uint32_t count) {
        auto* self = static_cast<ProcGeoCapture*>(user);
        ++self->FoliageCalls;
        self->LastOwner = owner;
        self->LastSceneId = sceneId;
        self->FoliageStamps.assign(stamps, stamps + count);
        return SDK::ProceduralGeometryStatus::Ok;
    }

    static SDK::ProceduralGeometryStatus OnWake(void* user,
                                                  std::uint64_t owner,
                                                  std::uint64_t sceneId,
                                                  const SDK::WaterWakeStampPOD* stamps,
                                                  std::uint32_t count) {
        auto* self = static_cast<ProcGeoCapture*>(user);
        ++self->WakeCalls;
        self->LastOwner = owner;
        self->LastSceneId = sceneId;
        self->WakeStamps.assign(stamps, stamps + count);
        return SDK::ProceduralGeometryStatus::Ok;
    }
};

} // namespace

int main() {
    Log::Init();
    try {
        // 1. M61/M39 audio + VFX synthesis.
        {
            const VehicleAudioVfxParams calm = EvaluateVehicleAudioVfxParams(
                101u, 3000.0f, 6000.0f, 0.5f, 0.05f, 3.5f, 0.175f, false, 200.0f);
            Require(calm.AssemblyRootEntity == 101u, "Root entity mismatch");
            Require(Near(calm.EnginePitch, 1.25f), "Expected 1.25 engine pitch at 50% RPM");
            Require(Near(calm.EngineLoadGain, 0.575f), "Expected 0.575 load gain at 50% throttle");
            Require(calm.ExhaustSmokeRate > 0.0f, "Expected positive exhaust smoke rate");
            Require(Near(calm.TireSlipSquealGain, 0.0f), "No squeal expected below 0.15 slip");
            Require(Near(calm.TrackShoeClatterFreqHz, 20.0f), "Expected f_shoe = 3.5 / 0.175 = 20 Hz");
            Require(Near(calm.TrackPivotSquealGain, 0.0f), "No pivot squeal expected when straight");
            Require(Near(calm.SparkRate, 0.0f) && calm.ShearOneShot == 0u, "No sparks expected for low impulse");

            const VehicleAudioVfxParams harsh = EvaluateVehicleAudioVfxParams(
                102u, 6000.0f, 6000.0f, 1.0f, 0.65f, 2.0f, 0.2f, true, 16500.0f);
            Require(Near(harsh.EnginePitch, 2.0f), "Expected 2.0 engine pitch at redline");
            Require(Near(harsh.TireSlipSquealGain, 1.0f), "Expected clamped squeal gain at high slip");
            Require(harsh.DustMudEmissionRate > calm.DustMudEmissionRate, "Expected higher dust rate at high slip");
            Require(Near(harsh.TrackShoeClatterFreqHz, 10.0f), "Expected f_shoe = 2.0 / 0.2 = 10 Hz");
            Require(harsh.TrackPivotSquealGain > 0.0f, "Expected pivot squeal during pivot turn");
            Require(harsh.SparkRate > 0.0f && harsh.ShearOneShot == 1u, "Expected sparks and shear one-shot");
        }

        // 2. M48 pontoon buoyancy and quadratic water drag.
        {
            const float vel[3] = { 4.0f, -2.0f, 0.0f };
            const PontoonBuoyancyResult dry = EvaluatePontoonBuoyancy(3.0f, 0.5f, 2.0f, 1.0f, 1000.0f, vel);
            Require(!dry.IsSubmerged && Near(dry.SubmergedFraction, 0.0f) && Near(dry.BuoyancyForceY, 0.0f),
                    "Dry pontoon must produce zero buoyancy");

            const PontoonBuoyancyResult half = EvaluatePontoonBuoyancy(1.0f, 0.5f, 2.0f, 1.0f, 1000.0f, vel);
            Require(half.IsSubmerged && Near(half.SubmergedFraction, 0.5f), "Expected 50% submerged fraction");
            Require(Near(half.BuoyancyForceY, 9810.0f, 1.0f), "Expected Archimedes buoyancy 1000*9.81*1.0");
            Require(half.WaterDragForce[0] < 0.0f && half.WaterDragForce[1] > 0.0f && Near(half.WaterDragForce[2], 0.0f),
                    "Hydrodynamic drag must oppose velocity");

            const PontoonBuoyancyResult deep = EvaluatePontoonBuoyancy(-5.0f, 0.5f, 2.0f, 1.0f, 1025.0f, vel);
            Require(Near(deep.SubmergedFraction, 1.0f), "Deep pontoon must clamp submerged fraction to 1");
            Require(Near(deep.BuoyancyForceY, 1025.0f * 9.81f * 2.0f, 1.0f), "Expected saltwater full buoyancy");
        }

        // 3. M49 TerrainDeformEventV1 over real PluginBusService.
        {
            PluginRuntime::RegistrationRegistry reg;
            PluginServiceSession services(reg);
            std::string err;
            Require(services.Bind(err), ("PluginServiceSession Bind failed: " + err).c_str());

            PluginRuntime::LoadRequest req{};
            req.Expected.PluginId = "kite.vehicle";
            req.Expected.ModuleName = "VehicleEcoNetTestRuntime";
            req.Expected.Product = Plugin::ProductKind::Runtime;
            req.Expected.Configuration = KITE_PLUGIN_BUILD_CONFIGURATION;
            req.Expected.SdkFingerprint = KITE_PLUGIN_SDK_FINGERPRINT;
            req.Expected.ToolchainFingerprint = KITE_PLUGIN_TOOLCHAIN_FINGERPRINT;
            services.Attach(req);

            PluginRuntime::NativePlugin plugin;
            Require(plugin.LoadStatic(req, { &GetTestDesc, &StartTestPlugin, &StopTestPlugin }, reg, err),
                    ("LoadStatic failed: " + err).c_str());

            TerrainEventCapture cap;
            std::uint64_t subId = 0u;
            Require(g_Bus->SubscribePluginEvent(g_Bus->User, g_Owner,
                                                SDK::Contracts::kTerrainDeformEventTopic,
                                                &TerrainEventCapture::OnEvent, &cap, &subId) == SDK::PluginBusStatus::Ok,
                    "SubscribePluginEvent failed");

            const double pos[3] = { 10.0, 0.0, 20.0 };
            const double prev[3] = { 9.5, 0.0, 19.5 };
            Require(EmitTerrainDeformRut(g_Bus, g_Owner, 77u, pos, prev, 0.35f, 20000.0f, 0.4f, false, false),
                    "WheelTrack EmitTerrainDeformRut failed");
            Require(EmitTerrainDeformRut(g_Bus, g_Owner, 77u, pos, prev, 0.55f, 20000.0f, 0.4f, true, false),
                    "Pivot-turn EmitTerrainDeformRut failed");
            Require(!EmitTerrainDeformRut(nullptr, g_Owner, 77u, pos, prev, 0.35f, 20000.0f, 0.4f, false, false),
                    "Null bus guard failed");

            Require(cap.Events.size() == 2u, "Expected 2 terrain deform events");
            Require(cap.Events[0].Kind == 1u && cap.Events[0].SceneId == 77u, "Expected WheelTrack kind 1");
            Require(cap.Events[1].Kind == 2u && cap.Events[1].SceneId == 77u, "Expected MudSink kind 2 for pivot turn");
            Require(std::fabs(cap.Events[1].DepthDeltaMeters) > std::fabs(cap.Events[0].DepthDeltaMeters),
                    "Pivot-turn shear trench must be deeper than normal wheel rut");

            g_Bus->UnsubscribePluginEvent(g_Bus->User, g_Owner, subId);
            plugin.Stop();
        }

        // 4. M45 FoliageBendStampPOD and M48 WaterWakeStampPOD submission.
        {
            ProcGeoCapture cap;
            SDK::ProceduralGeometryService svc{};
            svc.StructSize = sizeof(svc);
            svc.Version = SDK::Version;
            svc.User = &cap;
            svc.SetFoliageInteractionStamps = &ProcGeoCapture::OnFoliage;
            svc.SetWaterWakeStamps = &ProcGeoCapture::OnWake;

            SDK::FoliageBendStampPOD foliage{};
            foliage.StructSize = sizeof(foliage);
            foliage.Version = SDK::Version;
            foliage.Position[0] = 3.0f; foliage.Position[1] = 0.0f; foliage.Position[2] = -4.0f;
            foliage.Radius = 0.9f;
            foliage.Velocity[0] = 5.0f;
            foliage.Strength = 0.85f;
            Require(EmitFoliageCrushStamps(&svc, 42u, 99u, &foliage, 1u), "EmitFoliageCrushStamps failed");
            Require(cap.FoliageCalls == 1u && cap.LastOwner == 42u && cap.LastSceneId == 99u &&
                        cap.FoliageStamps.size() == 1u && Near(cap.FoliageStamps[0].Radius, 0.9f),
                    "Foliage stamp capture mismatch");
            Require(!EmitFoliageCrushStamps(&svc, 42u, 99u, &foliage, 0u), "Empty foliage stamp guard failed");

            SDK::WaterWakeStampPOD wake{};
            wake.StructSize = sizeof(wake);
            wake.Version = SDK::Version;
            wake.WorldPositionD[0] = 12.5; wake.WorldPositionD[1] = 0.0; wake.WorldPositionD[2] = -8.25;
            wake.RadiusMeters = 1.6f;
            wake.VelocityXZ[0] = 0.0f; wake.VelocityXZ[1] = 7.0f;
            wake.Strength = 0.7f;
            wake.TurbidityDeposit = 0.25f;
            Require(EmitWaterWakeStamps(&svc, 43u, 99u, &wake, 1u), "EmitWaterWakeStamps failed");
            Require(cap.WakeCalls == 1u && cap.LastOwner == 43u && cap.LastSceneId == 99u &&
                        cap.WakeStamps.size() == 1u && Near(cap.WakeStamps[0].RadiusMeters, 1.6f),
                    "Water wake stamp capture mismatch");
            Require(!EmitWaterWakeStamps(nullptr, 43u, 99u, &wake, 1u), "Null procGeo wake guard failed");
        }

        // 5. M63 16-byte dynamic packet, 68-byte topology delta RPC, and reconciliation.
        {
            static_assert(sizeof(VehicleDynamicStatePacket16B) == 16u);
            VehicleDynamicStateInput in{};
            in.EngineRpm = 4250.0f;
            in.Throttle = 0.80f;
            in.Steer = -0.50f;
            in.Brake = 0.25f;
            in.Gear = 4;
            in.SprocketPhaseNorm = -0.25f; // wraps to 0.75
            in.SprocketVelMps = -6.125f;
            in.WheelCompression[0] = 0.1f;
            in.WheelCompression[1] = 0.4f;
            in.WheelCompression[2] = 0.7f;
            in.WheelCompression[3] = 1.0f;
            in.IsDetrackedLeft = true;
            in.IsDetrackedRight = false;
            in.Handbrake = true;
            in.PivotTurn = true;
            in.TopologyRevision = 0x1234ABu;

            const VehicleDynamicStatePacket16B pkt = PackVehicleDynamicState16B(in);
            const VehicleDynamicStateInput out = UnpackVehicleDynamicState16B(pkt);
            Require(Near(out.EngineRpm, 4250.0f, 1.0f), "EngineRpm round-trip mismatch");
            Require(Near(out.Throttle, 0.80f, 0.01f), "Throttle round-trip mismatch");
            Require(Near(out.Steer, -0.50f, 0.01f), "Steer round-trip mismatch");
            Require(Near(out.Brake, 0.25f, 0.01f), "Brake round-trip mismatch");
            Require(out.Gear == 4, "Gear round-trip mismatch");
            Require(Near(out.SprocketPhaseNorm, 0.75f, 0.001f), "Wrapped sprocket phase mismatch");
            Require(Near(out.SprocketVelMps, -6.125f, 0.002f), "Sprocket vel mismatch");
            for (int i = 0; i < 4; ++i) {
                Require(Near(out.WheelCompression[i], in.WheelCompression[i], 0.005f),
                        "Wheel compression round-trip mismatch");
            }
            Require(out.IsDetrackedLeft && !out.IsDetrackedRight && out.Handbrake && out.PivotTurn,
                    "Dynamic packet flags mismatch");
            Require(out.TopologyRevision == 0xABu, "TopologyRevLow round-trip mismatch");

            VehicleTopologyDeltaRpc rpc{};
            rpc.AssemblyRootEntity = 1000u;
            rpc.PartEntity = 1005u;
            rpc.ParentPartEntity = 1001u;
            rpc.SocketIdHash = 0xCAFEBABE12345678ull;
            rpc.Op = 2u; // Breakoff
            rpc.TopologyRevision = 19u;
            rpc.LocalOffset[0] = 0.85f; rpc.LocalOffset[1] = -0.2f; rpc.LocalOffset[2] = 1.4f;
            rpc.LocalRotationWxyz[0] = 0.92388f; rpc.LocalRotationWxyz[1] = 0.38268f;
            std::uint8_t bytes[68]{};
            EncodeTopologyDeltaRpc(rpc, bytes);
            VehicleTopologyDeltaRpc decoded{};
            Require(DecodeTopologyDeltaRpc(bytes, decoded), "DecodeTopologyDeltaRpc failed");
            Require(decoded.AssemblyRootEntity == rpc.AssemblyRootEntity &&
                        decoded.PartEntity == rpc.PartEntity &&
                        decoded.ParentPartEntity == rpc.ParentPartEntity &&
                        decoded.SocketIdHash == rpc.SocketIdHash &&
                        decoded.Op == 2u &&
                        decoded.TopologyRevision == 19u &&
                        Near(decoded.LocalOffset[0], 0.85f) &&
                        Near(decoded.LocalRotationWxyz[1], 0.38268f),
                    "Topology delta RPC round-trip mismatch");

            // Invalid Op guard.
            bytes[32] = 9u;
            Require(!DecodeTopologyDeltaRpc(bytes, decoded), "Invalid RPC op must be rejected");

            // Reconciliation: smooth blend below threshold, hard snap above threshold.
            const float pred[3] = { 0.0f, 0.0f, 0.0f };
            const float closeSrv[3] = { 1.0f, 0.0f, 0.0f };
            float corr[3]{};
            ReconcileDriverPrediction(pred, closeSrv, 0.25f, 2.0f, corr);
            Require(Near(corr[0], 0.25f) && Near(corr[1], 0.0f) && Near(corr[2], 0.0f),
                    "Expected smooth blend below snap threshold");

            const float farSrv[3] = { 5.0f, 1.0f, -2.0f };
            ReconcileDriverPrediction(pred, farSrv, 0.25f, 2.0f, corr);
            Require(Near(corr[0], 5.0f) && Near(corr[1], 1.0f) && Near(corr[2], -2.0f),
                    "Expected hard snap above snap threshold");
        }

        std::cout << "KiteM66EcosystemAndNetTests PASS" << std::endl;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 0;
    } catch (const TestFail& f) {
        std::cerr << "FAIL: " << f.Message << std::endl;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 1;
    }
}
