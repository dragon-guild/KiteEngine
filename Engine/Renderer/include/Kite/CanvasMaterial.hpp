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
#include <Kite/RHI/RHIShader.hpp>

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Kite {

    enum class CanvasMaterialBlendMode : uint8_t {
        PremultipliedAlpha = 0,
        Opaque = 1,
        Additive = 2
    };

    struct CanvasMaterialTextureSlot {
        uint32_t Binding = 0u;
        std::string Path;
        std::string ParameterName;
        bool IsSRGB = true;
        std::string SamplerPolicy;
    };

    struct CanvasMaterialParamField {
        std::string Name;
        uint32_t ByteOffset = 0u;
        uint32_t ByteSize = 0u;
        uint32_t ComponentCount = 1u;
        std::array<float, 4> DefaultValue{};
    };

    struct CanvasMaterialProgram {
        bool Valid = false;
        std::string ShaderKey;
        uint64_t Revision = 0ull;
        RHI::RHIShaderBytecode Vertex;
        RHI::RHIShaderBytecode Fragment;
        RHI::RHIShaderReflection Reflection;
        CanvasMaterialBlendMode BlendMode = CanvasMaterialBlendMode::PremultipliedAlpha;
        bool UsesMaterialParametersCB = false;
        uint32_t MaterialParametersBytes = 0u;
        std::vector<CanvasMaterialParamField> ParamFields;
        std::vector<uint8_t> DefaultParamBuffer;
        std::vector<CanvasMaterialTextureSlot> Textures;
        std::string Diagnostic;
    };

    struct CanvasMaterialInstanceSpec {
        std::string MaterialPath;
        std::vector<std::pair<std::string, glm::vec4>> Params;

        bool operator==(const CanvasMaterialInstanceSpec&) const = default;
    };

    /// Decoupled resolver bridge allowing Engine/Renderer (CanvasRenderer) to consume
    /// compiled Domain="UI" MaterialGraphs without linking Engine/Asset or Engine/SceneRendering.
    class CanvasMaterialResolver {
    public:
        using ProgramResolverFn = std::function<bool(std::string_view materialPath,
                                                     RHI::RHIShaderFormat format,
                                                     CanvasMaterialProgram& outProgram,
                                                     std::string& outError)>;

        KITE_API static void SetProgramResolver(ProgramResolverFn resolver);
        KITE_API static void SetPublishedProgramOverride(std::string_view materialPath,
                                                         CanvasMaterialProgram program);
        KITE_API static void ClearPublishedProgramOverride(std::string_view materialPath);
        KITE_API static void ClearPublishedProgramOverrides();
        KITE_API static bool Resolve(std::string_view materialPath,
                                     RHI::RHIShaderFormat format,
                                     CanvasMaterialProgram& outProgram,
                                     std::string& outError);
    };

} // namespace Kite
