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

#include <Kite/Project.hpp>
#include <Kite/TextureCooker.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Kite {

    struct FoliageImpostorBakeRequest {
        std::string SpeciesId = "OakTree";
        std::vector<float> VerticesXYZ;
        std::vector<float> NormalsXYZ;
        std::vector<float> ColorsRGBA;
        std::vector<float> UVs;
        std::vector<uint32_t> Indices;
        std::vector<uint8_t> AlbedoTextureRGBA;
        uint32_t AlbedoTextureWidth = 0u;
        uint32_t AlbedoTextureHeight = 0u;
        std::vector<uint8_t> NormalTextureRGBA;
        uint32_t NormalTextureWidth = 0u;
        uint32_t NormalTextureHeight = 0u;
        float AlphaCutoff = 0.5f;
        std::string MeshPath;
        std::string MaterialPath;
        bool PreferGPUCapture = false;
        std::array<float, 3> BaseColorRGB{ 0.25f, 0.52f, 0.18f };
        uint32_t TileResolution = 64u;
        uint32_t GridSize = 8u;
        bool HighQualityBC7 = false;
        ProjectCookProfileConfig Profile{};
        uint64_t SourceUUID = 0ull;
    };

    struct FoliageImpostorBakeResult {
        bool Success = false;
        bool UsedGPUCapture = false;
        uint32_t AtlasWidth = 0u;
        uint32_t AtlasHeight = 0u;
        uint32_t GridSize = 8u;
        std::vector<uint8_t> AlbedoKiteTex;
        std::vector<uint8_t> NormalKiteTex;
        std::vector<uint8_t> DepthKiteTex;
        std::string ErrorMessage;
    };

    // Pure CPU & optional RHI GPU octahedral foliage impostor atlas baker.
    // Produces BC7 Albedo, BC5 Normal, and Linear Depth .kitetex payloads.
    class FoliageImpostorBaker {
    public:
        static glm::vec3 OctahedralHemiDecode(float u, float v) noexcept;

        static FoliageImpostorBakeResult BakeToMemory(const FoliageImpostorBakeRequest& request);

        static FoliageImpostorBakeResult BakeToMemoryGPU(const FoliageImpostorBakeRequest& request);

        static FoliageImpostorBakeResult BakeToFiles(const FoliageImpostorBakeRequest& request,
                                                     const std::filesystem::path& albedoOutPath,
                                                     const std::filesystem::path& normalOutPath,
                                                     const std::filesystem::path& depthOutPath);
    };

} // namespace Kite
