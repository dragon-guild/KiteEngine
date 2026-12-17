#pragma once

#include <Kite/Export.hpp>
#include <Kite/MaterialGraphHLSL.hpp>

#include <cstdint>
#include <string>
#include <string_view>

namespace Kite {

    inline constexpr uint32_t kMaxFromExpressionShadingModels = 4u;

    KITE_API bool TryMapShadingModelNameToGBufferId(std::string_view name, uint32_t& outModelId);

    KITE_API bool ValidateFromExpressionDocument(
        const MaterialGraphDocument& doc,
        MaterialGraphDiagnostic* outError = nullptr);

    KITE_API bool EmitFromExpressionShadingModelHLSL(
        const MaterialGraphIR& ir,
        const std::string& rawExpr,
        std::string& outHLSL,
        MaterialGraphDiagnostic* outError = nullptr);

    KITE_API void RegisterShadingModelFromExpressionNodes(MaterialNodeRegistry& registry);
    KITE_API void RegisterShadingModelFromExpressionLowerings(MaterialHLSLRegistry& registry);

} // namespace Kite
