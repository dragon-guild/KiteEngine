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

#include <Kite/AirfoilProfile.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/PluginSDK.hpp>

#include "KiteVehicle/VehicleAeroTypes.hpp"
#include "KiteVehicle/VehicleAeroWing.hpp"

#include <cmath>
#include <cstdint>
#include <filesystem>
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

std::uint32_t g_WindCalls = 0u;
float g_MockWind[3] = { 0.0f, 0.0f, 0.0f };

std::uint32_t MockBatchSampleWind(void*, std::uint64_t, std::uint64_t,
                                  const float*, float* outVelocitiesXYZ,
                                  std::uint32_t count, std::uint32_t) {
    ++g_WindCalls;
    for (std::uint32_t i = 0u; i < count; ++i) {
        outVelocitiesXYZ[i * 3u + 0u] = g_MockWind[0];
        outVelocitiesXYZ[i * 3u + 1u] = g_MockWind[1];
        outVelocitiesXYZ[i * 3u + 2u] = g_MockWind[2];
    }
    return count;
}

} // namespace

int main() {
    Log::Init();
    try {
        // 1. AirfoilProfileCodec text + KTDC AFOL binary round-trips for all 5 presets.
        const char* presets[] = { "NACA_0012", "NACA_2412", "Clark_Y", "Delta_Supersonic", "Rotor_NACA_23012" };
        for (const char* name : presets) {
            AirfoilProfileData src{};
            Require(AirfoilProfileCodec::CreateCanonicalPreset(name, src), "CreateCanonicalPreset failed");
            const std::string text = AirfoilProfileCodec::SerializeText(src);
            AirfoilProfileData parsed{};
            std::string err;
            Require(AirfoilProfileCodec::ParseText(text, parsed, &err), ("ParseText failed: " + err).c_str());
            Require(parsed.Polars.size() == src.Polars.size(), "Polar count mismatch after text round-trip");

            std::vector<u8> bin;
            Require(AirfoilProfileCodec::EncodeBinary(src, bin, &err), ("EncodeBinary failed: " + err).c_str());
            AirfoilProfileData decoded{};
            Require(AirfoilProfileCodec::DecodeBinary(bin.data(), bin.size(), decoded, &err),
                    ("DecodeBinary failed: " + err).c_str());
            Require(decoded.Name == src.Name && decoded.Polars.size() == src.Polars.size(),
                    "Binary round-trip mismatch");

            // Load disk preset file if present.
            const auto diskPath = std::filesystem::path(KITE_SOURCE_DIR) /
                                  "Plugins/Vehicle/Content/Airfoils" / (std::string(name) + ".kiteasset");
            AirfoilProfileData diskData{};
            Require(AirfoilProfileCodec::LoadTextFile(diskPath, diskData, &err),
                    ("LoadTextFile preset failed: " + err).c_str());

            // 360-degree continuity check across wrap seam (-180/+180).
            float clNeg = 0.0f, cdNeg = 0.0f, cmNeg = 0.0f;
            float clPos = 0.0f, cdPos = 0.0f, cmPos = 0.0f;
            AirfoilProfileCodec::EvaluatePolar(decoded, -179.9f, 0.2f, 0.0f, clNeg, cdNeg, cmNeg);
            AirfoilProfileCodec::EvaluatePolar(decoded,  179.9f, 0.2f, 0.0f, clPos, cdPos, cmPos);
            Require(std::isfinite(clNeg) && std::isfinite(cdNeg) && cdNeg >= 0.0f, "Invalid -180 polar");
            Require(Near(clNeg, clPos, 0.05f) && Near(cdNeg, cdPos, 0.05f), "Wrap seam discontinuity");
        }

        // Invalid polar rejection (non-monotonic alpha).
        {
            AirfoilProfileData bad{};
            bad.Name = "Bad";
            bad.Polars = { { -180.0f, 0.0f, 0.01f, 0.0f }, { 10.0f, 0.5f, 0.02f, 0.0f }, { 5.0f, 0.2f, 0.02f, 0.0f }, { 180.0f, 0.0f, 0.01f, 0.0f } };
            std::string err;
            Require(!AirfoilProfileCodec::Validate(bad, &err), "Non-monotonic polar must be rejected");
        }

        // 2. ISA atmosphere accuracy.
        {
            const IsaAtmosphereState sea = EvaluateIsaAtmosphere(0.0f);
            const IsaAtmosphereState alt5k = EvaluateIsaAtmosphere(5000.0f);
            const IsaAtmosphereState alt15k = EvaluateIsaAtmosphere(15000.0f);
            Require(Near(sea.DensityKgM3, 1.225f, 0.005f), "Expected sea-level density ~1.225 kg/m^3");
            Require(Near(sea.SpeedOfSoundMps, 340.3f, 0.5f), "Expected sea-level speed of sound ~340.3 m/s");
            Require(alt5k.DensityKgM3 < sea.DensityKgM3 && alt15k.DensityKgM3 < alt5k.DensityKgM3,
                    "Density must decrease with altitude");
        }

        // 3. Glide ratio L/D, batched wind sampling, and rotational damping.
        {
            SDK::EnvironmentService env{};
            env.StructSize = sizeof(env);
            env.Version = SDK::Version;
            env.BatchSampleWind = &MockBatchSampleWind;

            AeroWingModuleComponent wing{};
            wing.AirfoilPreset = static_cast<std::uint32_t>(AirfoilPresetKind::NACA_2412);
            wing.StripCount = 4u;
            wing.SpanMeters = 8.0f;
            wing.RootChordMeters = 1.6f;
            wing.TipChordMeters = 1.2f;
            wing.IncidenceDeg = 4.0f;
            wing.HeightAboveGroundMeters = 100.0f;

            const float pos[3] = { 0.0f, 100.0f, 0.0f };
            const float rot[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
            const float vel[3] = { 0.0f, 0.0f, 50.0f };
            const float angZero[3] = { 0.0f, 0.0f, 0.0f };
            const float com[3] = { 0.0f, 0.0f, 0.0f };

            g_WindCalls = 0u;
            g_MockWind[0] = 0.0f; g_MockWind[1] = 0.0f; g_MockWind[2] = 0.0f;
            const WingPanelEvalResult freeAir = EvaluateWingStrips(wing, pos, rot, vel, angZero, com, 100.0f, &env, 1u, 7u);
            Require(g_WindCalls == 1u, "Expected single batched wind call per wing");
            Require(freeAir.TotalLiftN > 1000.0f && freeAir.TotalDragN > 10.0f, "Expected positive lift and drag");
            const float ld = freeAir.TotalLiftN / freeAir.TotalDragN;
            Require(ld > 5.0f, "Expected realistic glide ratio L/D > 5");

            // Headwind increases relative airspeed and lift.
            g_MockWind[2] = -15.0f;
            const WingPanelEvalResult headwind = EvaluateWingStrips(wing, pos, rot, vel, angZero, com, 100.0f, &env, 1u, 7u);
            Require(headwind.TotalLiftN > freeAir.TotalLiftN, "Headwind must increase lift");

            // Rotational roll rate generates opposing roll damping torque (omega x r).
            g_MockWind[2] = 0.0f;
            const float rollAngVel[3] = { 0.0f, 0.0f, 1.0f };
            const WingPanelEvalResult rolling = EvaluateWingStrips(wing, pos, rot, vel, rollAngVel, com, 100.0f, &env, 1u, 7u);
            Require(rolling.TotalTorqueAboutCoM[2] < -100.0f, "Expected opposing roll damping torque");

            // Ground Effect reduces drag when h_agl < span.
            wing.HeightAboveGroundMeters = 1.0f;
            const WingPanelEvalResult groundFx = EvaluateWingStrips(wing, pos, rot, vel, angZero, com, 1.0f, &env, 1u, 7u);
            Require(groundFx.TotalDragN < freeAir.TotalDragN, "Ground effect must reduce induced drag");
        }

        // 4. Static pitch stability (CoL behind CoM yields nose-down torque when pitched up).
        {
            AeroWingModuleComponent rearWing{};
            rearWing.AirfoilPreset = static_cast<std::uint32_t>(AirfoilPresetKind::NACA_0012);
            rearWing.StripCount = 4u;
            rearWing.SpanMeters = 6.0f;
            rearWing.RootChordMeters = 1.2f;
            rearWing.TipChordMeters = 1.2f;
            rearWing.IncidenceDeg = 0.0f;
            rearWing.LocalOffset[2] = -2.0f; // Behind CoM (-Z aft)

            const float pos[3] = { 0.0f, 200.0f, 0.0f };
            const float rot[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
            // Positive AoA: descending relative to forward motion (v_y < 0).
            const float velNoseUp[3] = { 0.0f, -6.0f, 50.0f };
            const float angZero[3] = { 0.0f, 0.0f, 0.0f };
            const float com[3] = { 0.0f, 0.0f, 0.0f };
            const WingPanelEvalResult stab = EvaluateWingStrips(rearWing, pos, rot, velNoseUp, angZero, com, 200.0f, nullptr, 0u, 0u);
            // Positive lift at -Z creates positive torque around +X (pitches nose down in right-handed +X right, +Y up, +Z fwd).
            Require(stab.TotalLiftN > 0.0f && stab.TotalTorqueAboutCoM[0] > 0.0f,
                    "Expected restoring pitch torque when CoL is aft of CoM");
        }

        // 5. Asymmetric stall & G-load wing rip check.
        {
            AeroWingModuleComponent leftWing{};
            leftWing.AirfoilPreset = static_cast<std::uint32_t>(AirfoilPresetKind::NACA_2412);
            leftWing.StripCount = 4u;
            leftWing.SpanMeters = 4.0f;
            leftWing.RootChordMeters = 1.5f;
            leftWing.TipChordMeters = 1.0f;
            leftWing.IncidenceDeg = 22.0f; // Deep stall
            leftWing.LocalOffset[0] = -2.5f;
            leftWing.BreakImpulseThreshold = 1000000.0f;

            AeroWingModuleComponent rightWing = leftWing;
            rightWing.IncidenceDeg = 6.0f; // Attached flow
            rightWing.LocalOffset[0] = 2.5f;

            const float pos[3] = { 0.0f, 200.0f, 0.0f };
            const float rot[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
            const float vel[3] = { 0.0f, 0.0f, 45.0f };
            const float angZero[3] = { 0.0f, 0.0f, 0.0f };
            const float com[3] = { 0.0f, 0.0f, 0.0f };
            const WingPanelEvalResult lRes = EvaluateWingStrips(leftWing, pos, rot, vel, angZero, com, 200.0f, nullptr, 0u, 0u);
            const WingPanelEvalResult rRes = EvaluateWingStrips(rightWing, pos, rot, vel, angZero, com, 200.0f, nullptr, 0u, 0u);
            Require(lRes.IsStalling == 1u && rRes.IsStalling == 0u, "Expected asymmetric left-wing stall");
            Require(lRes.TotalDragN > rRes.TotalDragN, "Stalled left wing must produce higher drag (yaw spin torque)");

            // Extreme speed exceeds break threshold -> G-load wing rip.
            rightWing.BreakImpulseThreshold = 5000.0f;
            const float fastVel[3] = { 0.0f, 0.0f, 180.0f };
            const WingPanelEvalResult ripRes = EvaluateWingStrips(rightWing, pos, rot, fastVel, angZero, com, 200.0f, nullptr, 0u, 0u);
            Require(ripRes.ExceededBreakLoad == 1u, "High G-load must trigger wing rip");
        }

        std::cout << "KiteM67FixedWingAerodynamicsTests PASS" << std::endl;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 0;
    } catch (const TestFail& f) {
        std::cerr << "FAIL: " << f.Message << std::endl;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 1;
    }
}
