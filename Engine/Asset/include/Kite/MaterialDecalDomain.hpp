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
#include <Kite/Types.hpp>

#include <cstdint>
#include <string>
#include <unordered_map>

namespace Kite {

    enum class DecalExecutionPath : uint8_t {
        Ineligible = 0,
        FastPath = 1,
        FullGraph = 2
    };

    /// Maps MaterialDecalOutputMask (Color/Normal/RoughnessMetallicSpecular) to DecalChannelMask.
    KITE_API DecalChannelMask MaterialDecalOutputMaskToChannelMask(uint32_t outputMask);

    /// Returns true if a DeferredDecal graph writes EmissiveColor and has Emissive bit enabled in Decal.OutputMask.
    KITE_API bool HasDecalEmissiveOutput(const MaterialGraphDocument& document);

    /// Determines whether a material graph executes via the fixed-record fast path, full compute graph, or is ineligible.
    /// Legacy Domain="Surface" graphs retain exact M28 ValidateDecalMaterialEligibility semantics.
    KITE_API DecalExecutionPath ResolveDeferredDecalExecutionPath(
        const MaterialGraphDocument& document,
        DecalMaterialEligibility* outFastPathElig = nullptr,
        MaterialGraphDiagnostic* error = nullptr,
        const MaterialNodeRegistry& definitions = MaterialNodeRegistry::Builtins(),
        const MaterialHLSLRegistry& lowerings = MaterialHLSLRegistry::Builtins(),
        const std::unordered_map<std::string, MaterialValue>* parameterOverrides = nullptr);

} // namespace Kite
