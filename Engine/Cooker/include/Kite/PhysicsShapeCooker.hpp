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

#include <Kite/AssetSerializer.hpp>
#include <Kite/CryptoHash.hpp>
#include <Kite/PhysicsMaterial.hpp>
#include <Kite/PhysicsShapeCache.hpp>
#include <Kite/Project.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Kite {

    struct PhysicsShapeCookRequest {
        PhysicsShapeKind Kind = PhysicsShapeKind::Mesh;
        glm::vec3 Scale{ 1.0f };
        float HullTolerance = 1.0e-3f;
        float MaxConvexRadius = 0.05f;
        PhysicsMaterial Material;
        uint64_t MaterialAssetID = 0;
        bool CookMaterialIntoShape = false;
        std::vector<uint32_t> PerTriangleSurfaceTagIds;
    };

    struct PhysicsShapeCookResult {
        bool Success = false;
        uint32_t JoltVersion = 0;
        uint32_t JoltFeatures = 0;
        uint32_t TriangleOrVertexCount = 0;
        glm::vec3 BoundsMin{ 0.0f };
        glm::vec3 BoundsMax{ 0.0f };
        uint32_t MaterialSlotCount = 0;
        std::vector<uint8_t> CookedBytes;
        std::string ErrorMessage;
    };

    /**
     * @brief Offline deterministic physics shape cooker emitting KTDC PHYS blobs (.kitephys).
     */
    class PhysicsShapeCooker {
    public:
        static constexpr uint32_t ProducerSchemaVersion = 1;

        static SHA256Digest ComputePhysicsShapeProductKey(uint64_t canonicalMeshUUID,
                                                          const std::string& normalizedMeshPath,
                                                          const SHA256Digest& meshSourceHash,
                                                          const SHA256Digest& cookProfileHash,
                                                          const PhysicsShapeCookRequest& request);

        static PhysicsShapeCookResult CookShapeBinary(const KiteMeshSource& source,
                                                      const SHA256Digest& productKey,
                                                      const PhysicsShapeCookRequest& request = {});

        static bool CookShapeToFile(const KiteMeshSource& source,
                                    const std::filesystem::path& outputPath,
                                    const SHA256Digest& productKey,
                                    const PhysicsShapeCookRequest& request = {},
                                    std::string* outError = nullptr,
                                    PhysicsShapeCookResult* outResult = nullptr);
    };

} // namespace Kite
