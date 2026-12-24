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

#include "PluginServicesInternal.hpp"
#include <Kite/SceneWeatherState.hpp>
#include <Kite/WindField.hpp>

#include <algorithm>
#include <cmath>

namespace Kite::PluginServicesDetail {
namespace {

    bool IsFiniteFloat4(const float* v) {
        return v && std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]) && std::isfinite(v[3]);
    }

    Scene* ValidateEnvCall(void* user, std::uint64_t owner, std::uint64_t sceneId,
                           PluginServiceSession::State*& outState,
                           SDK::EnvironmentStatus& outErr) {
        outState = static_cast<PluginServiceSession::State*>(user);
        if (!outState) { outErr = SDK::EnvironmentStatus::InactiveScope; return nullptr; }
        if (outState->Thread != std::this_thread::get_id() || JobSystem::GetActiveTaskDepth() != 0) {
            outErr = SDK::EnvironmentStatus::WrongThread;
            return nullptr;
        }
        if (!outState->Access(owner)) { outErr = SDK::EnvironmentStatus::InactiveScope; return nullptr; }
        SceneData* sd = SceneData::FindInstance(sceneId);
        if (!sd) { outErr = SDK::EnvironmentStatus::InvalidScene; return nullptr; }
        Scene* rt = sd->GetRuntimeScene();
        if (!rt) { outErr = SDK::EnvironmentStatus::NotReady; return nullptr; }
        if (!outState->EnsureOwner(owner)) { outErr = SDK::EnvironmentStatus::InactiveScope; return nullptr; }
        outErr = SDK::EnvironmentStatus::Ok;
        return rt;
    }

    void TrackWeatherScene(PluginServiceSession::State& state, std::uint64_t owner, std::uint64_t sceneId) {
        auto& scenes = state.WeatherWindOverrideScenes[owner];
        if (std::find(scenes.begin(), scenes.end(), sceneId) == scenes.end()) {
            scenes.push_back(sceneId);
        }
    }

} // namespace

void ClearOwnerWeatherOverrides(PluginServiceSession::State& state, std::uint64_t owner) {
    if (const auto ovIt = state.WeatherWindOverrideScenes.find(owner); ovIt != state.WeatherWindOverrideScenes.end()) {
        for (const std::uint64_t sceneId : ovIt->second) {
            if (SceneData* sd = SceneData::FindInstance(sceneId)) {
                if (Scene* runtimeScene = sd->GetRuntimeScene()) {
                    runtimeScene->GetWindField().ClearWeatherOverride(owner);
                    runtimeScene->GetWeatherState().ClearOwner(owner);
                }
            }
        }
    }
    const auto scenes = state.Scenes;
    for (const auto& weak : scenes) {
        if (auto scene = std::dynamic_pointer_cast<PluginScene>(weak.lock())) {
            if (Scene* runtimeScene = scene->Scene.GetRuntimeScene()) {
                runtimeScene->GetWeatherState().ClearOwner(owner);
            }
        }
    }
}

void InitEnvironmentServiceExtensions(PluginServiceSession::State& state) {
    auto& api = state.EnvironmentApi;
    api.StructSize = sizeof(SDK::EnvironmentService);

    api.SetSkyAndSunOverride = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                  const SDK::WeatherSkyAndSunOverridePOD* desc) -> SDK::EnvironmentStatus {
        PluginServiceSession::State* st = nullptr;
        SDK::EnvironmentStatus err = SDK::EnvironmentStatus::Ok;
        Scene* rt = ValidateEnvCall(user, owner, sceneId, st, err);
        if (!rt) return err;
        if (!desc || desc->StructSize != sizeof(SDK::WeatherSkyAndSunOverridePOD) || desc->Version != SDK::Version) {
            return SDK::EnvironmentStatus::InvalidArgument;
        }
        if (!std::isfinite(desc->SunAzimuthDeg) || !std::isfinite(desc->SunElevationDeg) ||
            !std::isfinite(desc->SunIntensityScale) || !std::isfinite(desc->SunTemperatureK) ||
            !std::isfinite(desc->AtmosphericWeatherTurbidity)) {
            return SDK::EnvironmentStatus::InvalidArgument;
        }
        TrackWeatherScene(*st, owner, sceneId);
        WeatherSkyAndSunOverride ov{};
        ov.OwnerId = owner;
        ov.Enabled = (desc->Enabled != 0u);
        ov.SunAzimuthDeg = desc->SunAzimuthDeg;
        ov.SunElevationDeg = desc->SunElevationDeg;
        ov.SunIntensityScale = desc->SunIntensityScale;
        ov.SunTemperatureK = desc->SunTemperatureK;
        ov.UseTemperature = (desc->UseTemperature != 0u);
        ov.AtmosphericWeatherTurbidity = desc->AtmosphericWeatherTurbidity;
        rt->GetWeatherState().SetSkyAndSunOverride(ov);
        return SDK::EnvironmentStatus::Ok;
    };

    api.SetCloudOverride = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                              const SDK::WeatherCloudOverridePOD* desc) -> SDK::EnvironmentStatus {
        PluginServiceSession::State* st = nullptr;
        SDK::EnvironmentStatus err = SDK::EnvironmentStatus::Ok;
        Scene* rt = ValidateEnvCall(user, owner, sceneId, st, err);
        if (!rt) return err;
        if (!desc || desc->StructSize != sizeof(SDK::WeatherCloudOverridePOD) || desc->Version != SDK::Version) {
            return SDK::EnvironmentStatus::InvalidArgument;
        }
        if (!std::isfinite(desc->Coverage) || !std::isfinite(desc->Density) ||
            !std::isfinite(desc->DetailErosion) || !std::isfinite(desc->WindSpeedScale)) {
            return SDK::EnvironmentStatus::InvalidArgument;
        }
        TrackWeatherScene(*st, owner, sceneId);
        WeatherCloudOverride ov{};
        ov.OwnerId = owner;
        ov.Enabled = (desc->Enabled != 0u);
        ov.Coverage = desc->Coverage;
        ov.Density = desc->Density;
        ov.DetailErosion = desc->DetailErosion;
        ov.WindSpeedScale = desc->WindSpeedScale;
        rt->GetWeatherState().SetCloudOverride(ov);
        return SDK::EnvironmentStatus::Ok;
    };

    api.SetFogOverride = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                            const SDK::WeatherFogOverridePOD* desc) -> SDK::EnvironmentStatus {
        PluginServiceSession::State* st = nullptr;
        SDK::EnvironmentStatus err = SDK::EnvironmentStatus::Ok;
        Scene* rt = ValidateEnvCall(user, owner, sceneId, st, err);
        if (!rt) return err;
        if (!desc || desc->StructSize != sizeof(SDK::WeatherFogOverridePOD) || desc->Version != SDK::Version) {
            return SDK::EnvironmentStatus::InvalidArgument;
        }
        if (!std::isfinite(desc->Density) || !std::isfinite(desc->HeightFalloff) ||
            !IsFiniteFloat3(desc->Color) || !std::isfinite(desc->Intensity)) {
            return SDK::EnvironmentStatus::InvalidArgument;
        }
        TrackWeatherScene(*st, owner, sceneId);
        WeatherFogOverride ov{};
        ov.OwnerId = owner;
        ov.Enabled = (desc->Enabled != 0u);
        ov.Density = desc->Density;
        ov.HeightFalloff = desc->HeightFalloff;
        ov.Color = glm::vec3(desc->Color[0], desc->Color[1], desc->Color[2]);
        ov.Intensity = desc->Intensity;
        rt->GetWeatherState().SetFogOverride(ov);
        return SDK::EnvironmentStatus::Ok;
    };

    api.SetWeatherMaterialParams = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                      const SDK::WeatherMaterialParamsPOD* desc) -> SDK::EnvironmentStatus {
        PluginServiceSession::State* st = nullptr;
        SDK::EnvironmentStatus err = SDK::EnvironmentStatus::Ok;
        Scene* rt = ValidateEnvCall(user, owner, sceneId, st, err);
        if (!rt) return err;
        if (!desc || desc->StructSize != sizeof(SDK::WeatherMaterialParamsPOD) || desc->Version != SDK::Version) {
            return SDK::EnvironmentStatus::InvalidArgument;
        }
        if (!std::isfinite(desc->Wetness) || !std::isfinite(desc->PuddleAmount) ||
            !std::isfinite(desc->SnowCoverage) || !std::isfinite(desc->RainRippleStrength) ||
            !std::isfinite(desc->RainIntensity) || !std::isfinite(desc->WindSpeed) ||
            !IsFiniteFloat4(desc->WeatherTint)) {
            return SDK::EnvironmentStatus::InvalidArgument;
        }
        TrackWeatherScene(*st, owner, sceneId);
        WeatherMaterialParams ov{};
        ov.OwnerId = owner;
        ov.Enabled = (desc->Enabled != 0u);
        ov.Wetness = desc->Wetness;
        ov.PuddleAmount = desc->PuddleAmount;
        ov.SnowCoverage = desc->SnowCoverage;
        ov.RainRippleStrength = desc->RainRippleStrength;
        ov.RainIntensity = desc->RainIntensity;
        ov.WindSpeed = desc->WindSpeed;
        ov.WeatherTint = glm::vec4(desc->WeatherTint[0], desc->WeatherTint[1], desc->WeatherTint[2], desc->WeatherTint[3]);
        rt->GetWeatherState().SetMaterialParams(ov);
        return SDK::EnvironmentStatus::Ok;
    };

    api.TriggerLightningFlash = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                   const SDK::WeatherLightningFlashPOD* desc) -> SDK::EnvironmentStatus {
        PluginServiceSession::State* st = nullptr;
        SDK::EnvironmentStatus err = SDK::EnvironmentStatus::Ok;
        Scene* rt = ValidateEnvCall(user, owner, sceneId, st, err);
        if (!rt) return err;
        if (!desc || desc->StructSize != sizeof(SDK::WeatherLightningFlashPOD) || desc->Version != SDK::Version) {
            return SDK::EnvironmentStatus::InvalidArgument;
        }
        if (!std::isfinite(desc->Intensity) || !std::isfinite(desc->DecaySeconds)) {
            return SDK::EnvironmentStatus::InvalidArgument;
        }
        TrackWeatherScene(*st, owner, sceneId);
        rt->GetWeatherState().TriggerLightningFlash(owner, desc->Intensity, desc->DecaySeconds);
        return SDK::EnvironmentStatus::Ok;
    };

    api.SetPrecipitationState = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                   const SDK::WeatherPrecipitationStatePOD* desc) -> SDK::EnvironmentStatus {
        PluginServiceSession::State* st = nullptr;
        SDK::EnvironmentStatus err = SDK::EnvironmentStatus::Ok;
        Scene* rt = ValidateEnvCall(user, owner, sceneId, st, err);
        if (!rt) return err;
        if (!desc || desc->StructSize != sizeof(SDK::WeatherPrecipitationStatePOD) || desc->Version != SDK::Version) {
            return SDK::EnvironmentStatus::InvalidArgument;
        }
        if (!std::isfinite(desc->RainIntensity) || !std::isfinite(desc->SnowIntensity) ||
            !std::isfinite(desc->DropletScale) || !std::isfinite(desc->ShelterFactor)) {
            return SDK::EnvironmentStatus::InvalidArgument;
        }
        TrackWeatherScene(*st, owner, sceneId);
        WeatherPrecipitationState ov{};
        ov.OwnerId = owner;
        ov.Enabled = (desc->Enabled != 0u);
        ov.RainIntensity = desc->RainIntensity;
        ov.SnowIntensity = desc->SnowIntensity;
        ov.DropletScale = desc->DropletScale;
        ov.ShelterFactor = std::clamp(desc->ShelterFactor, 0.0f, 1.0f);
        if (desc->VfxAssetPath) ov.VfxAssetPath = desc->VfxAssetPath;
        rt->GetWeatherState().SetPrecipitationState(ov);
        return SDK::EnvironmentStatus::Ok;
    };

    api.SetWeatherAudioState = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                  const SDK::WeatherAudioStatePOD* desc) -> SDK::EnvironmentStatus {
        PluginServiceSession::State* st = nullptr;
        SDK::EnvironmentStatus err = SDK::EnvironmentStatus::Ok;
        Scene* rt = ValidateEnvCall(user, owner, sceneId, st, err);
        if (!rt) return err;
        if (!desc || desc->StructSize != sizeof(SDK::WeatherAudioStatePOD) || desc->Version != SDK::Version) {
            return SDK::EnvironmentStatus::InvalidArgument;
        }
        if (!std::isfinite(desc->RainGain) || !std::isfinite(desc->WindGain) ||
            !std::isfinite(desc->ShelterFactor)) {
            return SDK::EnvironmentStatus::InvalidArgument;
        }
        TrackWeatherScene(*st, owner, sceneId);
        WeatherAudioState ov{};
        ov.OwnerId = owner;
        ov.Enabled = (desc->Enabled != 0u);
        ov.RainGain = desc->RainGain;
        ov.WindGain = desc->WindGain;
        ov.ShelterFactor = std::clamp(desc->ShelterFactor, 0.0f, 1.0f);
        if (desc->RainSoundCuePath) ov.RainSoundCuePath = desc->RainSoundCuePath;
        if (desc->WindSoundCuePath) ov.WindSoundCuePath = desc->WindSoundCuePath;
        if (desc->AmbienceSnapshotName) ov.AmbienceSnapshotName = desc->AmbienceSnapshotName;
        rt->GetWeatherState().SetAudioState(ov);
        return SDK::EnvironmentStatus::Ok;
    };

    api.PlayWeatherSoundCue = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                 const SDK::WeatherSoundCueRequestPOD* req) -> SDK::EnvironmentStatus {
        PluginServiceSession::State* st = nullptr;
        SDK::EnvironmentStatus err = SDK::EnvironmentStatus::Ok;
        Scene* rt = ValidateEnvCall(user, owner, sceneId, st, err);
        if (!rt) return err;
        if (!req || req->StructSize != sizeof(SDK::WeatherSoundCueRequestPOD) || req->Version != SDK::Version ||
            !req->SoundCuePath || req->SoundCuePath[0] == '\0') {
            return SDK::EnvironmentStatus::InvalidArgument;
        }
        if (!IsFiniteFloat3(req->WorldPosition) || !std::isfinite(req->Gain) || !std::isfinite(req->DelaySeconds)) {
            return SDK::EnvironmentStatus::InvalidArgument;
        }
        TrackWeatherScene(*st, owner, sceneId);
        PendingWeatherSoundCue cue{};
        cue.OwnerId = owner;
        cue.SoundCuePath = req->SoundCuePath;
        cue.WorldPosition = glm::vec3(req->WorldPosition[0], req->WorldPosition[1], req->WorldPosition[2]);
        cue.Gain = std::max(0.0f, req->Gain);
        cue.DelayRemainingSec = std::max(0.0f, req->DelaySeconds);
        cue.Spatialized = (req->Spatialized != 0u);
        rt->GetWeatherState().QueueSoundCue(cue);
        return SDK::EnvironmentStatus::Ok;
    };

    api.ClearAllWeatherOverrides = [](void* user, std::uint64_t owner, std::uint64_t sceneId) -> SDK::EnvironmentStatus {
        PluginServiceSession::State* st = nullptr;
        SDK::EnvironmentStatus err = SDK::EnvironmentStatus::Ok;
        Scene* rt = ValidateEnvCall(user, owner, sceneId, st, err);
        if (!rt) return err;
        rt->GetWindField().ClearWeatherOverride(owner);
        rt->GetWeatherState().ClearOwner(owner);
        if (auto it = st->WeatherWindOverrideScenes.find(owner); it != st->WeatherWindOverrideScenes.end()) {
            std::erase(it->second, sceneId);
            if (it->second.empty()) {
                st->WeatherWindOverrideScenes.erase(it);
            }
        }
        return SDK::EnvironmentStatus::Ok;
    };
}

} // namespace Kite::PluginServicesDetail
