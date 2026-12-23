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

#include <Kite/AssetImportCommon.hpp>

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Kite {

    struct TerrainLayerOverrideSpec {
        uint32_t LayerIndex = 0;
        std::string Name;
        std::string MaterialPath;
        std::string AlbedoPath;
        std::string NormalPath;
        std::string ORMPath;
        bool HasTiling = false;
        float TilingScale = 0.25f;
        bool HasColor = false;
        std::array<float, 3> GroundAlbedoRGB{ 0.5f, 0.5f, 0.5f };
    };

    struct TerrainImportRequest {
        std::filesystem::path ProjectPath;         // Required path to .kiteproj
        std::filesystem::path SourcePath;          // Required path to 16-bit PNG or .r16/.raw heightmap
        uint32_t RawWidth = 0;                     // Required for .r16/.raw
        uint32_t RawDepth = 0;                     // Required for .r16/.raw
        bool RawBigEndian = false;

        std::string AssetName;                     // Optional clean base name
        std::filesystem::path OutputRelativePath;  // Optional .kiteterrain path relative to AssetDir

        uint32_t ChunkSize = 33u;                  // 33 or 65
        uint32_t SplatResolution = 64u;            // 8..256
        float Spacing = 1.0f;                      // Vertex spacing (meters)
        float Elevation = 0.0f;                    // Base Y offset (meters)
        float MinHeight = 0.0f;                    // Minimum height (meters)
        float MaxHeight = 512.0f;                  // Maximum height (meters)
        bool EnableClipmap = false;                // Enable M49 GPUHeightfieldClipmap
        bool EnableStreaming = false;              // Enable chunk disk streaming in scene component
        bool AutoSplat = false;                    // Compute height+slope splat weights across layers
        std::string BiomePreset;                   // Optional biome layer preset (e.g. "island")
        std::vector<TerrainLayerOverrideSpec> LayerOverrides;

        std::filesystem::path SplatBank0Path;      // Optional raw RGBA8 splatmap (Layers 0..3)
        std::filesystem::path SplatBank1Path;      // Optional raw RGBA8 splatmap (Layers 4..7)
        uint32_t SplatWidth = 0;
        uint32_t SplatHeight = 0;

        std::filesystem::path ScenePath;           // Optional target .kitescene
        bool CreateSceneIfMissing = false;
        bool ReplaceExistingEntity = false;
        bool AddSkyRig = false;                    // Add Physical Sky + Directional Sun if missing in scene
        bool AddOcean = false;                     // Add kite.water/Ocean entity if missing in scene
        double OceanSeaLevelY = 1.25;              // Ocean water surface Y level (meters)
        std::string EntityTag = "Terrain";
        glm::vec3 Position{ 0.0f, 0.0f, 0.0f };

        bool SkipExisting = false;
        bool RunLint = true;
        bool DryRun = false;
        std::filesystem::path EnginePluginRoot;
    };

    struct TerrainImportResult {
        bool Success = false;
        bool DryRun = false;
        std::string ErrorMessage;

        std::filesystem::path ProjectPath;
        std::filesystem::path AssetDirectory;
        std::string ResolvedName;

        std::filesystem::path SourcePath;
        std::filesystem::path DestinationPath;
        std::string DestinationVfs;
        std::filesystem::path ScenePath;

        uint32_t Width = 0;
        uint32_t Depth = 0;
        uint32_t ChunkSize = 33;
        uint32_t ChunksX = 0;
        uint32_t ChunksZ = 0;
        uint32_t SplatResolution = 64;
        float Spacing = 1.0f;
        float MinHeight = 0.0f;
        float MaxHeight = 512.0f;
        bool EnableClipmap = false;
        bool EnableStreaming = false;

        uint64_t SpawnedEntityUUID = 0;
        std::string SpawnedEntityTag;

        bool LintExecuted = false;
        bool LintPassed = true;
        size_t LintErrorCount = 0;
        size_t LintWarningCount = 0;
        AssetLintReport LintReport;

        std::string FormatText() const;
        std::string FormatJsonV1() const;
    };

    class TerrainImporter {
    public:
        static TerrainImportResult Import(const TerrainImportRequest& request);
    };

} // namespace Kite
