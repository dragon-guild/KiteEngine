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
#include <Kite/SceneRenderSettings.hpp>

#include <cstdint>
#include <string>

namespace Kite::RHI {
    struct RHIShaderBytecode;
}

namespace Kite {

    // Sentinel written into the debug complexity buffer when shader reflection stats are unavailable.
    // Never reported or shaded as 0 instructions.
    inline constexpr uint32_t kMaterialComplexityUnavailableSentinel = 0xFFFFFFFFu;

    struct MaterialShaderComplexityStats {
        bool Available = false;
        uint32_t InstructionCount = 0u;
        uint32_t TextureSampleInstructions = 0u;
        std::string CounterKind;  // "DXIL" or "SPIR-V IR ops"
        std::string SourceLabel;  // "DXIL reflection", "SPIR-V IR ops reflection", or "unavailable"

        KITE_API std::string FormatDisplay() const;
    };

    struct MaterialDebugViewTelemetry {
        MaterialDebugViewMode ActiveMode = MaterialDebugViewMode::Lit;
        std::string BackendName;
        std::string ComplexitySourceLabel = "unavailable";
        uint32_t ComplexityAvailableShaders = 0u;
        uint32_t ComplexityUnavailableShaders = 0u;
        uint32_t MaxInstructionCount = 0u;
        bool QuadOverdrawForwardActive = false;
        bool UnavailableComplexityObserved = false;
        uint32_t DebuggedDrawCount = 0u;
        uint32_t RootSignatureDwords = 0u;
    };

    KITE_API MaterialShaderComplexityStats ExtractMaterialShaderComplexity(
        const RHI::RHIShaderBytecode& bytecode);

} // namespace Kite
