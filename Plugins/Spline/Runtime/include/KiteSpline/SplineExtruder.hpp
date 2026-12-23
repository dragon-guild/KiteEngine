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
#include <vector>

namespace KiteSpline {

struct ExtrudedMeshLOD {
    std::vector<Kite::SDK::ProceduralVertexPOD> Vertices;
    std::vector<std::uint32_t> Indices;
    std::vector<std::uint32_t> PerTriangleSurfaceTagIds;
    float MaxDistance = 0.0f;
};

struct ExtrudedMeshChunk {
    std::uint32_t ChunkIndex = 0u;
    std::uint32_t MaterialSlot = 0u;
    float LocalBoundsMin[3]{0.0f, 0.0f, 0.0f};
    float LocalBoundsMax[3]{0.0f, 0.0f, 0.0f};
    std::vector<ExtrudedMeshLOD> LODs;
};

struct ExtrudedSplineResult {
    std::vector<ExtrudedMeshLOD> LODs;
    std::vector<ExtrudedMeshChunk> Chunks;
    float LocalBoundsMin[3]{0.0f, 0.0f, 0.0f};
    float LocalBoundsMax[3]{0.0f, 0.0f, 0.0f};
    std::vector<float> PhysicsVerticesXYZ;
    std::vector<std::uint32_t> PhysicsIndices;
    std::vector<std::uint32_t> PhysicsSurfaceTagIds;
};

class SplineExtruder {
public:
    static std::vector<SplineProfileVertex> BuildProfileVertices(
        SplineProfileKind kind,
        float halfWidth,
        const std::vector<SplineProfileVertex>& customProfile);

    static std::vector<float> SampleAdaptiveDistances(
        const SplineArcLengthTable& table,
        float baseStep,
        float curvatureTolerance);

    static ExtrudedSplineResult Build(
        const NativeSpline& spline,
        std::uint32_t lodCount = 3u);
};

} // namespace KiteSpline
