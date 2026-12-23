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
#include <cstdint>
#include <string>
#include <string_view>

namespace Kite::RHI {
    struct RHIShaderResourceBinding;
    struct RHIShaderConstantBuffer;
    struct RHIShaderReflection;
    struct RHIAutoPipelineLayout;
}

namespace Kite {
    // Embeds the same PBR BRDF source used by ForwardPBR. No disk includes are
    // required at runtime; graph declarations/evaluation contain only surface logic.
    KITE_API std::string AssembleMaterialSurfaceShader(std::string_view declarations, std::string_view surfaceFunction);
    KITE_API std::string AssembleMaterialPostProcessShader(std::string_view declarations, std::string_view postProcessFunction);
    KITE_API std::string AssembleMaterialDeferredDecalShader(std::string_view declarations, std::string_view graphFunction);
    KITE_API std::string AssembleMaterialLightFunctionShader(std::string_view declarations, std::string_view lightFunction);
    KITE_API std::string AssembleMaterialUIShader(std::string_view declarations, std::string_view uiFunction);
    KITE_API std::string AssembleMaterialVolumeShader(std::string_view declarations, std::string_view volumeFunction);
    KITE_API std::string AssembleVisMaterialGraphEvaluateShader(std::string_view declarations, std::string_view surfaceFunction);
    KITE_API std::string AssembleVisBufferWPORasterShader(std::string_view declarations, std::string_view wpoFunction);
    KITE_API std::string AssembleVisBufferWPOMeshShader(std::string_view declarations, std::string_view wpoFunction);
    KITE_API std::string AssembleVisBufferStage1ExtractWPOShader(std::string_view declarations, std::string_view wpoFunction);
    KITE_API std::string AssembleVisBufferCutoutGraphPS(std::string_view declarations, std::string_view surfaceFunction);
    KITE_API std::string AssembleVSMClusterRasterWPOShader(std::string_view declarations, std::string_view wpoFunction);
    // Reserved lighting/visibility inputs are supplied by the renderer, never
    // exposed as editable material properties. Keep physical reflection intact.
    KITE_API bool IsMaterialSurfaceEngineResource(const RHI::RHIShaderResourceBinding& resource);
    KITE_API bool IsMaterialSurfaceEngineBuffer(const RHI::RHIShaderConstantBuffer& buffer);
    KITE_API bool ValidateMaterialSurfaceEngineBuffers(const RHI::RHIShaderReflection& reflection, std::string& diagnostic);
    KITE_API void StripMaterialSurfaceEngineBindings(RHI::RHIShaderReflection& editableReflection);
    KITE_API uint32_t ComputeAutoPipelineLayoutRootDwords(const RHI::RHIAutoPipelineLayout& layout);
}
