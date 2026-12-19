#pragma once

#include <Kite/Export.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>

#include <cstdint>

namespace Kite {

    inline constexpr uint32_t kMaxLocalFogVolumesPerFrame = 64u;
    inline constexpr uint32_t kMaxLocalFogVolumesPerFroxel = 4u;
    inline constexpr uint32_t kMaxVolumeMaterialTextures = 16u;

    /// Returns true if a Volume MaterialGraph uses Time, non-zero Panner/Rotator,
    /// or CustomHLSL referencing g_KiteGraphTime / KITE_TIME.
    KITE_API bool IsVolumeMaterialTimeVarying(const MaterialGraphDocument& document);
    KITE_API bool IsVolumeMaterialTimeVaryingFromIR(const MaterialGraphIR& ir);

    /// Validates that `document` is a valid Domain="Volume" MaterialGraph.
    KITE_API bool ValidateVolumeMaterialGraph(const MaterialGraphDocument& document,
                                              MaterialGraphDiagnostic* outError = nullptr,
                                              const MaterialNodeRegistry& definitions = MaterialNodeRegistry::Builtins());

} // namespace Kite
