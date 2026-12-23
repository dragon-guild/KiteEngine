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
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>

#include <cstdint>
#include <string>

namespace Kite {

    enum class LightFunctionLightKind : uint8_t {
        Spot = 0,
        Directional = 1,
        Point = 2
    };

    inline constexpr uint32_t kLightFunctionSlotResolution = 512u;
    inline constexpr uint32_t kMaxLightFunctionAtlasSlots = 32u;
    inline constexpr uint32_t kMaxAnimatedLightFunctionsPerFrame = 8u;

    /// Returns true if a LightFunction MaterialGraph uses Time, non-zero Panner/Rotator,
    /// or CustomHLSL referencing g_KiteGraphTime / KITE_TIME.
    KITE_API bool IsLightFunctionTimeVarying(const MaterialGraphDocument& document);
    KITE_API bool IsLightFunctionTimeVaryingFromIR(const MaterialGraphIR& ir);

    /// Validates that `document` is a valid Domain="LightFunction" MaterialGraph.
    KITE_API bool ValidateLightFunctionGraph(const MaterialGraphDocument& document,
                                             MaterialGraphDiagnostic* outError = nullptr,
                                             const MaterialNodeRegistry& definitions = MaterialNodeRegistry::Builtins());

    void RegisterLightFunctionMaterialNodes(MaterialNodeRegistry& registry);
    void RegisterLightFunctionMaterialLowerings(MaterialHLSLRegistry& registry);

} // namespace Kite
