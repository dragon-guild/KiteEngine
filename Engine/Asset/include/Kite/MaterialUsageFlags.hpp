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
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    struct MaterialGraphDocument;

    enum class MaterialUsageFlag : uint32_t {
        None             = 0u,
        StaticMesh       = 1u << 0,
        SkeletalMesh     = 1u << 1,
        Nanite           = 1u << 2,
        Particles        = 1u << 3,
        Terrain          = 1u << 4,
        InstancedFoliage = 1u << 5,
        SplineMesh       = 1u << 6,
        Decal            = 1u << 7,
        All              = 0xFFu
    };

    inline constexpr uint32_t operator|(MaterialUsageFlag a, MaterialUsageFlag b) noexcept {
        return static_cast<uint32_t>(a) | static_cast<uint32_t>(b);
    }

    inline constexpr uint32_t operator|(uint32_t a, MaterialUsageFlag b) noexcept {
        return a | static_cast<uint32_t>(b);
    }

    inline constexpr uint32_t operator&(uint32_t a, MaterialUsageFlag b) noexcept {
        return a & static_cast<uint32_t>(b);
    }

    KITE_API const char* MaterialUsageFlagName(MaterialUsageFlag flag);
    KITE_API bool TryParseMaterialUsageFlag(std::string_view name, MaterialUsageFlag& outFlag);
    KITE_API uint32_t MaterialUsageMaskFromList(const std::vector<std::string>& usage);
    KITE_API std::vector<std::string> MaterialUsageListFromMask(uint32_t mask);

    // Returns true when !hasExplicitUsage so legacy v1 empty-Usage assets stay 100% compatible.
    KITE_API bool HasMaterialUsage(uint32_t usageMask, bool hasExplicitUsage, MaterialUsageFlag requiredFlag);

    // Ensures `flag` is present in `doc.Usage` (sorted, deduplicated).
    // Returns true if valid flag (or added); sets `*outModified = true` only when mutated.
    KITE_API bool EnsureMaterialUsageFlag(MaterialGraphDocument& doc,
                                          MaterialUsageFlag flag,
                                          bool* outModified = nullptr);

} // namespace Kite
