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

#include <glm/glm.hpp>

namespace Kite::FroxelFogContract {

    // Shared 512-byte (256-byte CBV aligned) shader constant block matching VolumetricFog.hlsl
    struct alignas(256) FroxelShaderConstants {
        glm::mat4 InvView{1.0f};
        glm::mat4 InvProjection{1.0f};
        glm::vec4 ScreenSize{};              // Width, height, reciprocal width and height
        glm::vec4 SunDirectionIntensity{};   // Direction toward light and enabled flag
        glm::vec4 SunRadiance{};
        glm::vec4 FogParams{};               // Effective density, height falloff, anisotropy
        glm::vec4 FogAlbedo{};
        glm::vec4 FroxelGridParams{};        // Grid extent and orthographic flag
        glm::vec4 AmbientRadiance{};
        glm::vec4 FroxelDepthParams{};       // Log depth ratio, near and far
        glm::mat4 PrevViewProjection{1.0f};
        glm::vec4 PrevViewDepthRow{};
        glm::vec4 TemporalParams{};          // History weight, jitter, aerial dist, aerial intensity
        glm::vec4 CloudShadowParams{};       // (originX, originZ, invExtent, shadowIntensity)
        glm::vec4 AerialExtraParams{};       // (aerialStartDistM, crepuscularIntensity, 0, 0)
    };
    static_assert(sizeof(FroxelShaderConstants) == 512, "FroxelShaderConstants must be 512 bytes aligned!");

} // namespace Kite::FroxelFogContract
