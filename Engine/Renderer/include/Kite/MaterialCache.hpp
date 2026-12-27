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
#include <Kite/Types.hpp>
#include <Kite/UUID.hpp>
#include <Kite/Material.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <filesystem>
#include <memory>
#include <string>
#include <functional>

namespace Kite {

    class MaterialCache {
    public:
        using UUIDPathResolver = std::function<std::filesystem::path(UUID)>;
        KITE_API static void SetUUIDPathResolver(UUIDPathResolver resolver);

        using PathUUIDResolver = std::function<UUID(const std::filesystem::path&)>;
        KITE_API static void SetPathUUIDResolver(PathUUIDResolver resolver);

        // Material Cache
        KITE_API static std::shared_ptr<Material> GetMaterial(const std::filesystem::path& path);
        KITE_API static std::shared_ptr<Material> GetMaterial(UUID uuid);
        // Read already loaded authoring values without loading, texture creation or cache mutation.
        KITE_API static std::shared_ptr<const Material> FindLoadedMaterial(const std::filesystem::path& path);
        KITE_API static void ReloadMaterial(UUID uuid);
        KITE_API static void ReloadMaterial(const std::filesystem::path& path);
        KITE_API static void ClearMaterialCache();

        // Multi-Backend RHI Material Cache
        KITE_API static std::shared_ptr<RHI::RHIMaterial> GetRHIMaterial(const std::filesystem::path& path);
        KITE_API static std::shared_ptr<RHI::RHIMaterial> GetRHIMaterial(UUID uuid);
        // Pure in-memory lookup of an already loaded RHI material (zero disk I/O).
        KITE_API static std::shared_ptr<RHI::RHIMaterial> FindLoadedRHIMaterial(const std::filesystem::path& path);
        KITE_API static void ClearRHIMaterialCache();

        // Monotonic counter incremented whenever MaterialCache contents or resolvers change.
        KITE_API static uint64_t GetMutationGeneration() noexcept;

        // Master Flush
        KITE_API static void ClearAll();
    };

}

