#pragma once
#include <Kite/Export.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>
#include <functional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Kite {
    KITE_API bool IsValidMaterialQualityLevel(std::string_view qualityLevel);
    KITE_API bool IsValidMaterialShadingPath(std::string_view shadingPath);

    KITE_API std::string ResolveQualitySwitchActivePin(
        const std::vector<std::pair<std::string, MaterialNodePropertyValue>>& properties,
        const std::function<bool(std::string_view)>& hasPinValue);

    KITE_API std::string ResolveShadingPathSwitchActivePin(
        const std::vector<std::pair<std::string, MaterialNodePropertyValue>>& properties,
        const std::function<bool(std::string_view)>& hasPinValue);

    KITE_API void RegisterSwitchAndDerivativeMaterialNodes(MaterialNodeRegistry& registry);
    KITE_API void RegisterSwitchAndDerivativeMaterialLowerings(MaterialHLSLRegistry& registry);

    // Emits VisBuffer compute finite-difference evaluation (f(x+dx) - f(x) or f(y+dy) - f(y))
    // for DDX/DDY nodes using precomputed homogeneous barycentric attribute differentials.
    bool EmitComputeDerivativeNodeHLSL(
        const MaterialGraphIR& ir,
        const MaterialIRNode& node,
        const MaterialNodeRegistry& definitions,
        const MaterialHLSLRegistry& lowerings,
        const std::map<std::string, std::string>& parameterSymbols,
        const std::unordered_map<uint64_t, MaterialHLSLTexture>& nodeTextures,
        const std::unordered_map<uint64_t, std::map<std::string, std::pair<std::string, std::string>>>& nodeNamedSlots,
        const std::map<std::pair<uint64_t, std::string>, std::pair<std::string, std::string>>& outputUVGrads,
        const std::map<std::pair<uint64_t, std::string>, std::string>& centerOutputs,
        const std::string& centerValueExpr,
        const std::string& nodeTemp,
        bool emitBindlessSpace9,
        MaterialHLSLSource& source,
        std::ostringstream& functionStream,
        std::string& outResultSymbol,
        MaterialGraphDiagnostic* outError = nullptr);
}
