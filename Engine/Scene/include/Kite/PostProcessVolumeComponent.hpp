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
#include <vector>

namespace Kite {

    inline constexpr uint32_t kMaxPostProcessBlendablesPerVolume = 8u;

    enum class PostProcessVolumeShape : uint8_t {
        Box = 0,
        Sphere = 1
    };

    inline constexpr const char* PostProcessVolumeShapeToString(PostProcessVolumeShape shape) noexcept {
        return shape == PostProcessVolumeShape::Sphere ? "Sphere" : "Box";
    }

    inline PostProcessVolumeShape StringToPostProcessVolumeShape(std::string_view text) noexcept {
        if (text == "Sphere" || text == "1") {
            return PostProcessVolumeShape::Sphere;
        }
        return PostProcessVolumeShape::Box;
    }

    /**
     * @brief Single PostProcess material entry authored inside a PostProcessVolumeComponent.
     */
    struct PostProcessBlendableEntry {
        std::string MaterialPath;
        UUID MaterialHandle{ 0 };
        float Weight = 1.0f;
        bool Enabled = true;

        bool operator==(const PostProcessBlendableEntry&) const = default;
    };

    /**
     * @brief Pure-CPU scene authoring component attaching PostProcess MaterialGraphs to a volume.
     */
    struct PostProcessVolumeComponent {
        bool Enabled = true;
        bool Unbound = false;
        PostProcessVolumeShape Shape = PostProcessVolumeShape::Box;
        glm::vec3 BoxExtents{ 5.0f, 5.0f, 5.0f };
        float SphereRadius = 5.0f;
        float BlendRadius = 1.0f;
        int32_t Priority = 0;
        float BlendWeight = 1.0f;
        bool EditorOnly = false;
        std::vector<PostProcessBlendableEntry> Blendables;

        PostProcessVolumeComponent() = default;

        bool AuthoredEquals(const PostProcessVolumeComponent& other) const {
            return Enabled == other.Enabled &&
                   Unbound == other.Unbound &&
                   Shape == other.Shape &&
                   BoxExtents == other.BoxExtents &&
                   SphereRadius == other.SphereRadius &&
                   BlendRadius == other.BlendRadius &&
                   Priority == other.Priority &&
                   BlendWeight == other.BlendWeight &&
                   EditorOnly == other.EditorOnly &&
                   Blendables == other.Blendables;
        }
    };

    inline void SanitizePostProcessVolumeComponent(PostProcessVolumeComponent& vol) {
        auto sanitizeFloat = [](float v, float fallback) noexcept {
            return std::isfinite(v) ? v : fallback;
        };
        vol.BoxExtents.x = std::max(0.01f, sanitizeFloat(vol.BoxExtents.x, 5.0f));
        vol.BoxExtents.y = std::max(0.01f, sanitizeFloat(vol.BoxExtents.y, 5.0f));
        vol.BoxExtents.z = std::max(0.01f, sanitizeFloat(vol.BoxExtents.z, 5.0f));
        vol.SphereRadius = std::max(0.01f, sanitizeFloat(vol.SphereRadius, 5.0f));
        vol.BlendRadius = std::max(0.0f, sanitizeFloat(vol.BlendRadius, 1.0f));
        vol.Priority = std::clamp(vol.Priority, -32768, 32767);
        vol.BlendWeight = std::clamp(sanitizeFloat(vol.BlendWeight, 1.0f), 0.0f, 1.0f);
        if (vol.Blendables.size() > kMaxPostProcessBlendablesPerVolume) {
            vol.Blendables.resize(kMaxPostProcessBlendablesPerVolume);
        }
        for (auto& entry : vol.Blendables) {
            entry.Weight = std::clamp(sanitizeFloat(entry.Weight, 1.0f), 0.0f, 1.0f);
        }
    }

    /**
     * @brief Computes effective volume blend weight [0, 1] at a world-space camera position.
     */
    inline float ComputePostProcessVolumeWeight(const PostProcessVolumeComponent& vol,
                                                const glm::mat4& worldTransform,
                                                const glm::vec3& cameraWorldPos) noexcept {
        if (!vol.Enabled) {
            return 0.0f;
        }
        const float masterWeight = std::isfinite(vol.BlendWeight) ? std::clamp(vol.BlendWeight, 0.0f, 1.0f) : 1.0f;
        if (masterWeight <= 0.0f) {
            return 0.0f;
        }
        if (vol.Unbound) {
            return masterWeight;
        }

        const glm::vec3 center = glm::vec3(worldTransform[3]);
        const glm::vec3 ax = glm::vec3(worldTransform[0]);
        const glm::vec3 ay = glm::vec3(worldTransform[1]);
        const glm::vec3 az = glm::vec3(worldTransform[2]);
        const float sx = glm::length(ax);
        const float sy = glm::length(ay);
        const float sz = glm::length(az);
        const glm::vec3 delta = cameraWorldPos - center;

        float outsideDist = 0.0f;
        if (vol.Shape == PostProcessVolumeShape::Sphere) {
            const float maxScale = std::max({ sx, sy, sz, 1e-4f });
            const float radius = std::max(0.01f, vol.SphereRadius) * maxScale;
            outsideDist = std::max(0.0f, glm::length(delta) - radius);
        } else {
            const glm::vec3 dx = sx > 1e-6f ? (ax / sx) : glm::vec3(1.0f, 0.0f, 0.0f);
            const glm::vec3 dy = sy > 1e-6f ? (ay / sy) : glm::vec3(0.0f, 1.0f, 0.0f);
            const glm::vec3 dz = sz > 1e-6f ? (az / sz) : glm::vec3(0.0f, 0.0f, 1.0f);
            const glm::vec3 localMeters{ glm::dot(delta, dx), glm::dot(delta, dy), glm::dot(delta, dz) };
            const glm::vec3 halfExtents = glm::max(vol.BoxExtents * glm::vec3(sx, sy, sz), glm::vec3(1e-4f));
            const glm::vec3 q = glm::abs(localMeters) - halfExtents;
            outsideDist = glm::length(glm::max(q, glm::vec3(0.0f)));
        }

        if (outsideDist <= 0.0f) {
            return masterWeight;
        }
        const float blendRadius = std::isfinite(vol.BlendRadius) ? std::max(0.0f, vol.BlendRadius) : 0.0f;
        if (blendRadius <= 1e-5f || outsideDist >= blendRadius) {
            return 0.0f;
        }
        const float falloff = 1.0f - (outsideDist / blendRadius);
        return std::clamp(falloff, 0.0f, 1.0f) * masterWeight;
    }

} // namespace Kite
