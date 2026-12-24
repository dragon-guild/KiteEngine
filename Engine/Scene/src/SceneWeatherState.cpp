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

#include <Kite/SceneWeatherState.hpp>
#include <Kite/MaterialParameterCollection.hpp>

#include <algorithm>
#include <cmath>

namespace Kite {
namespace {

    template <typename T>
    void UpsertByOwner(std::vector<T>& vec, const T& item) {
        for (auto& existing : vec) {
            if (existing.OwnerId == item.OwnerId) {
                existing = item;
                return;
            }
        }
        vec.push_back(item);
    }

    template <typename T>
    void EraseByOwner(std::vector<T>& vec, uint64_t ownerId) {
        std::erase_if(vec, [ownerId](const T& item) { return item.OwnerId == ownerId; });
    }

    template <typename T>
    const T* FindLastEnabled(const std::vector<T>& vec) noexcept {
        for (auto it = vec.rbegin(); it != vec.rend(); ++it) {
            if (it->Enabled) return &(*it);
        }
        return nullptr;
    }

} // namespace

    void SceneWeatherState::SetSkyAndSunOverride(const WeatherSkyAndSunOverride& ov) {
        if (!ov.Enabled) { EraseByOwner(m_SkyOverrides, ov.OwnerId); return; }
        UpsertByOwner(m_SkyOverrides, ov);
    }

    void SceneWeatherState::SetCloudOverride(const WeatherCloudOverride& ov) {
        if (!ov.Enabled) { EraseByOwner(m_CloudOverrides, ov.OwnerId); return; }
        UpsertByOwner(m_CloudOverrides, ov);
    }

    void SceneWeatherState::SetFogOverride(const WeatherFogOverride& ov) {
        if (!ov.Enabled) { EraseByOwner(m_FogOverrides, ov.OwnerId); return; }
        UpsertByOwner(m_FogOverrides, ov);
    }

    void SceneWeatherState::SetMaterialParams(const WeatherMaterialParams& ov) {
        if (!ov.Enabled) { EraseByOwner(m_MaterialOverrides, ov.OwnerId); return; }
        UpsertByOwner(m_MaterialOverrides, ov);
    }

    void SceneWeatherState::SetPrecipitationState(const WeatherPrecipitationState& ov) {
        if (!ov.Enabled) { EraseByOwner(m_PrecipitationOverrides, ov.OwnerId); return; }
        UpsertByOwner(m_PrecipitationOverrides, ov);
    }

    void SceneWeatherState::SetAudioState(const WeatherAudioState& ov) {
        if (!ov.Enabled) { EraseByOwner(m_AudioOverrides, ov.OwnerId); return; }
        UpsertByOwner(m_AudioOverrides, ov);
    }

    void SceneWeatherState::TriggerLightningFlash(uint64_t ownerId, float intensity, float decaySeconds) {
        if (!std::isfinite(intensity) || intensity <= 0.0f) return;
        m_LightningOwnerId = ownerId;
        m_LightningFlash = std::max(m_LightningFlash, intensity);
        const float dur = (std::isfinite(decaySeconds) && decaySeconds > 0.02f) ? decaySeconds : 0.25f;
        m_LightningDecayRate = 4.0f / dur;
    }

    void SceneWeatherState::QueueSoundCue(const PendingWeatherSoundCue& cue) {
        if (cue.SoundCuePath.empty()) return;
        if (m_PendingCues.size() >= 64u) {
            m_PendingCues.erase(m_PendingCues.begin());
        }
        m_PendingCues.push_back(cue);
    }

    void SceneWeatherState::ClearOwner(uint64_t ownerId) {
        EraseByOwner(m_SkyOverrides, ownerId);
        EraseByOwner(m_CloudOverrides, ownerId);
        EraseByOwner(m_FogOverrides, ownerId);
        EraseByOwner(m_MaterialOverrides, ownerId);
        EraseByOwner(m_PrecipitationOverrides, ownerId);
        EraseByOwner(m_AudioOverrides, ownerId);
        EraseByOwner(m_PendingCues, ownerId);
        if (m_LightningOwnerId == ownerId) {
            m_LightningFlash = 0.0f;
            m_LightningOwnerId = 0u;
        }
    }

    void SceneWeatherState::ClearAll() {
        m_SkyOverrides.clear();
        m_CloudOverrides.clear();
        m_FogOverrides.clear();
        m_MaterialOverrides.clear();
        m_PrecipitationOverrides.clear();
        m_AudioOverrides.clear();
        m_PendingCues.clear();
        m_LightningFlash = 0.0f;
        m_LightningOwnerId = 0u;
    }

    void SceneWeatherState::Step(float dt) {
        if (!std::isfinite(dt) || dt <= 0.0f) return;
        if (m_LightningFlash > 0.0f) {
            m_LightningFlash *= std::exp(-m_LightningDecayRate * dt);
            if (m_LightningFlash < 1e-4f) {
                m_LightningFlash = 0.0f;
            }
        }
        for (auto& cue : m_PendingCues) {
            cue.DelayRemainingSec -= dt;
        }
    }

    void SceneWeatherState::PopReadySoundCues(std::vector<PendingWeatherSoundCue>& outReady) {
        outReady.clear();
        for (auto it = m_PendingCues.begin(); it != m_PendingCues.end();) {
            if (it->DelayRemainingSec <= 0.0f) {
                outReady.push_back(std::move(*it));
                it = m_PendingCues.erase(it);
            } else {
                ++it;
            }
        }
    }

    void SceneWeatherState::SyncToMaterialCollection() const {
        const WeatherMaterialParams* mp = GetActiveMaterialParams();
        if (!mp && m_LightningFlash <= 0.0f) {
            return;
        }
        auto& reg = MaterialParameterCollectionRegistry::Get();
        if (!reg.EnsureBuiltinWeatherCollection()) {
            return;
        }
        const char* key = MaterialParameterCollectionRegistry::kBuiltinWeatherCollectionKey;
        if (mp) {
            reg.SetScalar(key, "Wetness", std::clamp(mp->Wetness, 0.0f, 1.0f));
            reg.SetScalar(key, "PuddleAmount", std::clamp(mp->PuddleAmount, 0.0f, 1.0f));
            reg.SetScalar(key, "SnowCoverage", std::clamp(mp->SnowCoverage, 0.0f, 1.0f));
            reg.SetScalar(key, "RainRippleStrength", std::clamp(mp->RainRippleStrength, 0.0f, 1.0f));
            reg.SetScalar(key, "RainIntensity", std::clamp(mp->RainIntensity, 0.0f, 1.0f));
            reg.SetScalar(key, "WindSpeed", std::max(0.0f, mp->WindSpeed));
            reg.SetVector(key, "WeatherTint", mp->WeatherTint);
        }
        reg.SetScalar(key, "LightningFlash", std::max(0.0f, m_LightningFlash));
    }

    const WeatherSkyAndSunOverride* SceneWeatherState::GetActiveSkyAndSun() const noexcept {
        return FindLastEnabled(m_SkyOverrides);
    }

    const WeatherCloudOverride* SceneWeatherState::GetActiveCloud() const noexcept {
        return FindLastEnabled(m_CloudOverrides);
    }

    const WeatherFogOverride* SceneWeatherState::GetActiveFog() const noexcept {
        return FindLastEnabled(m_FogOverrides);
    }

    const WeatherMaterialParams* SceneWeatherState::GetActiveMaterialParams() const noexcept {
        return FindLastEnabled(m_MaterialOverrides);
    }

    const WeatherPrecipitationState* SceneWeatherState::GetActivePrecipitation() const noexcept {
        return FindLastEnabled(m_PrecipitationOverrides);
    }

    const WeatherAudioState* SceneWeatherState::GetActiveAudio() const noexcept {
        return FindLastEnabled(m_AudioOverrides);
    }

} // namespace Kite
