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
#include <Kite/Types.hpp>
#include <string>

namespace Kite {

    namespace RHI {
        struct RHIDeviceCapabilities;
    }
    class RenderBackendPolicy;

    enum class RendererBackendType : uint8_t {
        ModernRHI_D3D12,
        ModernRHI_Vulkan,
        None
    };

    struct RendererCapabilities {
        RendererBackendType Backend = RendererBackendType::None;
        std::string BackendName = "None";
        bool SupportsMSAA = false;
        uint8_t MaxMSAASamples = 1;
        bool SupportsHDR = false;
        bool SupportsToneMapping = false;
        bool SupportsFXAA = false;
        bool SupportsCascadedShadows = false;
        bool SupportsLocalLightShadows = false;
        bool SupportsGPUSkinning = false;
        bool SupportsCustomHLSLShaders = false;
        bool SupportsRefractionCopy = false;
        bool SupportsComputeShaders = false;
        bool SupportsAsyncCompute = false;
        bool SupportsRayTracing = false;
        uint32_t RayTracingTier = 0u;
        bool SupportsRayQuery = false;
        bool SupportsRayTracingPipeline = false;
        bool SupportsOpacityMicromap = false;
        bool SupportsIndexedIndirect = false;
        bool SupportsDrawIndirectCount = false;
        bool SupportsVisibilityBuffer = false;
        bool SupportsBindlessMaterials = false;
        bool SupportsMeshShaders = false;
        bool SupportsClusteredLighting = false;
        bool SupportsProjectedDecals = false;
        bool SupportsOctahedralProbes = false;
        bool SupportsWireframeMode = true;

        // Diagnostics for unsupported features
        std::string AdvancedFeatureDiagnostic;
    };

    KITE_API RendererCapabilities QueryRendererCapabilities(RendererBackendType backend);
    KITE_API RendererCapabilities QueryRendererCapabilities(const RHI::RHIDeviceCapabilities& deviceCaps,
                                                            const RenderBackendPolicy& policy);
    KITE_API RendererCapabilities QueryRendererCapabilities(const RHI::RHIDeviceCapabilities& deviceCaps);

}
