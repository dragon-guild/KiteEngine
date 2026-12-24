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

#include "WeatherEditorInternal.hpp"

#include <cmath>
#include <vector>

namespace KiteWeather::Editor {
namespace {

constexpr float kTwoPi = 6.28318530718f;

void AddLine(std::vector<Kite::SDK::DebugLineDesc>& lines,
             const float a[3], const float b[3], const float c[4]) {
    Kite::SDK::DebugLineDesc l{};
    l.From[0] = a[0]; l.From[1] = a[1]; l.From[2] = a[2];
    l.To[0] = b[0]; l.To[1] = b[1]; l.To[2] = b[2];
    l.Color[0] = c[0]; l.Color[1] = c[1]; l.Color[2] = c[2]; l.Color[3] = c[3];
    l.DepthTest = 0u;
    lines.push_back(l);
}

void AddBoxWireframe(std::vector<Kite::SDK::DebugLineDesc>& lines,
                     const float c[3], const float e[3], const float color[4]) {
    const float v[8][3] = {
        { c[0] - e[0], c[1] - e[1], c[2] - e[2] },
        { c[0] + e[0], c[1] - e[1], c[2] - e[2] },
        { c[0] + e[0], c[1] - e[1], c[2] + e[2] },
        { c[0] - e[0], c[1] - e[1], c[2] + e[2] },
        { c[0] - e[0], c[1] + e[1], c[2] - e[2] },
        { c[0] + e[0], c[1] + e[1], c[2] - e[2] },
        { c[0] + e[0], c[1] + e[1], c[2] + e[2] },
        { c[0] - e[0], c[1] + e[1], c[2] + e[2] }
    };
    static constexpr int edges[12][2] = {
        {0,1},{1,2},{2,3},{3,0},
        {4,5},{5,6},{6,7},{7,4},
        {0,4},{1,5},{2,6},{3,7}
    };
    for (const auto& ed : edges) AddLine(lines, v[ed[0]], v[ed[1]], color);
}

void AddSphereRing(std::vector<Kite::SDK::DebugLineDesc>& lines,
                   const float c[3], float r, const float color[4]) {
    constexpr int segs = 24;
    for (int i = 0; i < segs; ++i) {
        const float a0 = (static_cast<float>(i) / segs) * kTwoPi;
        const float a1 = (static_cast<float>(i + 1) / segs) * kTwoPi;
        const float x0 = c[0] + std::cos(a0) * r, z0 = c[2] + std::sin(a0) * r;
        const float x1 = c[0] + std::cos(a1) * r, z1 = c[2] + std::sin(a1) * r;
        const float p0[3]{ x0, c[1], z0 }, p1[3]{ x1, c[1], z1 };
        AddLine(lines, p0, p1, color);
    }
}

} // namespace

bool WeatherOverlayIsActive(void*, std::uint64_t, std::uint64_t) {
    return KiteWeather_IsDebugOverlayEnabled();
}

bool WeatherOverlayWantsCapture(void*, std::uint64_t, const Kite::SDK::ViewportMouseStatePOD*) {
    return false;
}

bool WeatherOverlayOnEvent(void*, std::uint64_t, std::uint64_t, const Kite::SDK::ViewportMouseStatePOD*) {
    return false;
}

void WeatherOverlayOnDraw(void*, std::uint64_t sceneId, std::uint64_t,
                          const Kite::SDK::ViewportMouseStatePOD*) {
    if (!KiteWeather_IsDebugOverlayEnabled() || !ViewportToolsSvc || !ViewportToolsSvc->DrawOverlayLines) {
        return;
    }
    KiteWeather::WeatherVolumeInfo vols[64]{};
    const std::uint32_t count = KiteWeather_GetVolumes(sceneId, vols, 64u);
    if (count == 0u) return;

    std::vector<Kite::SDK::DebugLineDesc> lines;
    const float shelterCol[4]{ 0.25f, 0.85f, 0.45f, 0.9f };
    const float biomeCol[4]{ 0.35f, 0.72f, 1.0f, 0.9f };
    for (std::uint32_t i = 0u; i < count && i < 64u; ++i) {
        const float* col = vols[i].ShelterMode ? shelterCol : biomeCol;
        if (vols[i].Shape == KiteWeather::VolumeShape::Sphere) {
            AddSphereRing(lines, vols[i].Center, vols[i].Radius, col);
        } else {
            AddBoxWireframe(lines, vols[i].Center, vols[i].HalfExtents, col);
        }
    }
    if (!lines.empty()) {
        ViewportToolsSvc->DrawOverlayLines(ViewportToolsSvc->User, EditorOwner, sceneId,
                                           lines.data(), static_cast<std::uint32_t>(lines.size()));
    }
}

} // namespace KiteWeather::Editor
