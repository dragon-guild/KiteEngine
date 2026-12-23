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
#include <Kite/MaterialGraphHLSL.hpp>

#include <array>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Kite {

    KITE_API void RegisterCustomDataAndUVMaterialNodes(MaterialNodeRegistry& registry);
    KITE_API void RegisterCustomDataAndUVMaterialLowerings(MaterialHLSLRegistry& registry);

    KITE_API bool TryValidateCustomDataAndUVNodeContract(
        const MaterialGraphNode& node,
        const std::vector<std::pair<std::string, MaterialNodePropertyValue>>& resolvedProperties,
        MaterialGraphDiagnostic* outError = nullptr);

    KITE_API bool IsCustomUVPinName(std::string_view pinName, uint32_t& outChannel);

    KITE_API bool CollectCustomUVSubgraphNodeIds(
        const MaterialGraphIR& ir,
        uint32_t& outMask,
        std::array<std::unordered_set<uint64_t>, 4>& outChannelNodeIds,
        std::unordered_set<uint64_t>& outAllNodeIds,
        MaterialGraphDiagnostic* outError = nullptr);

    KITE_API std::string BuildInstanceCustomDataHelperHLSL();

    KITE_API bool EmitCustomUVFunctionHLSL(
        const MaterialGraphIR& ir,
        uint32_t customUVMask,
        const std::array<std::unordered_set<uint64_t>, 4>& channelNodeIds,
        const std::unordered_set<uint64_t>& allCustomUVNodeIds,
        const MaterialNodeRegistry& definitions,
        const MaterialHLSLRegistry& lowerings,
        const std::map<std::string, std::string>& parameterSymbols,
        const std::unordered_map<uint64_t, MaterialHLSLTexture>& nodeTextures,
        const std::unordered_map<uint64_t, std::map<std::string, std::pair<std::string, std::string>>>& nodeNamedSlots,
        bool emitBindlessSpace9,
        bool emitBindlessCompute,
        uint32_t bindlessHeaderBytes,
        const std::string& computeParamLoads,
        std::ostringstream& declarations,
        std::set<std::string>& emittedCustomIncludes,
        std::set<std::string>& emittedCustomDeclKeys,
        std::string& outCustomUVFunction,
        MaterialGraphDiagnostic* outError = nullptr);

} // namespace Kite
