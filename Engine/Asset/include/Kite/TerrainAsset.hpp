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
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#include <glm/glm.hpp>

namespace Kite {

    struct TerrainLayerDesc {
        std::string Name = "Layer";
        std::string AlbedoPath;
        std::string NormalPath;
        std::string ORMPath;
        float TilingScale = 0.25f;
        float RoughnessScale = 1.0f;
        float MetallicScale = 0.0f;
        std::string SurfaceTag = "default";
        glm::vec3 GroundAlbedoRGB{ 0.5f, 0.5f, 0.5f };
        float SlopeMinDeg = 0.0f;
        float SlopeMaxDeg = 90.0f;
        float HeightMin = -10000.0f;
        float HeightMax = 10000.0f;
    };

    struct TerrainAsset {
        std::string Name = "NewTerrain";
        glm::vec2 Size{ 1024.0f, 1024.0f };
        float HeightScale = 60.0f;
        std::string Heightmap;
        std::vector<std::string> Layers;

        std::string DataPath;
        std::string MaterialPath;
        uint32_t ResolutionX = 65u;
        uint32_t ResolutionZ = 65u;
        uint32_t ChunkSize = 33u;
        float Spacing = 1.0f;
        float MinHeight = 0.0f;
        float MaxHeight = 60.0f;
        std::vector<TerrainLayerDesc> LayerDescs;

        KITE_API static bool Load(const std::filesystem::path& filepath, TerrainAsset& outAsset);
        KITE_API static bool Save(const std::filesystem::path& filepath, const TerrainAsset& asset);
        KITE_API static std::string Serialize(const TerrainAsset& asset);
        KITE_API static bool Deserialize(std::string_view source, TerrainAsset& outAsset);
    };

} // namespace Kite
