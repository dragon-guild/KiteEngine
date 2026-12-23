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
#include <Kite/PluginSDK.hpp>
#include <KiteFoliage/FoliageContainer.hpp>
#include <KiteFoliage/FoliageScatterEngine.hpp>
#include <KiteFoliage/NativeFoliage.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace KiteFoliage {

struct CellStreamingStats {
    std::uint32_t TotalCellCount = 0u;
    std::uint32_t ResidentCellCount = 0u;
    std::uint32_t PendingAsyncJobs = 0u;
};

class FoliageCellManager {
public:
    static bool RebuildCellAsync(const Kite::SDK::RuntimeServices* services,
                                 std::uint64_t owner,
                                 NativeFoliageVolume* volume,
                                 const std::shared_ptr<std::atomic<bool>>& volumeAliveFlag,
                                 const ScatterEnvironmentContext& env,
                                 std::int32_t cellX,
                                 std::int32_t cellZ,
                                 std::uint32_t seedOffset,
                                 std::atomic<std::uint32_t>* outCompletedCounter = nullptr);

    static void UpdateStreamingResidency(NativeFoliageVolume& volume,
                                         const Kite::SDK::ProceduralGeometryService* procGeo,
                                         const Kite::SDK::AssetIOService* assetIO,
                                         std::uint64_t owner,
                                         float observerX,
                                         float observerZ);

    static void UpdateStreamingResidencyD(NativeFoliageVolume& volume,
                                          const Kite::SDK::RuntimeServices* services,
                                          const Kite::SDK::ProceduralGeometryService* procGeo,
                                          const Kite::SDK::AssetIOService* assetIO,
                                          std::uint64_t owner,
                                          double observerX,
                                          double observerZ,
                                          bool asyncLoad = false,
                                          std::atomic<std::uint32_t>* outPendingJobs = nullptr);

    static CellStreamingStats ComputeStats(const NativeFoliageVolume& volume,
                                           std::uint32_t pendingAsyncJobs = 0u);

    static FoliageSpatialCell* FindCell(NativeFoliageVolume& volume, std::int32_t cellX, std::int32_t cellZ);
    static void MergeBuiltCell(NativeFoliageVolume& volume, FoliageSpatialCell built);
};

} // namespace KiteFoliage
