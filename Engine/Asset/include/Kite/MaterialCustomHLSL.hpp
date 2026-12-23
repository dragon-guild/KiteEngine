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
#include <vector>

namespace Kite {

    struct CustomHLSLAnalysis {
        bool Valid = false;
        bool UsesRawSample = false;
        uint32_t RawSampleLine = 0u;
        uint64_t ContentHash = 0ull;
        std::vector<std::string> ResolvedIncludeRelPaths;
        std::string CompilerKeyTag;
    };

    KITE_API bool ValidateCustomHLSLNode(const MaterialGraphNode& node,
                                         CustomHLSLAnalysis* outAnalysis = nullptr,
                                         MaterialGraphDiagnostic* outError = nullptr);

    KITE_API bool AnalyzeCustomHLSLIRNode(const MaterialIRNode& node,
                                          CustomHLSLAnalysis& outAnalysis,
                                          MaterialGraphDiagnostic* outError = nullptr);

    KITE_API void RegisterCustomHLSLNodeDefinition(MaterialNodeRegistry& registry);
    KITE_API void RegisterCustomHLSLNodeLowering(MaterialHLSLRegistry& registry);

} // namespace Kite
