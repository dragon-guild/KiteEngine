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

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Kite {

    struct MaterialPermutationEntry {
        std::string Name;
        std::string Domain = "Surface";
        std::vector<std::string> Usage;
        uint32_t QualitySwitchVariants = 1u;
        uint32_t StaticSwitchVariants = 1u;
        size_t DxilDescs = 0u;
        size_t SpirvDescs = 0u;
        size_t TotalDescs = 0u;
    };

    struct MaterialPermutationBudget {
        size_t MaxDescsPerHeroMaterial = 64u;
        size_t MaxProjectTotalDescs = 841u;
    };

    // Counts DXIL + SPIR-V compile descriptors for `doc`, respecting explicit `doc.Usage`
    // or applying `usageMaskOverride` when `doc.Usage` is empty.
    KITE_API bool ComputeMaterialPermutationEntry(
        const MaterialGraphDocument& doc,
        const std::string& name,
        MaterialPermutationEntry& outEntry,
        MaterialGraphDiagnostic* outError = nullptr,
        uint32_t usageMaskOverride = 0u);

} // namespace Kite
