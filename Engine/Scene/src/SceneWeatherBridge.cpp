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

#include <Kite/SceneWeatherBridge.hpp>
#include <Kite/AudioEngine.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneWeatherState.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

namespace Kite {
namespace {

    struct SceneWeatherBridgeRuntime {
        std::string LastSnapshotName;
    };

    std::unordered_map<uint64_t, SceneWeatherBridgeRuntime> g_BridgeState;

} // namespace

    ParticleEmitterConfig SceneWeatherBridge::CreateBuiltinRainEmitterConfig() {
        ParticleEmitterConfig cfg = ParticleEmitterConfig::CreateNeutral();
        cfg.Name = "Weather_Rain";
        cfg.EmissionRate = 1800.0f;
        cfg.SimulationSpace = ParticleSimulationSpace::World;
        cfg.FollowSceneWind = true;
        cfg.WindInfluence = 1.0f;
        cfg.Shape.Type = ParticleEmitterShapeType::Box;
        cfg.Shape.BoxExtents = glm::vec3(18.0f, 1.5f, 18.0f);
        cfg.Shape.Direction = glm::vec3(0.0f, -1.0f, 0.0f);
        cfg.VelocityStretch = 0.75f;
        cfg.Collision.Enabled = true;
        cfg.Collision.CollisionMode = ParticleCollisionMode::DepthBuffer;
        cfg.Collision.EnableDepthCollision = true;
        cfg.Collision.KillOnCollision = true;
        cfg.Collision.DepthThickness = 0.65f;
        return cfg;
    }

    ParticleEmitterConfig SceneWeatherBridge::CreateBuiltinSnowEmitterConfig() {
        ParticleEmitterConfig cfg = ParticleEmitterConfig::CreateNeutral();
        cfg.Name = "Weather_Snow";
        cfg.EmissionRate = 900.0f;
        cfg.SimulationSpace = ParticleSimulationSpace::World;
        cfg.FollowSceneWind = true;
        cfg.WindInfluence = 1.4f;
        cfg.Shape.Type = ParticleEmitterShapeType::Box;
        cfg.Shape.BoxExtents = glm::vec3(20.0f, 2.0f, 20.0f);
        cfg.Shape.Direction = glm::vec3(0.0f, -1.0f, 0.0f);
        cfg.CurlNoise.Enabled = true;
        cfg.Collision.Enabled = true;
        cfg.Collision.CollisionMode = ParticleCollisionMode::DepthBuffer;
        cfg.Collision.EnableDepthCollision = true;
        cfg.Collision.KillOnCollision = true;
        cfg.Collision.DepthThickness = 0.50f;
        return cfg;
    }

    WeatherPrecipitationRuntimeOutput SceneWeatherBridge::OnUpdate(Scene& scene, float dt) {
        WeatherPrecipitationRuntimeOutput out{};
        if (!std::isfinite(dt) || dt < 0.0f) return out;

        SceneWeatherState& ws = scene.GetWeatherState();
        ws.Step(dt);

        // 1. Dispatch ready delayed thunder / weather SoundCues (speed-of-sound delayed by LightningEmitter).
        std::vector<PendingWeatherSoundCue> ready;
        ws.PopReadySoundCues(ready);
        if (AudioEngine::IsInitialized()) {
            for (const auto& cue : ready) {
                if (cue.SoundCuePath.empty()) continue;
                (void)AudioEngine::PlaySoundCuePath(
                    cue.SoundCuePath, cue.Spatialized, cue.WorldPosition,
                    cue.Gain, 1.0f, nullptr, nullptr);
            }

            // 2. Apply ambience gain / indoor shelter snapshot transitions cleanly.
            if (const WeatherAudioState* au = ws.GetActiveAudio()) {
                const float ambienceGain = std::clamp(
                    std::max(au->RainGain, au->WindGain * 0.7f) * (1.0f - 0.55f * au->ShelterFactor),
                    0.0f, 1.0f);
                (void)AudioEngine::SetBusVolume("Ambience", ambienceGain);

                if (!au->AmbienceSnapshotName.empty()) {
                    auto& st = g_BridgeState[scene.GetInstanceId()];
                    if (st.LastSnapshotName != au->AmbienceSnapshotName) {
                        st.LastSnapshotName = au->AmbienceSnapshotName;
                        (void)AudioEngine::PushMixerSnapshot(au->AmbienceSnapshotName, 0.6f);
                    }
                }
            }
        }

        // 3. Compute effective shelter-attenuated precipitation spawn rates.
        if (const WeatherPrecipitationState* pr = ws.GetActivePrecipitation()) {
            const float shelter = std::clamp(pr->ShelterFactor, 0.0f, 1.0f);
            const float exposed = 1.0f - shelter;
            out.ShelterFactor = shelter;
            out.EffectiveRainRate = std::clamp(pr->RainIntensity, 0.0f, 1.0f) * exposed;
            out.EffectiveSnowRate = std::clamp(pr->SnowIntensity, 0.0f, 1.0f) * exposed;
            out.Active = (out.EffectiveRainRate > 1e-3f || out.EffectiveSnowRate > 1e-3f);
        }

        return out;
    }

    void SceneWeatherBridge::OnRuntimeStop(Scene& scene) {
        g_BridgeState.erase(scene.GetInstanceId());
    }

} // namespace Kite
