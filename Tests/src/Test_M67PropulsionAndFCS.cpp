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

#include "KiteVehicle/VehicleAeroTypes.hpp"
#include "KiteVehicle/VehicleAeroWing.hpp"
#include "KiteVehicle/VehicleJetAndFCS.hpp"
#include "KiteVehicle/VehiclePropulsionTypes.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <new>
#include <string>

namespace {

std::atomic<std::uint64_t> g_Allocs{ 0u };
std::atomic<bool> g_TrackAllocs{ false };

} // namespace

void* operator new(std::size_t sz) {
    if (g_TrackAllocs.load(std::memory_order_relaxed)) {
        g_Allocs.fetch_add(1u, std::memory_order_relaxed);
    }
    if (void* p = std::malloc(sz ? sz : 1u)) return p;
    throw std::bad_alloc{};
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {

using namespace Kite;
using namespace KiteVehicle;

struct TestFail { std::string Message; };

void Require(bool cond, const char* msg) {
    if (!cond) throw TestFail{ msg ? msg : "Assertion failed" };
}

} // namespace

int main() {
    Log::Init();
    try {
        // 1. Constant-speed propeller governor, feather, and reverse beta pitch.
        {
            AeroPropellerModuleComponent p{};
            p.PitchMode = static_cast<std::uint32_t>(PropellerPitchMode::ConstantSpeedGovernor);
            p.TargetRpm = 2400.0f;
            p.CurrentRpm = 2650.0f; // Overspeed -> governor increases pitch
            p.BladePitchDeg = 20.0f;
            const PropellerEvalResult gov = EvaluateAeroPropeller(p, 40.0f, 100.0f, 1.0f / 60.0f);
            Require(gov.UpdatedPitchDeg > 20.0f, "Constant-speed governor must coarsen pitch on overspeed");
            Require(gov.ThrustN > 0.0f && gov.PropwashMps >= 0.0f, "Expected positive forward thrust");

            p.PitchMode = static_cast<std::uint32_t>(PropellerPitchMode::Feather);
            const PropellerEvalResult feath = EvaluateAeroPropeller(p, 60.0f, 100.0f, 1.0f / 60.0f);
            Require(feath.UpdatedPitchDeg > 80.0f && std::fabs(feath.ThrustN) < std::fabs(gov.ThrustN),
                    "Feathered prop must minimize drag");

            p.PitchMode = static_cast<std::uint32_t>(PropellerPitchMode::ReverseBeta);
            p.CurrentRpm = 2200.0f;
            const PropellerEvalResult rev = EvaluateAeroPropeller(p, 15.0f, 0.0f, 1.0f / 60.0f);
            Require(rev.ThrustN < 0.0f, "Reverse beta pitch must produce negative braking thrust");
        }

        // 2. Jet turbine spool lag, afterburner boost, ISA lapse, and thrust vectoring.
        {
            JetTurbineModuleComponent jet{};
            jet.Kind = static_cast<std::uint32_t>(JetEngineKind::AfterburningTurbofan);
            jet.MaxDryThrustN = 40000.0f;
            jet.AfterburnerThrustMultiplier = 1.6f;
            jet.ThrottleInput = 1.0f;
            jet.AfterburnerActive = 0.0f;
            jet.SpoolFraction = 0.2f;
            const float rot[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
            const JetEvalResult spooling = EvaluateJetTurbine(jet, rot, 100.0f, 0.0f, 0.2f);
            Require(spooling.UpdatedSpool > 0.2f && spooling.UpdatedSpool < 0.9f, "Expected spool-lag ramp");

            jet.SpoolFraction = 1.0f;
            const JetEvalResult drySea = EvaluateJetTurbine(jet, rot, 100.0f, 0.0f, 0.01f);
            const JetEvalResult dryHigh = EvaluateJetTurbine(jet, rot, 100.0f, 10000.0f, 0.01f);
            Require(dryHigh.ThrustN < drySea.ThrustN, "Jet thrust must lapse at high altitude");

            jet.AfterburnerActive = 1.0f;
            jet.GimbalPitchDeg = 12.0f;
            const JetEvalResult abVec = EvaluateJetTurbine(jet, rot, 100.0f, 0.0f, 0.01f);
            Require(abVec.ThrustN > drySea.ThrustN * 1.4f && abVec.FuelDemand > drySea.FuelDemand * 2.0f,
                    "Afterburner must significantly boost thrust and fuel burn");
            Require(abVec.WorldForce[1] > 1000.0f, "Thrust-vectoring pitch gimbal must redirect force vertically");
        }

        // 3. CoM-shifted quadcopter mixer + AttitudeAndHoverHold stabilization.
        {
            FlightControlComputerComponent fcs{};
            fcs.Mode = static_cast<std::uint32_t>(FlightControlMode::AttitudeAndHoverHold);
            fcs.TargetPitchRad = 0.0f;
            fcs.TargetRollRad = 0.0f;
            fcs.TargetAltitudeMeters = 10.0f;
            const float angVel[3] = { 0.0f, 0.0f, 0.0f };
            StepFlightControlComputer(fcs, 0.2f, -0.15f, 8.0f, angVel, -1.0f, 0.0f, 0.0f, 0.0f, 0.5f);
            Require(fcs.OutPitchCmd < 0.0f && fcs.OutRollCmd > 0.0f && fcs.OutCollectiveCmd > 0.5f,
                    "AttitudeAndHoverHold must counter tilt and low altitude");

            MultirotorMixerInput rotors[4] = {
                { { -1.0f, 0.0f,  1.0f },  1.0f }, // FL
                { {  1.0f, 0.0f,  1.0f }, -1.0f }, // FR
                { { -1.0f, 0.0f, -1.0f }, -1.0f }, // RL
                { {  1.0f, 0.0f, -1.0f },  1.0f }, // RR
            };
            const float shiftedCom[3] = { 0.0f, 0.0f, 0.25f }; // Forward-heavy CoM
            float thr[4]{};
            ComputeMultirotorMixer(rotors, 4u, shiftedCom, 0.5f, 0.0f, 0.0f, 0.0f, thr);
            Require(thr[0] > thr[2] && thr[1] > thr[3],
                    "CoM-aware mixer must allocate higher thrust to rotors closer to shifted forward CoM");

            // M22 AeroFidelityTier LOD check.
            Require(ResolveAeroStripCountForTier(8u, AeroFidelityTier::Full) == 8u &&
                    ResolveAeroStripCountForTier(8u, AeroFidelityTier::Near) == 2u &&
                    ResolveAeroStripCountForTier(8u, AeroFidelityTier::Far) == 1u,
                    "AeroFidelityTier strip scaling mismatch");
        }

        // 4. 50-aircraft steady-state benchmark (120 frames, 0 heap allocs).
        {
            static constexpr std::uint32_t kCount = 50u;
            static constexpr std::uint32_t kFrames = 120u;
            AeroWingModuleComponent wings[kCount]{};
            AeroPropellerModuleComponent props[kCount]{};
            FlightControlComputerComponent fcsList[kCount]{};
            for (std::uint32_t i = 0u; i < kCount; ++i) {
                wings[i].StripCount = 4u;
                wings[i].SpanMeters = 8.0f;
                wings[i].RootChordMeters = 1.5f;
                wings[i].TipChordMeters = 1.1f;
                wings[i].IncidenceDeg = 3.0f;
                props[i].TargetRpm = 2400.0f;
                props[i].CurrentRpm = 2400.0f;
                fcsList[i].Mode = static_cast<std::uint32_t>(FlightControlMode::RateDampingSAS);
            }
            const float pos[3] = { 0.0f, 300.0f, 0.0f };
            const float rot[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
            const float vel[3] = { 0.0f, 0.0f, 55.0f };
            const float ang[3] = { 0.02f, -0.01f, 0.03f };
            const float com[3] = { 0.0f, 0.0f, 0.0f };

            // Warm-up.
            for (std::uint32_t i = 0u; i < kCount; ++i) {
                (void)EvaluateWingStrips(wings[i], pos, rot, vel, ang, com, 300.0f, nullptr, 0u, 0u);
                (void)EvaluateAeroPropeller(props[i], 55.0f, 300.0f, 1.0f / 60.0f);
                StepFlightControlComputer(fcsList[i], 0.01f, 0.0f, 300.0f, ang, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f);
            }

            g_Allocs.store(0u, std::memory_order_relaxed);
            g_TrackAllocs.store(true, std::memory_order_relaxed);
            const auto t0 = std::chrono::steady_clock::now();
            volatile float sink = 0.0f;
            for (std::uint32_t f = 0u; f < kFrames; ++f) {
                for (std::uint32_t i = 0u; i < kCount; ++i) {
                    const WingPanelEvalResult wr = EvaluateWingStrips(wings[i], pos, rot, vel, ang, com, 300.0f, nullptr, 0u, 0u);
                    const PropellerEvalResult pr = EvaluateAeroPropeller(props[i], 55.0f, 300.0f, 1.0f / 60.0f);
                    StepFlightControlComputer(fcsList[i], 0.01f, 0.0f, 300.0f, ang, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f);
                    sink = sink + wr.TotalLiftN + pr.ThrustN + fcsList[i].OutPitchCmd;
                }
            }
            const auto t1 = std::chrono::steady_clock::now();
            g_TrackAllocs.store(false, std::memory_order_relaxed);
            const std::uint64_t allocs = g_Allocs.load(std::memory_order_relaxed);
            const double msPerStep = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(kFrames);
            std::cout << "[BENCH] 50-aircraft aero step (120 frames): " << msPerStep << " ms/step, allocs=" << allocs << std::endl;
            Require(allocs == 0u, "50-aircraft aero step must perform zero heap allocations");
        }

        std::cout << "KiteM67PropulsionAndFCSTests PASS" << std::endl;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 0;
    } catch (const TestFail& f) {
        std::cerr << "FAIL: " << f.Message << std::endl;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 1;
    }
}
