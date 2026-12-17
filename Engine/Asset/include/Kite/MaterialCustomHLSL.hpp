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
