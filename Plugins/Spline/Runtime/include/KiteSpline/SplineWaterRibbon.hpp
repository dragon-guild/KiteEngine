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
#include <KiteSpline/NativeSpline.hpp>
#include <KiteSpline/SplineCurve.hpp>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace KiteSpline {

struct WaterRibbonSegmentCache {
    float WorldCenter[3]{0.0f, 0.0f, 0.0f};
    float TangentXZ[2]{0.0f, 1.0f};
    float HalfWidth = 4.0f;
    float Depth = 2.0f;
};

struct NativeWaterRibbon {
    std::uint64_t TargetSplineEntityUUID = 0u; // 0 = sibling kite.spline/Spline on same entity
    float Width = 0.0f;                        // <= 0 inherits spline sample Width
    float Depth = 2.0f;
    float FlowSpeed = 1.5f;
    float BuoyancyDensity = 1000.0f;
    float DragCoefficient = 1.2f;
    float ShorelineBlendWidth = 1.0f;
    float SurfaceOffsetY = 0.0f;
    std::string MaterialPath;
    std::string SurfaceTag = "Water";
    bool EnableSensor = true;
    bool ExportNavWater = true;

    // Transient runtime handles (never serialized)
    bool Running = false;
    bool GeometryDirty = true;
    std::uint64_t SceneId = 0u;
    std::uint64_t EntityId = 0u;
    std::uint64_t RenderProxyId = 0u;
    std::uint64_t RendererWaterId = 0u;
    std::uint64_t SensorBodyId = 0u;
    std::uint32_t CachedVertexCount = 0u;
    std::uint32_t CachedIndexCount = 0u;
    std::array<float, 3> CachedBoundsMin{0.0f, 0.0f, 0.0f};
    std::array<float, 3> CachedBoundsMax{0.0f, 0.0f, 0.0f};
    std::vector<WaterRibbonSegmentCache> CachedSegments;

    bool Valid() const noexcept;
    bool Read(const std::string& text);
    std::string Write() const;
    void RemapEntities(const Kite::SDK::EntityRemap* remaps, std::uint32_t count) noexcept;
};

struct BuiltWaterRibbonMesh {
    std::vector<Kite::SDK::ProceduralVertexPOD> Vertices;
    std::vector<std::uint32_t> Indices;
    std::vector<float> SensorVerticesXYZ;
    std::vector<std::uint32_t> SensorIndices;
    std::vector<std::uint32_t> SensorSurfaceTagIds;
    std::vector<WaterRibbonSegmentCache> WorldSegments;
    float LocalBoundsMin[3]{0.0f, 0.0f, 0.0f};
    float LocalBoundsMax[3]{0.0f, 0.0f, 0.0f};
    std::uint32_t CurvatureSubdividedCount = 0u;
};

struct SplineWaterRibbonBuilder {
    static bool Build(const NativeWaterRibbon& ribbon,
                      const NativeSpline& sourceSpline,
                      const Kite::SDK::Transform& ribbonEntityWorldXf,
                      const Kite::SDK::Transform& splineEntityWorldXf,
                      const Kite::SDK::WorldQueryService* worldQuery,
                      std::uint64_t owner,
                      std::uint32_t waterSurfaceTagId,
                      BuiltWaterRibbonMesh& outMesh);
};

} // namespace KiteSpline
