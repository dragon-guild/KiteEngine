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

#include <KiteWeather/WeatherRuntimeExports.hpp>
#include "WeatherRuntimeInternal.hpp"

#include <algorithm>
#include <cmath>

extern "C" {

bool KiteWeather_GetTelemetry(std::uint64_t sceneId, KiteWeather::WeatherRuntimeTelemetry* outTelemetry) {
    using namespace KiteWeather::Runtime;
    if (!outTelemetry) return false;
    *outTelemetry = {};
    outTelemetry->ActiveSceneId = sceneId;
    for (const auto& [k, v] : Controllers) { if (v && (sceneId == 0u || v->SceneId == sceneId)) ++outTelemetry->ControllerCount; }
    for (const auto& [k, v] : Volumes) { if (v && (sceneId == 0u || v->SceneId == sceneId)) ++outTelemetry->VolumeCount; }
    for (const auto& [k, v] : LightningEmitters) { if (v && (sceneId == 0u || v->SceneId == sceneId)) ++outTelemetry->LightningEmitterCount; }
    outTelemetry->LightningStrikesTriggered = TotalLightningStrikes;
    WeatherControllerData* ctrl = (sceneId != 0u) ? FindPrimaryController(sceneId) : (!Controllers.empty() ? Controllers.begin()->second : nullptr);
    if (ctrl) {
        outTelemetry->ActiveSceneId = ctrl->SceneId;
        outTelemetry->GlobalSnapshot = ctrl->Snapshot;
        outTelemetry->Valid = 1u;
    }
    return outTelemetry->Valid != 0u;
}

bool KiteWeather_SetTimeOfDay(std::uint64_t sceneId, float hours) {
    using namespace KiteWeather::Runtime;
    WeatherControllerData* ctrl = FindPrimaryController(sceneId);
    if (!ctrl || !std::isfinite(hours)) return false;
    ctrl->TimeOfDayHours = std::fmod(hours, 24.0f);
    if (ctrl->TimeOfDayHours < 0.0f) ctrl->TimeOfDayHours += 24.0f;
    StepController(*ctrl, 0.0f);
    PushControllerToEngine(*ctrl, true, false);
    return true;
}

bool KiteWeather_SetPreset(std::uint64_t sceneId, std::uint32_t presetIndex, float transitionSeconds) {
    using namespace KiteWeather::Runtime;
    WeatherControllerData* ctrl = FindPrimaryController(sceneId);
    if (!ctrl || presetIndex >= KiteWeather::kPresetCount) return false;
    ctrl->TargetPreset = static_cast<KiteWeather::PresetKind>(presetIndex);
    ctrl->TransitionSeconds = std::max(0.01f, transitionSeconds);
    if (transitionSeconds <= 0.01f) {
        ctrl->ActivePreset = ctrl->TargetPreset;
        ctrl->BlendAlpha = 1.0f;
    } else {
        ctrl->BlendAlpha = 0.0f;
    }
    StepController(*ctrl, 0.0f);
    PushControllerToEngine(*ctrl, true, false);
    return true;
}

bool KiteWeather_SetTimeScale(std::uint64_t sceneId, float timeScale) {
    using namespace KiteWeather::Runtime;
    WeatherControllerData* ctrl = FindPrimaryController(sceneId);
    if (!ctrl || !std::isfinite(timeScale)) return false;
    ctrl->TimeScale = std::max(0.0f, timeScale);
    return true;
}

bool KiteWeather_SetLatitude(std::uint64_t sceneId, float latitudeDeg) {
    using namespace KiteWeather::Runtime;
    WeatherControllerData* ctrl = FindPrimaryController(sceneId);
    if (!ctrl || !std::isfinite(latitudeDeg)) return false;
    ctrl->LatitudeDeg = std::clamp(latitudeDeg, -89.0f, 89.0f);
    EvaluateSunMoon(ctrl->TimeOfDayHours, ctrl->LatitudeDeg, ctrl->DayOfYear, ctrl->Snapshot);
    PushControllerToEngine(*ctrl, false, false);
    return true;
}

bool KiteWeather_SetForecastMode(std::uint64_t sceneId, std::uint32_t mode) {
    using namespace KiteWeather::Runtime;
    WeatherControllerData* ctrl = FindPrimaryController(sceneId);
    if (!ctrl || mode > 2u) return false;
    ctrl->Mode = static_cast<KiteWeather::ForecastMode>(mode);
    return true;
}

bool KiteWeather_TriggerLightning(std::uint64_t sceneId) {
    using namespace KiteWeather::Runtime;
    const LightningEmitterData* emitter = nullptr;
    for (const auto& [k, l] : LightningEmitters) {
        if (l && l->SceneId == sceneId && l->Enabled) { emitter = l; break; }
    }
    TriggerLightningStrike(sceneId, emitter);
    return true;
}

std::uint32_t KiteWeather_GetVolumes(std::uint64_t sceneId, KiteWeather::WeatherVolumeInfo* outVolumes, std::uint32_t maxCount) {
    using namespace KiteWeather::Runtime;
    std::uint32_t written = 0u;
    for (const auto& [k, v] : Volumes) {
        if (!v || (sceneId != 0u && v->SceneId != sceneId)) continue;
        if (outVolumes && written < maxCount) {
            auto& info = outVolumes[written];
            info.SceneId = v->SceneId;
            info.EntityId = v->EntityId;
            info.Shape = v->Shape;
            info.Center[0] = v->CachedCenter[0];
            info.Center[1] = v->CachedCenter[1];
            info.Center[2] = v->CachedCenter[2];
            info.HalfExtents[0] = v->HalfExtents[0];
            info.HalfExtents[1] = v->HalfExtents[1];
            info.HalfExtents[2] = v->HalfExtents[2];
            info.Radius = v->Radius;
            info.FadeDistance = v->FadeDistance;
            info.Priority = v->Priority;
            info.ShelterMode = v->ShelterMode;
            info.OcclusionFactor = v->OcclusionFactor;
            info.HasPresetOverride = v->HasPresetOverride;
            info.OverridePreset = v->OverridePreset;
        }
        ++written;
    }
    return written;
}

bool KiteWeather_IsDebugOverlayEnabled() { return KiteWeather::Runtime::DebugOverlayEnabled; }
void KiteWeather_SetDebugOverlayEnabled(bool enabled) { KiteWeather::Runtime::DebugOverlayEnabled = enabled; }

} // extern "C"
