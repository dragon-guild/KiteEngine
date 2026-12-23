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
#include <Kite/RHI/RHIShader.hpp>
#include <string>
#include <vector>

namespace Kite {

    enum class CustomInterfaceType : uint8_t {
        Unknown = 0,
        Canonical,
        LegacyTemplate
    };

    struct InterfaceValidationResult {
        bool IsValid = false;
        CustomInterfaceType Type = CustomInterfaceType::Unknown;
        std::string Diagnostic;
    };

    class CustomShaderInterface {
    public:
        // Returns the canonical custom material HLSL source code template (b0/b1/b2 in space0, t0/s0 in space1)
        KITE_API static std::string GetCanonicalTemplate(const std::string& shaderName = "CustomMaterial");

        // Returns the legacy HLSL Studio template for backward compatibility
        KITE_API static std::string GetLegacyTemplate(const std::string& shaderName = "CustomMaterial");
        // Compile-view compatibility adapter. Input must have includes expanded.
        KITE_API static std::string NormalizeLegacyBindings(const std::string& source);

        // Detect interface type from reflected constant buffers and resources
        KITE_API static CustomInterfaceType DetectInterface(const RHI::RHIShaderReflection& reflection);

        // Validate interface compliance and detect unsupported layouts
        KITE_API static InterfaceValidationResult Validate(const RHI::RHIShaderReflection& reflection);

        // Check if there are binding collisions (e.g. cbuffer b0 and texture t0 in same space0)
        KITE_API static bool HasVulkanBindingCollision(const RHI::RHIShaderReflection& reflection, std::string& outDetails);
    };

} // namespace Kite
