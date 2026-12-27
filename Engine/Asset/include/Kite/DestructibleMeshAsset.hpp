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
#include <glm/glm.hpp>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Kite {

    constexpr uint32_t kDestructibleMaxHullVertices = 24u;
    constexpr uint32_t kDestructibleSchemaVersion = 1u;

    enum class FractureMode : uint8_t {
        VoronoiUniform = 0,
        VoronoiRadial = 1,
        BrickMasonry = 2,
        PlanarSlice = 3
    };

    struct DestructibleChunkVertex {
        glm::vec3 Position{0.0f};
        glm::vec3 Normal{0.0f, 1.0f, 0.0f};
        glm::vec3 Tangent{1.0f, 0.0f, 0.0f};
        glm::vec2 UV{0.0f};
        uint32_t MaterialSlot = 0u; // 0 = exterior, 1 = interior cut face
    };

    struct DestructibleChunkDesc {
        uint32_t ChunkId = 0u;
        uint32_t ParentClusterId = 0xFFFFFFFFu;
        uint8_t Level = 2u;       // 0 = intact root, 1 = macro cluster, 2 = leaf debris chunk
        uint8_t IsAnchor = 0u;    // 1 = grounded/supported anchor chunk
        uint16_t Reserved = 0u;
        glm::vec3 Centroid{0.0f};
        glm::vec3 BoundsMin{0.0f};
        glm::vec3 BoundsMax{0.0f};
        float Volume = 0.0f;
        float Mass = 1.0f;
        uint32_t VertexOffset = 0u;
        uint32_t VertexCount = 0u;
        uint32_t IndexOffset = 0u;
        uint32_t IndexCount = 0u;
        uint32_t HullVertexOffset = 0u;
        uint32_t HullVertexCount = 0u; // guaranteed <= 24
        uint32_t CookedHullBlobOffset = 0u;
        uint32_t CookedHullBlobSize = 0u;
    };

    struct DestructibleGraphEdge {
        uint32_t ChunkA = 0u;
        uint32_t ChunkB = 0u;
        float SharedArea = 0.0f;
        float Weight = 0.0f;
    };

    struct DestructibleConnectivityGraph {
        std::vector<uint32_t> RowOffsets; // size = ChunkCount + 1
        std::vector<uint32_t> Neighbors;
        std::vector<float> EdgeWeights;
        std::vector<float> SharedAreas;

        KITE_API void BuildFromEdges(uint32_t chunkCount, const std::vector<DestructibleGraphEdge>& edges);
        uint32_t GetChunkCount() const { return RowOffsets.empty() ? 0u : static_cast<uint32_t>(RowOffsets.size() - 1u); }
        uint32_t GetEdgeCount() const { return static_cast<uint32_t>(Neighbors.size()); }
    };

    struct DestructibleFracSectionEntry {
        char Tag[4]{0, 0, 0, 0}; // "CHNK", "GEOM", "HULL", "GRPH"
        uint32_t Offset = 0u;
        uint32_t CompressedSize = 0u;
        uint32_t UncompressedSize = 0u;
    };

    struct DestructibleFracHeader {
        char Magic[8]{'K', 'T', 'D', 'C', 'F', 'R', 'A', 'C'};
        uint32_t Version = kDestructibleSchemaVersion;
        uint32_t FractureMode = 0u;
        uint32_t Seed = 0u;
        uint32_t ChunkCount = 0u;
        uint32_t AnchorCount = 0u;
        uint32_t MaxHullVertexCount = 0u;
        uint32_t VertexCount = 0u;
        uint32_t IndexCount = 0u;
        uint32_t EdgeCount = 0u;
        float BoundsMin[3]{0.0f, 0.0f, 0.0f};
        float BoundsMax[3]{0.0f, 0.0f, 0.0f};
        uint32_t Flags = 0u;
        DestructibleFracSectionEntry Sections[4]{}; // 0=CHNK, 1=GEOM, 2=HULL, 3=GRPH
    };

    struct DestructibleAssetStats {
        uint32_t ChunkCountL0 = 0u;
        uint32_t ChunkCountL1 = 0u;
        uint32_t ChunkCountL2 = 0u;
        uint32_t AnchorCount = 0u;
        uint32_t ExteriorTriangles = 0u;
        uint32_t InteriorTriangles = 0u;
        uint32_t MaxHullVertices = 0u;
        uint32_t CsrDirectedEdges = 0u;
        uint32_t CookedHullBytes = 0u;
        uint64_t UncompressedBytes = 0ull;
        uint64_t CompressedBytes = 0ull;
    };

    struct DestructibleMeshData {
        uint32_t SchemaVersion = kDestructibleSchemaVersion;
        std::string Name;
        std::string SourceMeshPath;
        std::string FracBinPath;
        std::string ExteriorMaterialPath;
        std::string InteriorMaterialPath;
        FractureMode Mode = FractureMode::VoronoiUniform;
        uint32_t Seed = 1337u;
        float ClusterDamageThreshold[3]{25.0f, 45.0f, 15.0f};
        glm::vec3 BoundsMin{-0.5f};
        glm::vec3 BoundsMax{0.5f};

        std::vector<DestructibleChunkDesc> Chunks;
        std::vector<DestructibleChunkVertex> Vertices;
        std::vector<uint32_t> Indices;
        std::vector<glm::vec3> HullVertices;
        std::vector<uint8_t> CookedHullBlobs;
        DestructibleConnectivityGraph Graph;

        KITE_API DestructibleAssetStats ComputeStats(uint64_t compressedFileBytes = 0ull) const;
        KITE_API bool IsValid(std::string* outError = nullptr) const;

        KITE_API bool SerializeFracBinToBytes(std::vector<uint8_t>& outBytes, std::string* outError = nullptr) const;
        KITE_API bool DeserializeFracBinFromBytes(const uint8_t* data, size_t size, std::string* outError = nullptr);
        KITE_API bool SaveFracBin(const std::filesystem::path& path, std::string* outError = nullptr) const;
        KITE_API bool LoadFracBin(const std::filesystem::path& path, std::string* outError = nullptr);

        KITE_API static bool InspectFracBinHeader(const std::filesystem::path& path,
                                                  DestructibleFracHeader& outHeader,
                                                  uint64_t& outFileSize,
                                                  std::string* outError = nullptr);

        KITE_API std::string SerializeAssetDSL() const;
        KITE_API bool DeserializeAssetDSL(const std::string& dslText, std::string* outError = nullptr);

        KITE_API static const char* FractureModeToString(FractureMode mode);
        KITE_API static FractureMode StringToFractureMode(const std::string& str);
    };

} // namespace Kite
