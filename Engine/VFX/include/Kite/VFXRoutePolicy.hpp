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

#include <Kite/ParticleEffectDefinition.hpp>
#include <Kite/VFXSchemaTypes.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace Kite {

    struct VFXRouteContext {
        bool GpuSimulationAvailable = true;
        bool AllowAutoToGpu = true;
        uint32_t AutoGpuMinMaxParticles = 0u;
        bool SupportsGpuRibbon = true;
        uint32_t MaxGpuRibbonTotalNodes = 262144u;
        bool SupportsGpuMeshOutput = true;
        bool SupportsGpuMeshSurfaceShape = true;
        bool SupportsGpuScenePhysicsCollision = false;
        bool SupportsGpuAnalyticCollision = true;
        bool SupportsGpuDepthCollision = true;
        uint32_t MaxGpuAnalyticColliders = 32u;
        bool SupportsGpuCurlNoise = true;
        bool SupportsGpuForceFields = true;
        uint32_t MaxGpuForceFields = 32u;
        bool SupportsGpuVectorField = true;
        bool SupportsGpuRateOverDistance = true;
        bool SupportsGpuPrewarm = true;
        bool SupportsGpuSubEmitterSource = true;
        uint32_t MaxGpuEventChannels = 64u;
        bool EmitterIsEventSource = false;
    };

    struct VFXRouteResolution {
        VFXExecutionRoute RequestedRoute = VFXExecutionRoute::Auto;
        VFXExecutionRoute ResolvedRoute = VFXExecutionRoute::CPU;
        bool FallbackUsed = false;
        bool CpuSimulationRequired = true;
        std::string DiagnosticCode;
        std::string DiagnosticReason;
    };

    namespace VFXRoutePolicy {

        // Resolves whether an emitter simulates on CPU or GPU based on RequestedRoute,
        // active feature requirements, and runtime capability flags.
        KITE_API VFXRouteResolution ResolveEmitter(const EmitterDefinition& emitter,
                                          const ParticleEffectDefinition* parentEffect = nullptr,
                                          const VFXRouteContext& context = {});

        // Returns true if the parent effect drives child SubEmitters/EventLinks from `emitterId`.
        bool IsEmitterEventSource(const ParticleEffectDefinition& effect,
                                  const EmitterDefinition& emitter);

        // Computes bounded per-emitter GPU pool capacity clamped against global caps.
        KITE_API uint32_t ComputeGpuPoolCapacity(uint32_t requestedMaxParticles,
                                        uint32_t maxCapacityPerEmitter = 524288u);

    } // namespace VFXRoutePolicy

} // namespace Kite
