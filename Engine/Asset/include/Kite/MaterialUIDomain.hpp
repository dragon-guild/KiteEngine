#pragma once

#include <Kite/Export.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>

#include <cstdint>

namespace Kite {

    inline constexpr uint32_t kMaxUIMaterialTextures = 16u;
    inline constexpr uint32_t kMaxUIMaterialParamBytes = 256u;

    /// Returns true if a UI MaterialGraph uses Time, non-zero Panner/Rotator,
    /// or CustomHLSL referencing g_KiteGraphTime / KITE_TIME.
    KITE_API bool IsUIMaterialTimeVarying(const MaterialGraphDocument& document);
    KITE_API bool IsUIMaterialTimeVaryingFromIR(const MaterialGraphIR& ir);

    /// Validates that `document` is a valid Domain="UI" MaterialGraph.
    KITE_API bool ValidateUIMaterialGraph(const MaterialGraphDocument& document,
                                          MaterialGraphDiagnostic* outError = nullptr,
                                          const MaterialNodeRegistry& definitions = MaterialNodeRegistry::Builtins());

} // namespace Kite
