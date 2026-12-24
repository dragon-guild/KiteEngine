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

#include <Kite/AssetTypes.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/MaterialParameterCollection.hpp>
#include <Kite/SDK/Environment.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneWeatherState.hpp>
#include <Kite/WeatherProfile.hpp>

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace {

    int g_Failures = 0;

    bool Check(bool cond, const std::string& msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
            ++g_Failures;
            return false;
        }
        return true;
    }

    bool ApproxEq(float a, float b, float eps = 1e-4f) {
        return std::fabs(a - b) <= eps;
    }

    void TestWeatherProfileTextAndBinaryRoundTrip() {
        using namespace Kite;
        Check(AssetTypeFromString("WeatherProfile") == AssetType::WeatherProfile, "AssetTypeFromString WeatherProfile");
        Check(AssetDSL::StringToAssetKind("WeatherProfile") == AssetKind::WeatherProfile, "AssetDSL StringToAssetKind WeatherProfile");

        WeatherProfileData src = WeatherProfilePresets::CreatePreset(WeatherPresetKind::Storm);
        src.Name = "CoastalStorm";
        src.RainSoundCuePath = "audio/SC_Rain.kiteasset";
        src.WindSoundCuePath = "audio/SC_Wind.kiteasset";
        src.ThunderSoundCuePath = "audio/SC_Thunder.kiteasset";
        src.PrecipitationVfxPath = "vfx/Rain.kiteasset";

        std::string err;
        const std::string text = WeatherProfileCodec::SerializeText(src);
        WeatherProfileData fromText{};
        Check(WeatherProfileCodec::ParseText(text, fromText, &err), "ParseText failed: " + err);
        Check(fromText.Name == src.Name, "Text round-trip name");
        Check(fromText.Preset == WeatherPresetKind::Storm, "Text round-trip preset");
        Check(ApproxEq(fromText.RainIntensity, src.RainIntensity), "Text round-trip rainIntensity");
        Check(ApproxEq(fromText.WindBaseSpeed, src.WindBaseSpeed), "Text round-trip windBaseSpeed");
        Check(fromText.ThunderSoundCuePath == src.ThunderSoundCuePath, "Text round-trip thunder cue");

        std::vector<u8> bin;
        Check(WeatherProfileCodec::EncodeBinary(src, bin, &err), "EncodeBinary failed: " + err);
        Check(bin.size() >= 12u && bin[0] == 'K' && bin[1] == 'T' && bin[2] == 'D' && bin[3] == 'C' &&
                  bin[8] == 'W' && bin[9] == 'T' && bin[10] == 'H' && bin[11] == 'R',
              "Binary header must be KTDC WTHR");

        WeatherProfileData fromBin{};
        Check(WeatherProfileCodec::DecodeBinary(bin.data(), bin.size(), fromBin, &err), "DecodeBinary failed: " + err);
        Check(fromBin.Name == src.Name, "Binary round-trip name");
        Check(fromBin.Preset == src.Preset, "Binary round-trip preset");
        Check(ApproxEq(fromBin.CloudDensity, src.CloudDensity), "Binary round-trip cloudDensity");
        Check(ApproxEq(fromBin.LightningMaxIntervalSec, src.LightningMaxIntervalSec), "Binary round-trip lightning max");
        Check(fromBin.PrecipitationVfxPath == src.PrecipitationVfxPath, "Binary round-trip vfx path");

        // Validator negative checks
        WeatherProfileData bad = src;
        bad.CloudDensity = -0.1f;
        Check(!WeatherProfileCodec::Validate(bad, &err), "Negative cloudDensity must fail validation");
        bad = src;
        bad.RainIntensity = 1.5f;
        Check(!WeatherProfileCodec::Validate(bad, &err), "Out-of-range rainIntensity must fail validation");
        bad = src;
        bad.LightningMinIntervalSec = 12.0f;
        bad.LightningMaxIntervalSec = 4.0f;
        Check(!WeatherProfileCodec::Validate(bad, &err), "Inverted lightning interval must fail validation");
    }

    void TestAstronomicalSolverAndPresetBlending() {
        using namespace Kite;
        const WeatherAstroSample noon = WeatherAstronomicalSolver::EvaluateSunAndMoon(12.0f, 35.0f, 172u);
        const WeatherAstroSample midnight = WeatherAstronomicalSolver::EvaluateSunAndMoon(0.0f, 35.0f, 172u);
        const WeatherAstroSample wrapped = WeatherAstronomicalSolver::EvaluateSunAndMoon(36.0f, 35.0f, 172u);

        Check(noon.SunElevationDeg > 50.0f && !noon.IsNight, "Noon sun must be high and daytime");
        Check(noon.SunIntensityScale > 0.9f, "Noon sun intensity high");
        Check(midnight.SunElevationDeg < -10.0f && midnight.IsNight, "Midnight sun must be below horizon");
        Check(midnight.MoonElevationDeg > 10.0f && midnight.MoonIntensityScale > 0.0f, "Midnight moon must illuminate");
        Check(ApproxEq(noon.SunElevationDeg, wrapped.SunElevationDeg, 1e-3f), "24h wraparound continuity");

        // Smoothstep continuity check across full 24h day.
        float prevEl = WeatherAstronomicalSolver::EvaluateSunAndMoon(0.0f, 35.0f, 172u).SunElevationDeg;
        for (int i = 1; i <= 96; ++i) {
            const float h = static_cast<float>(i) * 0.25f;
            const WeatherAstroSample s = WeatherAstronomicalSolver::EvaluateSunAndMoon(h, 35.0f, 172u);
            Check(std::isfinite(s.SunElevationDeg) && std::isfinite(s.SunAzimuthDeg), "Astro sample finite");
            Check(std::fabs(s.SunElevationDeg - prevEl) < 8.0f, "Astro elevation continuous step");
            prevEl = s.SunElevationDeg;
        }

        // All 8 presets valid & blending deterministic.
        for (uint32_t i = 0; i < kWeatherPresetCount; ++i) {
            const auto p = WeatherProfilePresets::CreatePreset(static_cast<WeatherPresetKind>(i));
            std::string err;
            Check(WeatherProfileCodec::Validate(p, &err), std::string("Preset invalid: ") + p.Name + " " + err);
        }

        const auto clearP = WeatherProfilePresets::CreatePreset(WeatherPresetKind::Clear);
        const auto stormP = WeatherProfilePresets::CreatePreset(WeatherPresetKind::Storm);
        const auto mid = WeatherProfilePresets::BlendWeatherProfiles(clearP, stormP, 0.5f);
        Check(mid.RainIntensity > 0.4f && mid.RainIntensity < 0.6f, "Mid blend rainIntensity");
        Check(mid.WindBaseSpeed > clearP.WindBaseSpeed && mid.WindBaseSpeed < stormP.WindBaseSpeed, "Mid blend wind");
    }

    void TestSceneWeatherStateAndMpcPacking() {
        using namespace Kite;
        auto& reg = MaterialParameterCollectionRegistry::Get();
        reg.Clear();
        Check(reg.EnsureBuiltinWeatherCollection(), "EnsureBuiltinWeatherCollection must succeed");
        uint32_t slot = 99u, idx = 99u;
        Check(reg.ResolveParameter(MaterialParameterCollectionRegistry::kBuiltinWeatherCollectionKey,
                                   "Wetness", false, slot, idx),
              "Resolve MPC_Weather Wetness");
        Check(slot == MaterialParameterCollectionRegistry::kBuiltinWeatherCollectionSlot, "MPC_Weather must occupy slot 3");

        Scene scene;
        auto& ws = scene.GetWeatherState();

        WeatherSkyAndSunOverride sky{};
        sky.OwnerId = 100u; sky.Enabled = true; sky.SunAzimuthDeg = 120.0f; sky.SunElevationDeg = 22.0f;
        sky.AtmosphericWeatherTurbidity = 2.1f;
        ws.SetSkyAndSunOverride(sky);

        WeatherMaterialParams mp{};
        mp.OwnerId = 100u; mp.Enabled = true; mp.Wetness = 0.85f; mp.PuddleAmount = 0.55f;
        mp.SnowCoverage = 0.15f; mp.RainIntensity = 0.7f; mp.WindSpeed = 9.0f;
        ws.SetMaterialParams(mp);

        ws.TriggerLightningFlash(100u, 3.0f, 0.5f);
        ws.QueueSoundCue({ 100u, "audio/SC_Thunder.kiteasset", { 10.0f, 0.0f, 0.0f }, 1.0f, 0.25f, true });

        ws.SyncToMaterialCollection();
        Check(ApproxEq(reg.GetScalar(MaterialParameterCollectionRegistry::kBuiltinWeatherCollectionKey, "Wetness").value_or(-1.0f), 0.85f),
              "MPC_Weather Wetness synced");
        Check(ApproxEq(reg.GetScalar(MaterialParameterCollectionRegistry::kBuiltinWeatherCollectionKey, "LightningFlash").value_or(-1.0f), 3.0f),
              "MPC_Weather LightningFlash synced");

        std::vector<PendingWeatherSoundCue> ready;
        ws.Step(0.15f);
        ws.PopReadySoundCues(ready);
        Check(ready.empty(), "Delayed thunder must not fire early");
        Check(ws.GetLightningFlashIntensity() > 0.0f && ws.GetLightningFlashIntensity() < 3.0f, "Lightning decays smoothly");

        ws.Step(0.15f);
        ws.PopReadySoundCues(ready);
        Check(ready.size() == 1u && ready[0].SoundCuePath == "audio/SC_Thunder.kiteasset", "Delayed thunder fires on time");

        // Owner isolation teardown.
        ws.ClearOwner(999u);
        Check(ws.GetActiveSkyAndSun() != nullptr, "Clearing unrelated owner preserves weather override");
        ws.ClearOwner(100u);
        Check(ws.GetActiveSkyAndSun() == nullptr, "Clearing owning plugin removes sky override");
        Check(ws.GetActiveMaterialParams() == nullptr, "Clearing owning plugin removes material override");
        Check(ws.GetLightningFlashIntensity() == 0.0f, "Clearing owning plugin clears lightning flash");

        // EnvironmentService v2 ABI prefix layout invariant.
        static_assert(Kite::SDK::kEnvironmentServiceV1Size < sizeof(Kite::SDK::EnvironmentService),
                      "EnvironmentService v2 must append fields after v1 prefix");
    }

} // namespace

int main() {
    std::cout << "[M62] Running KiteM62WeatherCoreTests...\n";
    TestWeatherProfileTextAndBinaryRoundTrip();
    TestAstronomicalSolverAndPresetBlending();
    TestSceneWeatherStateAndMpcPacking();
    if (Kite::JobSystem::IsInitialized()) {
        Kite::JobSystem::Shutdown();
    }
    if (g_Failures != 0) {
        std::cerr << "[M62] KiteM62WeatherCoreTests FAILED (" << g_Failures << " failures)\n";
        return 1;
    }
    std::cout << "[M62] KiteM62WeatherCoreTests PASS\n";
    return 0;
}
