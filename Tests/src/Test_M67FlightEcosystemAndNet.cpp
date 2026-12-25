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

#include <Kite/JobSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/PluginSDK.hpp>

#include "KiteVehicle/VehicleEcosystemCoupling.hpp"
#include "KiteVehicle/VehicleNetReplication.hpp"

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

std::uint32_t g_FoliageCount = 0u;
std::uint32_t g_WakeCount = 0u;

SDK::ProceduralGeometryStatus OnFoliage(void*, std::uint64_t, std::uint64_t,
                                        const SDK::FoliageBendStampPOD*, std::uint32_t count) {
    g_FoliageCount = count;
    return SDK::ProceduralGeometryStatus::Ok;
}
SDK::ProceduralGeometryStatus OnWake(void*, std::uint64_t, std::uint64_t,
                                     const SDK::WaterWakeStampPOD*, std::uint32_t count) {
    g_WakeCount = count;
    return SDK::ProceduralGeometryStatus::Ok;
}

} // namespace

int main() {
    Log::Init();
    try {
        // 1. Flight audio & VFX parameter synthesis.
        {
            const VehicleFlightAudioVfxParams fx = EvaluateFlightAudioVfxParams(
                0.72f, 10.0f, 0.95f, 1.0f, 6.5f, 95.0f, 50.0f, true, 5.0f);
            Require(fx.BladeVortexSlapGain > 0.5f, "Expected strong blade-vortex slap");
            Require(fx.DopplerPitchRatio > 1.1f, "Expected upward Doppler shift on approach");
            Require(fx.TurbineWhinePitch > 2.0f, "Expected high turbine whine at high spool");
            Require(fx.DustVortexRingRate > 10.0f, "Expected dust vortex rate near ground");
            Require(fx.WingtipContrailStrength > 0.5f && fx.HighGVaporStrength > 0.5f,
                    "Expected contrail and high-G vapor");
            Require(Near(fx.AfterburnerPlumeIntensity, 1.0f) && fx.StallWarningHorn == 1u,
                    "Expected afterburner plume and stall horn");
        }

        // 2. Rotor downwash radial M45 foliage + M48 water wake emission.
        {
            SDK::ProceduralGeometryService svc{};
            svc.StructSize = sizeof(svc);
            svc.Version = SDK::Version;
            svc.SetFoliageInteractionStamps = &OnFoliage;
            svc.SetWaterWakeStamps = &OnWake;
            const double hub[3] = { 0.0, 2.0, 0.0 };
            g_FoliageCount = g_WakeCount = 0u;
            Require(EmitRotorDownwashCouplings(&svc, 1u, 10u, hub, 5.0f, 11.0f, true, 4u),
                    "EmitRotorDownwashCouplings failed");
            Require(g_FoliageCount == 4u && g_WakeCount == 4u, "Expected 4 radial downwash stamps");
        }

        // 3. Seaplane float buoyancy + step-planing transition.
        {
            const float slowVel[3] = { 0.0f, 0.0f, 1.0f };
            const float fastVel[3] = { 0.0f, 0.0f, 18.0f };
            const SeaplaneFloatHydroResult slow = EvaluateSeaplaneFloatHydrodynamics(
                0.0f, 0.35f, 1.2f, 0.65f, 8.0f, 0.1f, 1000.0f, slowVel);
            const SeaplaneFloatHydroResult fast = EvaluateSeaplaneFloatHydrodynamics(
                0.0f, 0.35f, 1.2f, 0.65f, 8.0f, 0.1f, 1000.0f, fastVel);
            Require(slow.Buoyancy.IsSubmerged && Near(slow.PlaningFactor, 0.0f),
                    "Slow taxi float must stay in displacement mode");
            Require(fast.PlaningFactor > 0.9f && fast.PlaningLiftN > 1000.0f,
                    "Fast seaplane float must climb onto planing step with hydrodynamic lift");
        }

        // 4. Compact 16-byte flight replication packet round-trip.
        {
            static_assert(sizeof(VehicleFlightStatePacket16B) == 16u);
            VehicleFlightStateInput in{};
            in.PitchCtrl = 0.65f;
            in.RollCtrl = -0.35f;
            in.YawCtrl = 0.20f;
            in.FlapNorm = 0.50f;
            in.CollectiveNorm = 0.40f;
            in.CyclicPitchNorm = -0.25f;
            in.CyclicRollNorm = 0.30f;
            in.JetSpoolNorm = 0.92f;
            in.RotorRpm = 315.0f;
            in.PropRpm = 2400.0f;
            in.AfterburnerNorm = 0.85f;
            in.FcsMode = 2u;
            in.GearRetracted = true;
            in.InVrs = true;
            in.InGroundEffect = true;
            in.WingLeftSheared = true;
            in.TailRotorSheared = true;
            in.TopologyRevision = 0x55AAu;

            const VehicleFlightStatePacket16B pkt = PackVehicleFlightState16B(in);
            const VehicleFlightStateInput out = UnpackVehicleFlightState16B(pkt);
            Require(Near(out.PitchCtrl, 0.65f, 0.01f) && Near(out.RollCtrl, -0.35f, 0.01f), "Control surface mismatch");
            Require(Near(out.CollectiveNorm, 0.40f, 0.01f) && Near(out.JetSpoolNorm, 0.92f, 0.01f), "Collective/spool mismatch");
            Require(Near(out.RotorRpm, 315.0f, 1.0f) && Near(out.PropRpm, 2400.0f, 1.0f), "RPM mismatch");
            Require(out.FcsMode == 2u && out.GearRetracted && out.InVrs && out.InGroundEffect, "Mode/gear/VRS/IGE flags mismatch");
            Require(out.WingLeftSheared && !out.WingRightSheared && out.TailRotorSheared && !out.MainRotorSheared, "Damage flags mismatch");
            Require(out.TopologyRevision == 0xAAu, "TopologyRevLow mismatch");
        }

        std::cout << "KiteM67FlightEcosystemAndNetTests PASS" << std::endl;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 0;
    } catch (const TestFail& f) {
        std::cerr << "FAIL: " << f.Message << std::endl;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 1;
    }
}
