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
#include <vector>

namespace KiteWeather::Runtime {
namespace {

float ComputeVolumeWeight(const WeatherVolumeData& vol, const float pos3[3]) noexcept {
    if (!vol.Enabled) return 0.0f;
    const float dx = pos3[0] - vol.CachedCenter[0];
    const float dy = pos3[1] - vol.CachedCenter[1];
    const float dz = pos3[2] - vol.CachedCenter[2];
    const float fade = std::max(0.0f, vol.FadeDistance);

    if (vol.Shape == VolumeShape::Sphere) {
        const float r = std::max(0.0f, vol.Radius);
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist <= r) return 1.0f;
        if (fade <= 1e-4f || dist >= r + fade) return 0.0f;
        return Smoothstep01(1.0f - (dist - r) / fade);
    }

    const float ox = std::max(0.0f, std::fabs(dx) - std::max(0.0f, vol.HalfExtents[0]));
    const float oy = std::max(0.0f, std::fabs(dy) - std::max(0.0f, vol.HalfExtents[1]));
    const float oz = std::max(0.0f, std::fabs(dz) - std::max(0.0f, vol.HalfExtents[2]));
    const float outDist = std::sqrt(ox * ox + oy * oy + oz * oz);
    if (outDist <= 0.0f) return 1.0f;
    if (fade <= 1e-4f || outDist >= fade) return 0.0f;
    return Smoothstep01(1.0f - outDist / fade);
}

void BlendSnapshotWithPreset(WeatherSnapshot& dst, PresetKind preset, float weight) noexcept {
    const float w = std::clamp(weight, 0.0f, 1.0f);
    if (w <= 1e-4f) return;
    const PresetParams p = GetPresetParams(preset);
    auto mix = [w](float a, float b) noexcept { return a + (b - a) * w; };
    dst.CloudCoverage = mix(dst.CloudCoverage, p.CloudCoverage);
    dst.CloudDensity = mix(dst.CloudDensity, p.CloudDensity);
    dst.FogDensity = mix(dst.FogDensity, p.FogDensity);
    dst.AtmosphericTurbidity = mix(dst.AtmosphericTurbidity, p.AtmosphericTurbidity);
    dst.RainIntensity = mix(dst.RainIntensity, p.RainIntensity);
    dst.SnowIntensity = mix(dst.SnowIntensity, p.SnowIntensity);
    dst.WindBaseSpeed = mix(dst.WindBaseSpeed, p.WindBaseSpeed);
    dst.WindGustStrength = mix(dst.WindGustStrength, p.WindGustStrength);
    dst.Wetness = mix(dst.Wetness, p.WetnessTarget);
    dst.PuddleAmount = mix(dst.PuddleAmount, p.PuddleTarget);
    dst.SnowCoverage = mix(dst.SnowCoverage, p.SnowTarget);
    for (int i = 0; i < 3; ++i) dst.FogColor[i] = mix(dst.FogColor[i], p.FogColor[i]);
    for (int i = 0; i < 4; ++i) dst.WeatherTint[i] = mix(dst.WeatherTint[i], p.WeatherTint[i]);
}

} // namespace

bool EvaluateShelterAt(std::uint64_t sceneId, const float pos3[3], float& outShelterFactor) {
    outShelterFactor = 0.0f;
    if (!pos3) return false;
    float maxShelter = 0.0f;
    bool found = false;
    for (const auto& [key, vol] : Volumes) {
        if (!vol || vol->SceneId != sceneId || !vol->Enabled || !vol->ShelterMode) continue;
        const float w = ComputeVolumeWeight(*vol, pos3);
        if (w > 0.0f) {
            maxShelter = std::max(maxShelter, w * std::clamp(vol->OcclusionFactor, 0.0f, 1.0f));
            found = true;
        }
    }
    outShelterFactor = std::clamp(maxShelter, 0.0f, 1.0f);
    return found;
}

bool EvaluateStateAt(std::uint64_t sceneId, const float pos3[3], WeatherSnapshot& outSnapshot) {
    const WeatherControllerData* ctrl = FindPrimaryController(sceneId);
    if (!ctrl) return false;
    outSnapshot = ctrl->Snapshot;

    std::vector<const WeatherVolumeData*> sorted;
    for (const auto& [key, vol] : Volumes) {
        if (!vol || vol->SceneId != sceneId || !vol->Enabled) continue;
        sorted.push_back(vol);
    }
    std::sort(sorted.begin(), sorted.end(), [](const WeatherVolumeData* a, const WeatherVolumeData* b) {
        if (a->Priority != b->Priority) return a->Priority < b->Priority;
        return a->EntityId < b->EntityId;
    });

    float maxShelter = 0.0f;
    for (const WeatherVolumeData* vol : sorted) {
        const float w = ComputeVolumeWeight(*vol, pos3);
        if (w <= 0.0f) continue;
        if (vol->HasPresetOverride) {
            BlendSnapshotWithPreset(outSnapshot, vol->OverridePreset, w);
        }
        if (vol->ShelterMode) {
            maxShelter = std::max(maxShelter, w * std::clamp(vol->OcclusionFactor, 0.0f, 1.0f));
        }
    }
    outSnapshot.ShelterFactor = std::clamp(maxShelter, 0.0f, 1.0f);
    return true;
}

} // namespace KiteWeather::Runtime
