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

#include <Kite/DestructibleMeshAsset.hpp>
#include <glm/glm.hpp>
#include <cstdint>
#include <string>

namespace Kite {

    struct KiteMeshSource;

    struct FractureRequest {
        std::string Name = "Destructible";
        std::string SourceMeshPath;
        const KiteMeshSource* SourceMesh = nullptr;
        std::string ExteriorMaterialPath;
        std::string InteriorMaterialPath;
        glm::vec3 BoundsMin{-1.5f, 0.0f, -0.25f};
        glm::vec3 BoundsMax{1.5f, 3.0f, 0.25f};
        FractureMode Mode = FractureMode::VoronoiUniform;
        uint32_t Seed = 1337u;
        uint32_t SiteCount = 16u;
        glm::vec3 RadialCenter{0.0f, 1.5f, 0.0f};
        glm::ivec3 BrickGrid{6, 6, 1};
        uint32_t SliceCount = 6u;
        float AnchorHeightThreshold = 0.35f; // local Y offset from BoundsMin.y
        bool UseAnchorBox = false;
        glm::vec3 AnchorBoxMin{0.0f};
        glm::vec3 AnchorBoxMax{0.0f};
        float MaterialDensity = 2400.0f;
        float EdgeStrengthPerArea = 80.0f;
        float InteriorNoiseAmplitude = 0.022f; // 3D facet roughness on interior cut planes; 0 disables subdivision
        bool CookPhysicsHulls = true;
    };

    class FractureGenerator {
    public:
        static bool Generate(const FractureRequest& request,
                             DestructibleMeshData& outData,
                             std::string* outError = nullptr);
        static bool GenerateStandalone(const FractureRequest& request,
                                       DestructibleMeshData& outData,
                                       std::string* outError = nullptr);
    };

} // namespace Kite
