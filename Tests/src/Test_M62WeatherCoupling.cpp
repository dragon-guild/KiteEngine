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

#include <Kite/AudioEngine.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneWeatherBridge.hpp>
#include <Kite/SceneWeatherState.hpp>
#include <Kite/ScriptableEntity.hpp>
#include <Kite/ScriptRegistry.hpp>
#include <Kite/WorldQueryRegistry.hpp>

#include <cmath>
#include <iostream>
#include <string>

static_assert(Kite::KITE_SCRIPT_ABI_VERSION == 5, "M62 must preserve KITE_SCRIPT_ABI_VERSION == 5");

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

bool ApproxEq(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

void TestPrecipitationPresetsAndShelter() {
    using namespace Kite;
    const ParticleEmitterConfig rain = SceneWeatherBridge::CreateBuiltinRainEmitterConfig();
    Check(rain.FollowSceneWind, "Rain preset must follow scene wind");
    Check(rain.Collision.Enabled && rain.Collision.EnableDepthCollision &&
              rain.Collision.CollisionMode == ParticleCollisionMode::DepthBuffer,
          "Rain preset must enable Reversed-Z depth collision");

    const ParticleEmitterConfig snow = SceneWeatherBridge::CreateBuiltinSnowEmitterConfig();
    Check(snow.FollowSceneWind && snow.CurlNoise.Enabled, "Snow preset must follow wind with curl noise");
    Check(snow.Collision.Enabled && snow.Collision.EnableDepthCollision,
          "Snow preset must enable Reversed-Z depth collision");

    Scene scene;
    WeatherPrecipitationState pr{};
    pr.OwnerId = 7u;
    pr.Enabled = true;
    pr.RainIntensity = 0.8f;
    pr.SnowIntensity = 0.0f;
    pr.ShelterFactor = 0.0f;
    scene.GetWeatherState().SetPrecipitationState(pr);

    const auto exposed = SceneWeatherBridge::OnUpdate(scene, 0.016f);
    Check(exposed.Active && ApproxEq(exposed.EffectiveRainRate, 0.8f), "Exposed rain rate = 0.8");

    pr.ShelterFactor = 1.0f;
    scene.GetWeatherState().SetPrecipitationState(pr);
    const auto sheltered = SceneWeatherBridge::OnUpdate(scene, 0.016f);
    Check(!sheltered.Active && ApproxEq(sheltered.EffectiveRainRate, 0.0f), "Fully sheltered rain rate = 0");
    SceneWeatherBridge::OnRuntimeStop(scene);
}

void TestThunderDelayAndHeadlessAudioModulation() {
    using namespace Kite;
    AudioEngineSpecification desc{};
    desc.NoDevice = true;
    desc.HeadlessSafe = true;
    AudioEngine::Init(desc);

    Scene scene;
    auto& ws = scene.GetWeatherState();

    // Queue thunder at 343m -> exactly 1.0s delay
    ws.QueueSoundCue({ 42u, "audio/SC_MissingThunderTest.kiteasset", { 343.0f, 0.0f, 0.0f }, 1.0f, 1.0f, true });
    ws.TriggerLightningFlash(42u, 4.0f, 0.4f);

    WeatherAudioState au{};
    au.OwnerId = 42u;
    au.Enabled = true;
    au.RainGain = 0.9f;
    au.WindGain = 0.5f;
    au.ShelterFactor = 0.0f;
    au.AmbienceSnapshotName = "Gameplay";
    ws.SetAudioState(au);

    SceneWeatherBridge::OnUpdate(scene, 0.5f);
    Check(ws.GetPendingSoundCueCount() == 1u, "Thunder stays queued at t=0.5s");
    Check(ApproxEq(AudioEngine::GetBusVolume("Ambience"), 0.9f, 0.05f), "Ambience bus tracks outdoor rain gain");

    au.ShelterFactor = 1.0f;
    ws.SetAudioState(au);
    SceneWeatherBridge::OnUpdate(scene, 0.6f);
    Check(ws.GetPendingSoundCueCount() == 0u, "Thunder dispatches after 1.0s speed-of-sound delay");
    Check(AudioEngine::GetBusVolume("Ambience") < 0.5f, "Ambience bus attenuates indoors");

    SceneWeatherBridge::OnRuntimeStop(scene);
    AudioEngine::Shutdown();
}

void TestWeatherBridgeAndScriptHelpers() {
    using namespace Kite;
    float timeOfDay = 12.0f;
    float wetness = 0.42f;
    float snow = 0.15f;

    WorldQueryRegistry::WeatherBridgeCallbacks cb{};
    cb.GetTimeOfDay = [&](uint64_t, float& out) { out = timeOfDay; return true; };
    cb.SetTimeOfDay = [&](uint64_t, float h) { timeOfDay = h; return true; };
    cb.SetWeatherPreset = [&](uint64_t, const char* p, float) {
        if (std::string(p) == "Storm") { wetness = 1.0f; return true; }
        return false;
    };
    cb.GetWetness = [&](uint64_t, float& out) { out = wetness; return true; };
    cb.GetSnow = [&](uint64_t, float& out) { out = snow; return true; };
    cb.QueryShelter = [&](uint64_t, const glm::vec3& pos, float& out) {
        out = (std::fabs(pos.x) < 5.0f) ? 1.0f : 0.0f;
        return true;
    };

    Check(WorldQueryRegistry::RegisterWeatherBridge(777u, cb), "RegisterWeatherBridge");
    float gotTime = 0.0f, gotWet = 0.0f, gotSnow = 0.0f;
    Check(WorldQueryRegistry::SetWeatherTimeOfDay(1u, 18.5f), "SetWeatherTimeOfDay");
    Check(WorldQueryRegistry::QueryWeatherTimeOfDay(1u, gotTime) && ApproxEq(gotTime, 18.5f), "QueryWeatherTimeOfDay");
    Check(WorldQueryRegistry::SetWeatherPreset(1u, "Storm", 2.0f), "SetWeatherPreset Storm");
    Check(WorldQueryRegistry::QueryWeatherWetness(1u, gotWet) && ApproxEq(gotWet, 1.0f), "QueryWeatherWetness");
    Check(WorldQueryRegistry::QueryWeatherSnow(1u, gotSnow) && ApproxEq(gotSnow, 0.15f), "QueryWeatherSnow");
    Check(WorldQueryRegistry::IsWeatherPositionSheltered(1u, { 1.0f, 0.0f, 0.0f }), "Inside sheltered");
    Check(!WorldQueryRegistry::IsWeatherPositionSheltered(1u, { 25.0f, 0.0f, 0.0f }), "Outside exposed");

    WorldQueryRegistry::UnregisterWeatherBridge(777u);
    Check(!WorldQueryRegistry::QueryWeatherTimeOfDay(1u, gotTime), "UnregisterWeatherBridge clears provider");
}

} // namespace

int main() {
    std::cout << "[M62] Running KiteM62WeatherCouplingTests...\n";
    TestPrecipitationPresetsAndShelter();
    TestThunderDelayAndHeadlessAudioModulation();
    TestWeatherBridgeAndScriptHelpers();
    if (Kite::JobSystem::IsInitialized()) {
        Kite::JobSystem::Shutdown();
    }
    if (g_Failures != 0) {
        std::cerr << "[M62] KiteM62WeatherCouplingTests FAILED (" << g_Failures << " failures)\n";
        return 1;
    }
    std::cout << "[M62] KiteM62WeatherCouplingTests PASS\n";
    return 0;
}
