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
#include <cstdint>

namespace Kite {

    enum class DestructionFieldKind : uint8_t {
        RadialImpulse = 0,
        CuttingBeam = 1,
        GravityVortex = 2
    };

    struct DestructionFieldDesc {
        DestructionFieldKind Kind = DestructionFieldKind::RadialImpulse;
        glm::vec3 Origin{0.0f};
        glm::vec3 TargetOrDirection{0.0f, 0.0f, 1.0f}; // Segment end for CuttingBeam; throw dir for GravityVortex (when ForceMagnitude < 0)
        float Radius = 2.0f;
        float StrainMagnitude = 100.0f;
        float ForceMagnitude = 14.0f; // Negative on GravityVortex = throw pulse along TargetOrDirection
        float Falloff = 1.5f;
        float DeltaTime = 1.0f / 60.0f;
        bool AffectDestructibles = true;
        bool AffectRigidBodies = true;
        bool AffectVFX = true;
    };

    struct DestructionFieldResult {
        uint32_t DetachedChunks = 0u;
        uint32_t AffectedDynamicBodies = 0u;
        uint32_t AffectedVFXParticles = 0u;
    };

} // namespace Kite
