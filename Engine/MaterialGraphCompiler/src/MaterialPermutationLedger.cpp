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

#include <Kite/MaterialPermutationLedger.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/MaterialUsageFlags.hpp>

#include <algorithm>
#include <unordered_set>

namespace Kite {

    bool ComputeMaterialPermutationEntry(
        const MaterialGraphDocument& doc,
        const std::string& name,
        MaterialPermutationEntry& outEntry,
        MaterialGraphDiagnostic* outError,
        uint32_t usageMaskOverride) {
        outEntry = {};
        MaterialGraphDocument effectiveDoc = doc;
        if (effectiveDoc.Usage.empty() && usageMaskOverride != 0u) {
            effectiveDoc.Usage = MaterialUsageListFromMask(usageMaskOverride);
        }

        uint32_t qualityNodes = 0u;
        std::unordered_set<std::string> staticSwitchNames;
        for (const auto& node : effectiveDoc.Nodes) {
            if (node.Type == "QualitySwitch") {
                ++qualityNodes;
            } else if (node.Type == "StaticSwitch") {
                std::string paramName;
                for (const auto& attr : node.Attributes) {
                    if (attr.Name == "parameter" && std::holds_alternative<std::string>(attr.Value)) {
                        paramName = std::get<std::string>(attr.Value);
                    }
                }
                if (paramName.empty()) {
                    paramName = "node_" + std::to_string(node.ID);
                }
                staticSwitchNames.insert(std::move(paramName));
            }
        }

        std::vector<RHI::RHIShaderCompileDesc> dxil;
        std::vector<RHI::RHIShaderCompileDesc> spirv;
        if (!MaterialGraphProgram::EnumerateCompileDescs(
                effectiveDoc, RHI::RHIShaderFormat::DXIL, dxil, outError)) {
            return false;
        }
        if (!MaterialGraphProgram::EnumerateCompileDescs(
                effectiveDoc, RHI::RHIShaderFormat::SPIRV, spirv, outError)) {
            return false;
        }

        outEntry.Name = name.empty() ? effectiveDoc.Name : name;
        outEntry.Domain = effectiveDoc.Domain;
        outEntry.Usage = effectiveDoc.Usage;
        outEntry.QualitySwitchVariants = qualityNodes > 0u ? 4u : 1u;
        const uint32_t clampedSwitches = static_cast<uint32_t>(std::min<size_t>(staticSwitchNames.size(), 16u));
        outEntry.StaticSwitchVariants = 1u << clampedSwitches;
        outEntry.DxilDescs = dxil.size();
        outEntry.SpirvDescs = spirv.size();
        outEntry.TotalDescs = dxil.size() + spirv.size();
        return true;
    }

} // namespace Kite
