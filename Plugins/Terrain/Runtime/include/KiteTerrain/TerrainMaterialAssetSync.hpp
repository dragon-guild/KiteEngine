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
#include <array>
#include <cstdint>
#include <string>

namespace KiteTerrain {

struct NativeTerrain;
struct TerrainLayerInfo;

struct ResolvedTerrainMaterialAsset {
    std::string Name;
    std::string AlbedoPath;
    std::string NormalPath;
    std::string OrmPath;
    std::string HeightPath;
    std::string DetailNormalPath;
    std::string RoughnessPath;
    std::string MetallicPath;
    std::string AoPath;

    bool IsPackedOrm = false;
    bool PackedGeneratedOrm = false;
    bool HasHeightMap = false;
    bool PackOrmHeightInAlpha = false;

    std::array<float, 3> AlbedoRgb{1.0f, 1.0f, 1.0f};
    float TilingScale = 0.25f;
    float RoughnessScale = 1.0f;
    float MetallicScale = 0.0f;
    float NormalStrength = 1.0f;
    float HeightScale = 0.04f;
    float DisplacementMagnitude = 0.0f;
    float DisplacementCenter = 0.5f;
    std::uint32_t ReliefMode = 0u;
    std::uint64_t ContentHash = 0ull;
    std::string StatusMessage;
};

bool ResolveMaterialAssetForTerrainLayer(const Kite::SDK::AssetIOService* assetIO,
                                         std::uint64_t owner,
                                         const char* materialAssetPath,
                                         bool writePackedOrmPng,
                                         ResolvedTerrainMaterialAsset& outResult,
                                         std::string& outError);

bool ComputeMaterialAssetChainHash(const Kite::SDK::AssetIOService* assetIO,
                                   std::uint64_t owner,
                                   const std::string& materialAssetPath,
                                   std::uint64_t& outHash);

void ApplyResolvedMaterialAssetToLayer(TerrainLayerInfo& layer,
                                         const ResolvedTerrainMaterialAsset& resolved);

// Refreshes any TerrainLayerInfo whose MaterialPath is non-empty and SyncFromMaterialAsset == true.
// Returns true if one or more layers updated from modified .kiteasset sources.
bool SyncLinkedMaterialAssets(const Kite::SDK::AssetIOService* assetIO,
                              std::uint64_t owner,
                              NativeTerrain& terrain,
                              bool forceResync = false);

} // namespace KiteTerrain
