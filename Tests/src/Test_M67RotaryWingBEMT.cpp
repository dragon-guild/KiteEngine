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

#include "KiteVehicle/VehiclePowertrainRuntime.hpp"
#include "KiteVehicle/VehiclePowertrainSolver.hpp"
#include "KiteVehicle/VehicleRotorBEMT.hpp"
#include "KiteVehicle/VehicleRotorTypes.hpp"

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

std::uint32_t g_BatchCalls = 0u;
SDK::ProceduralGeometryStatus MockUpsertBatch(void*, std::uint64_t, std::uint64_t,
                                              std::uint64_t, const SDK::InstancedBatchDescPOD* desc,
                                              std::uint64_t* outId) {
    ++g_BatchCalls;
    if (desc && desc->InstanceCount == 1u && outId) *outId = 777u;
    return SDK::ProceduralGeometryStatus::Ok;
}

} // namespace

int main() {
    Log::Init();
    try {
        // 1. FreewheelingClutch sprag overrun in 1D PowertrainSolver + hub anti-torque reaction.
        {
            PowertrainNode nodes[3]{};
            nodes[0].Kind = PowertrainNodeKind::PowerSource;
            nodes[0].SubKind = static_cast<std::uint8_t>(PowerSourceKind::ICE);
            nodes[0].IsRunning = 0u; // Engine failed / shut off
            nodes[0].Inertia = 1.0f;
            nodes[0].Omega = 2.0f;
            nodes[0].EngineBrakingNm = 80.0f;

            nodes[1].Kind = PowertrainNodeKind::FreewheelingClutch;
            nodes[1].Inertia = 0.5f;
            nodes[1].Omega = 2.0f;
            nodes[1].MaxTorqueNm = 8000.0f;

            nodes[2].Kind = PowertrainNodeKind::LoadSink;
            nodes[2].Inertia = 50.0f;
            nodes[2].Omega = 32.0f; // Spinning rotor preserves kinetic energy!
            nodes[2].ViscousDrag = 0.1f;

            PowertrainEdge edges[2]{};
            edges[0] = { 0u, 1u, 0u, 1u, {}, 8000.0f, 150.0f, 0.0f, 0.0f };
            edges[1] = { 1u, 2u, 0u, 1u, {}, 8000.0f, 150.0f, 0.0f, 0.0f };

            PowertrainWorkspace ws{};
            ws.Reserve(3u);
            PowertrainStepSettings settings{};
            settings.DeltaTime = 1.0f / 60.0f;
            settings.SubSteps = 6u;
            settings.ArcadeAssist = false;
            for (int f = 0; f < 30; ++f) {
                StepPowertrainGraph(nodes, 3u, edges, 2u, settings, ws);
            }
            Require(nodes[2].Omega > 28.0f, "Rotor must overrun freely and keep high RPM after engine cut");
            Require(nodes[1].SlipAngularVel > 10.0f, "Freewheeling clutch must record positive overrun slip");

            // Newtonian equal-and-opposite hub anti-torque reaction.
            const float react = ComputeRotorAntiTorqueReactionNm(1500.0f, 1.0f);
            Require(Near(react, -1500.0f, 0.1f), "CCW rotor must apply -torque yaw reaction on hull");
        }

        const float pos[3] = { 0.0f, 100.0f, 0.0f };
        const float rot[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
        const float angZero[3] = { 0.0f, 0.0f, 0.0f };

        // 2. Hover thrust, disk loading, ETL, VRS, Ground Effect cushion.
        {
            RotorDiskModuleComponent r{};
            r.BladeCount = 4u;
            r.AzimuthSectors = 8u;
            r.RadialStations = 4u;
            r.RadiusMeters = 5.0f;
            r.ChordMeters = 0.36f;
            r.BladeTwistDeg = -8.0f;
            r.AngularVelRadSec = 34.0f;
            r.CollectivePitchDeg = 14.0f;
            r.HeightAboveGroundMeters = 100.0f;
            r.LastThrustN = 15000.0f;
            r.InducedInflowMps = 8.0f;

            const float hoverVel[3] = { 0.0f, 0.0f, 0.0f };
            const RotorBemtEvalResult hover = EvaluateRotorBemt(r, pos, rot, hoverVel, angZero, 100.0f, nullptr, 0u, 0u);
            Require(hover.ThrustN > 5000.0f && hover.AerodynamicTorqueNm > 100.0f, "Expected positive hover thrust and torque");
            Require(hover.ReactionTorqueNm < -100.0f, "Expected opposite hull anti-torque reaction");
            Require(hover.InVortexRingState == 0u && hover.InGroundEffect == 0u, "Clean free-air hover expected");

            // Effective Translational Lift (ETL) in forward cruise reduces induced inflow and boosts lift.
            const float cruiseVel[3] = { 0.0f, 0.0f, 25.0f };
            const RotorBemtEvalResult etl = EvaluateRotorBemt(r, pos, rot, cruiseVel, angZero, 100.0f, nullptr, 0u, 0u);
            Require(etl.InducedInflowMps < hover.InducedInflowMps, "ETL must reduce induced inflow");
            Require(etl.ThrustN > hover.ThrustN, "ETL must increase thrust at constant collective");

            // Vortex Ring State (VRS): rapid vertical descent into own downwash (~ -vhRef).
            const float vrsVel[3] = { 0.0f, -6.5f, 0.5f };
            const RotorBemtEvalResult vrs = EvaluateRotorBemt(r, pos, rot, vrsVel, angZero, 100.0f, nullptr, 0u, 0u);
            Require(vrs.InVortexRingState == 1u, "Expected Vortex Ring State flag during vertical descent");

            // Ground Effect cushion when h_agl < 1.5 * diameter.
            r.HeightAboveGroundMeters = 2.0f;
            const RotorBemtEvalResult ige = EvaluateRotorBemt(r, pos, rot, hoverVel, angZero, 2.0f, nullptr, 0u, 0u);
            Require(ige.InGroundEffect == 1u && ige.ThrustN > hover.ThrustN, "Ground effect must increase thrust");
        }

        // 3. Engine-cut Autorotation: lowered collective windmills rotor, flare arrests sink.
        {
            RotorDiskModuleComponent r{};
            r.BladeCount = 4u;
            r.AzimuthSectors = 8u;
            r.RadialStations = 4u;
            r.RadiusMeters = 5.0f;
            r.ChordMeters = 0.38f;
            r.BladeTwistDeg = -4.0f;
            r.RotorInertiaKgM2 = 900.0f;
            r.AngularVelRadSec = 30.0f;
            r.CollectivePitchDeg = 2.5f; // Low-positive autorotative descent pitch
            r.HeightAboveGroundMeters = 120.0f;
            r.LastThrustN = 20000.0f;
            r.InducedInflowMps = 4.0f;

            const float descentVel[3] = { 0.0f, -14.0f, 15.0f };
            const float startOmega = r.AngularVelRadSec;
            for (int f = 0; f < 60; ++f) {
                const RotorBemtEvalResult res = EvaluateRotorBemt(r, pos, rot, descentVel, angZero, 120.0f, nullptr, 0u, 0u);
                StepRotorDynamics(r, 0.0f, false, 1.0f / 60.0f, res);
            }
            Require(r.AngularVelRadSec >= startOmega * 0.98f,
                    "Autorotative descent with lowered collective must sustain/windmill rotor RPM");

            // Flare near ground: raise collective to convert stored rotor KE into arresting thrust.
            r.CollectivePitchDeg = 12.0f;
            const float flareVel[3] = { 0.0f, -6.0f, 6.0f };
            const RotorBemtEvalResult flare = EvaluateRotorBemt(r, pos, rot, flareVel, angZero, 4.0f, nullptr, 0u, 0u);
            Require(flare.ThrustN > 15000.0f, "Autorotation flare must generate strong arresting thrust");
        }

        // 4. < 250 RPM 3D blade <-> blurred disk proxy crossfade & submission.
        {
            Require(Near(ComputeRotorVisualBlend(100.0f), 0.0f), "Low RPM must use 3D blades");
            Require(ComputeRotorVisualBlend(200.0f) > 0.2f && ComputeRotorVisualBlend(200.0f) < 0.8f,
                    "Transition band [150..250 RPM] must crossfade");
            Require(Near(ComputeRotorVisualBlend(320.0f), 1.0f), "Operating RPM must use blurred disk proxy");

            SDK::ProceduralGeometryService pgs{};
            pgs.StructSize = sizeof(pgs);
            pgs.Version = SDK::Version;
            pgs.UpsertInstancedBatch = &MockUpsertBatch;

            RotorDiskModuleComponent r{};
            r.RadiusMeters = 4.5f;
            r.BlurredDiskBlend = 1.0f;
            SDK::Transform xf{};
            xf.Rotation[0] = 1.0f;
            g_BatchCalls = 0u;
            Require(SubmitRotorDiskProxyBatch(&pgs, 1u, 2u, r, xf) && g_BatchCalls == 1u && r.DiskProxyBatchId == 777u,
                    "Blurred disk proxy batch submission failed");
        }

        std::cout << "KiteM67RotaryWingBEMTTests PASS" << std::endl;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 0;
    } catch (const TestFail& f) {
        std::cerr << "FAIL: " << f.Message << std::endl;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 1;
    }
}
