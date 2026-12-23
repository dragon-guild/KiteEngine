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
#include <Kite/Export.hpp>

#include <Kite/ParticleEmitter.hpp>
#include <Kite/ParticlePool.hpp>
#include <Kite/VFXRibbonBuilder.hpp>
#include <glm/glm.hpp>
#include <cstddef>
#include <cstdint>

namespace Kite {

    // Pure-CPU procedural segmented beam generator outputting a VFXRibbonBuildOutput
    // packed into the native Ribbon render stream without duplicating shader infrastructure.
    class VFXBeamBuilder {
    public:
        KITE_API void Reset();

        KITE_API void Update(const ParticlePool* pool,
                             const ParticleEmitterConfig& config,
                             uint32_t seed,
                             float dt,
                             const glm::mat4& localToWorld = glm::mat4(1.0f));

        const VFXRibbonBuildOutput& GetOutput() const { return m_Output; }
        size_t GetActiveBeamCount() const { return m_ActiveBeamCount; }

    private:
        VFXRibbonBuildOutput m_Output;
        size_t m_ActiveBeamCount = 0u;
        float m_ElapsedTime = 0.0f;
    };

} // namespace Kite
