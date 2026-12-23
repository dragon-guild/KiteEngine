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
#include <Kite/Contracts/WorldPluginContracts.hpp>
#include <KiteWater/NativeWater.hpp>

#include <cstdint>
#include <vector>

namespace KiteWater {

struct WaterBuiltMesh {
    std::vector<Kite::SDK::ProceduralVertexPOD> Vertices;
    std::vector<std::uint32_t> Indices;
    float LocalBoundsMin[3]{0.0f, 0.0f, 0.0f};
    float LocalBoundsMax[3]{0.0f, 0.0f, 0.0f};
    double SnappedOriginD[3]{0.0, 0.0, 0.0};
};

// Builds an LWC-snapped camera-centered concentric clipmap mesh with skirt + smooth geomorphing weights.
bool BuildOceanClipmapMesh(const NativeOceanWater& ocean,
                           double cameraWorldX,
                           double cameraWorldZ,
                           WaterBuiltMesh& outMesh);

// Builds a closed concave/convex lake polygon mesh with shoreline edge subdivision and terrain depth attributes.
bool BuildLakeBasinMesh(const NativeLakeWater& lake,
                        const Kite::SDK::WorldQueryService* worldQuery,
                        std::uint64_t ownerId,
                        WaterBuiltMesh& outMesh);

// Non-destructively carves a closed Lake boundary into overlapping Terrain heightmaps via PluginBus.
bool CarveLakeBasinIntoTerrain(const NativeLakeWater& lake,
                               const Kite::SDK::PluginBusService* bus,
                               std::uint64_t ownerId,
                               bool forceRecarve = false);

} // namespace KiteWater
