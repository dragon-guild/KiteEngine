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

#include "WeatherRuntimeInternal.hpp"

#include <algorithm>
#include <cmath>

namespace KiteWeather::Runtime {
namespace {

constexpr float kSpeedOfSoundMps = 343.0f;
constexpr float kTwoPi = 6.28318530717958647692f;

} // namespace

void TriggerLightningStrike(std::uint64_t sceneId, const LightningEmitterData* emitterOpt) {
    WeatherControllerData* ctrl = FindPrimaryController(sceneId);
    const float intensity = emitterOpt ? std::max(0.1f, emitterOpt->FlashIntensity) : 3.5f;
    const float decaySec = emitterOpt ? std::max(0.05f, emitterOpt->FlashDecaySec) : 0.35f;
    const float minDist = emitterOpt ? std::max(10.0f, emitterOpt->MinDistanceMeters) : 120.0f;
    const float maxDist = emitterOpt ? std::max(minDist, emitterOpt->MaxDistanceMeters) : 900.0f;

    std::uint32_t seed = emitterOpt ? emitterOpt->RngState : (TotalLightningStrikes * 7919u + 1337u);
    const float dist = minDist + (maxDist - minDist) * NextRand01(seed);
    const float angle = kTwoPi * NextRand01(seed);
    const float delaySec = dist / kSpeedOfSoundMps;

    if (ctrl) {
        ctrl->LightningFlash = std::max(ctrl->LightningFlash, intensity);
        ctrl->Snapshot.LightningFlash = ctrl->LightningFlash;
    }
    ++TotalLightningStrikes;

    if (EnvService && Owner != 0u && sceneId != 0u &&
        EnvService->StructSize >= sizeof(Kite::SDK::EnvironmentService)) {
        if (EnvService->TriggerLightningFlash) {
            Kite::SDK::WeatherLightningFlashPOD flash{};
            flash.StructSize = sizeof(flash);
            flash.Version = Kite::SDK::Version;
            flash.Intensity = intensity;
            flash.DecaySeconds = decaySec;
            (void)EnvService->TriggerLightningFlash(EnvService->User, Owner, sceneId, &flash);
        }
        const std::string thunderCue =
            (emitterOpt && !emitterOpt->ThunderSoundCuePath.empty())
                ? emitterOpt->ThunderSoundCuePath
                : (ctrl ? ctrl->ThunderSoundCuePath : std::string{});
        if (!thunderCue.empty() && EnvService->PlayWeatherSoundCue) {
            Kite::SDK::WeatherSoundCueRequestPOD req{};
            req.StructSize = sizeof(req);
            req.Version = Kite::SDK::Version;
            req.SoundCuePath = thunderCue.c_str();
            req.WorldPosition[0] = std::cos(angle) * dist;
            req.WorldPosition[1] = 25.0f;
            req.WorldPosition[2] = std::sin(angle) * dist;
            req.Gain = 1.0f;
            req.DelaySeconds = delaySec;
            req.Spatialized = 1u;
            (void)EnvService->PlayWeatherSoundCue(EnvService->User, Owner, sceneId, &req);
        }
    }

    if (ctrl) {
        PushControllerToEngine(*ctrl, true, true);
    }
}

void StepLightningEmitter(LightningEmitterData& emitter, float dt) {
    if (!emitter.Enabled || dt <= 0.0f) return;
    if (emitter.PendingManualStrike) {
        emitter.PendingManualStrike = 0u;
        TriggerLightningStrike(emitter.SceneId, &emitter);
        return;
    }
    const WeatherControllerData* ctrl = FindPrimaryController(emitter.SceneId);
    const float prob = ctrl ? ctrl->Snapshot.LightningProbability : 0.0f;
    if (prob <= 1e-3f) return;

    emitter.TimerSec -= dt;
    if (emitter.TimerSec <= 0.0f) {
        const float minI = std::max(0.5f, emitter.MinIntervalSec);
        const float maxI = std::max(minI, emitter.MaxIntervalSec);
        emitter.TimerSec = minI + (maxI - minI) * NextRand01(emitter.RngState);
        if (NextRand01(emitter.RngState) <= prob) {
            TriggerLightningStrike(emitter.SceneId, &emitter);
        }
    }
}

} // namespace KiteWeather::Runtime
