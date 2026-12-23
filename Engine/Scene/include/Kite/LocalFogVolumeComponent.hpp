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

#pragma once

#include <Kite/UUID.hpp>

#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace Kite {

    enum class LocalFogVolumeShape : uint8_t {
        Box = 0,
        Sphere = 1
    };

    inline constexpr const char* LocalFogVolumeShapeToString(LocalFogVolumeShape shape) noexcept {
        return shape == LocalFogVolumeShape::Sphere ? "Sphere" : "Box";
    }

    inline LocalFogVolumeShape StringToLocalFogVolumeShape(std::string_view text) noexcept {
        if (text == "Sphere" || text == "1") {
            return LocalFogVolumeShape::Sphere;
        }
        return LocalFogVolumeShape::Box;
    }

    struct LocalFogVolumeComponent {
        bool Enabled = true;
        LocalFogVolumeShape Shape = LocalFogVolumeShape::Box;
        glm::vec3 Extents{ 2.0f, 2.0f, 2.0f };
        float Radius = 2.0f;
        float EdgeSoftness = 0.25f;
        float Density = 0.5f;
        float Intensity = 1.0f;
        float AnisotropyG = 0.2f;
        float EmissiveScale = 1.0f;
        glm::vec3 Color{ 1.0f, 1.0f, 1.0f };
        int32_t Priority = 0;
        std::string MaterialPath;
        UUID MaterialHandle{ 0 };

        LocalFogVolumeComponent() = default;

        bool AuthoredEquals(const LocalFogVolumeComponent& other) const {
            return Enabled == other.Enabled &&
                   Shape == other.Shape &&
                   Extents == other.Extents &&
                   Radius == other.Radius &&
                   EdgeSoftness == other.EdgeSoftness &&
                   Density == other.Density &&
                   Intensity == other.Intensity &&
                   AnisotropyG == other.AnisotropyG &&
                   EmissiveScale == other.EmissiveScale &&
                   Color == other.Color &&
                   Priority == other.Priority &&
                   MaterialPath == other.MaterialPath &&
                   MaterialHandle == other.MaterialHandle;
        }
    };

    inline void SanitizeLocalFogVolumeComponent(LocalFogVolumeComponent& vol) {
        auto sanitizeFloat = [](float v, float fallback) noexcept {
            return std::isfinite(v) ? v : fallback;
        };
        vol.Extents.x = std::max(0.05f, sanitizeFloat(vol.Extents.x, 2.0f));
        vol.Extents.y = std::max(0.05f, sanitizeFloat(vol.Extents.y, 2.0f));
        vol.Extents.z = std::max(0.05f, sanitizeFloat(vol.Extents.z, 2.0f));
        vol.Radius = std::max(0.05f, sanitizeFloat(vol.Radius, 2.0f));
        vol.EdgeSoftness = std::clamp(sanitizeFloat(vol.EdgeSoftness, 0.25f), 0.0f, 1.0f);
        vol.Density = std::max(0.0f, sanitizeFloat(vol.Density, 0.5f));
        vol.Intensity = std::max(0.0f, sanitizeFloat(vol.Intensity, 1.0f));
        vol.AnisotropyG = std::clamp(sanitizeFloat(vol.AnisotropyG, 0.2f), -0.95f, 0.95f);
        vol.EmissiveScale = std::max(0.0f, sanitizeFloat(vol.EmissiveScale, 1.0f));
        vol.Color.x = std::max(0.0f, sanitizeFloat(vol.Color.x, 1.0f));
        vol.Color.y = std::max(0.0f, sanitizeFloat(vol.Color.y, 1.0f));
        vol.Color.z = std::max(0.0f, sanitizeFloat(vol.Color.z, 1.0f));
        vol.Priority = std::clamp(vol.Priority, -32768, 32767);
    }

} // namespace Kite
