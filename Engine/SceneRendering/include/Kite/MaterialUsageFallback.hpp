#pragma once

#include <Kite/Export.hpp>
#include <Kite/MaterialUsageFlags.hpp>
#include <cstdint>
#include <string_view>

namespace Kite {

    // Records a missing MaterialGraph usage flag at runtime.
    // Returns true and logs a warning ONLY on the first occurrence per (materialPath, requiredFlag).
    KITE_API bool RecordMissingMaterialUsageFallback(std::string_view materialPath,
                                                      MaterialUsageFlag requiredFlag);
    KITE_API void ResetMaterialUsageFallbackLogForTests();
    KITE_API uint64_t GetMaterialUsageFallbackCountForTests();

} // namespace Kite
