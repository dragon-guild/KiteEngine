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
