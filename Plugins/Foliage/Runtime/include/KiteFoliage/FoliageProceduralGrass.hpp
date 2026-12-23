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
#include <KiteFoliage/FoliageScatterEngine.hpp>
#include <KiteFoliage/NativeFoliage.hpp>

#include <atomic>
#include <cstdint>
#include <vector>

namespace KiteFoliage {

class FoliageProceduralGrassStreamer {
public:
    static constexpr float kDefaultTileSizeMeters = 32.0f;

    static void CollectCanopyOccluders(const std::vector<FoliageSpatialCell>& cells,
                                       const std::vector<FoliageSpeciesRuntimeDesc>& palette,
                                       std::vector<CanopyOccluderDisc>& outDiscs);

    static bool GenerateTileSync(const ScatterEnvironmentContext& env,
                                 const std::vector<FoliageSpeciesRuntimeDesc>& palette,
                                 const std::vector<CanopyOccluderDisc>& canopyDiscs,
                                 std::int32_t tileX,
                                 std::int32_t tileZ,
                                 float tileSizeMeters,
                                 std::uint32_t seedOffset,
                                 ProceduralGrassTile& outTile);

    static void UpdateRing(NativeFoliageVolume& volume,
                           const Kite::SDK::RuntimeServices* services,
                           const Kite::SDK::ProceduralGeometryService* procGeo,
                           std::uint64_t owner,
                           const ScatterEnvironmentContext& env,
                           double anchorX,
                           double anchorZ,
                           bool asyncWorkers,
                           std::atomic<std::uint32_t>* outPendingJobs = nullptr);
};

} // namespace KiteFoliage
