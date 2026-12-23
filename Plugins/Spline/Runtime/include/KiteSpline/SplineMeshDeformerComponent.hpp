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
#include <array>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <vector>

namespace KiteSpline {

// Standalone 3D mesh deformer component for bending pipes, cables, rails, and fences along a Spline.
struct NativeSplineMeshDeformer {
    std::uint64_t TargetSplineEntityUUID = 0u;
    std::string MeshPath;
    std::string MaterialPath;
    std::string StartCapMeshPath;
    std::string EndCapMeshPath;
    SplineDeformAxis DeformAxis = SplineDeformAxis::AutoLongest;
    float Spacing = 0.0f;
    bool ScaleToWidth = false;
    float LateralOffset = 0.0f;
    float VerticalOffset = 0.0f;
    float RangeStart = 0.0f;
    float RangeEnd = 1.0f;
    float ChunkLength = 64.0f;
    bool GenerateCollider = true;

    // Transient runtime handles (never serialized).
    bool Running = false;
    bool GeometryDirty = true;
    std::uint64_t SceneId = 0u;
    std::uint64_t EntityId = 0u;
    std::uint64_t RenderProxyId = 0u;
    std::vector<std::uint64_t> ChunkRenderProxyIds;
    std::uint64_t PhysicsBodyId = 0u;
    std::array<float, 3> CachedBoundsMin{0.0f, 0.0f, 0.0f};
    std::array<float, 3> CachedBoundsMax{0.0f, 0.0f, 0.0f};

    bool Valid() const noexcept {
        if (static_cast<std::uint32_t>(DeformAxis) > static_cast<std::uint32_t>(SplineDeformAxis::NegX)) {
            return false;
        }
        if (!std::isfinite(Spacing) || Spacing < 0.0f || Spacing > 100000.0f) return false;
        if (!std::isfinite(LateralOffset) || std::abs(LateralOffset) > 10000.0f) return false;
        if (!std::isfinite(VerticalOffset) || std::abs(VerticalOffset) > 10000.0f) return false;
        if (!std::isfinite(RangeStart) || RangeStart < 0.0f || RangeStart > 1.0f) return false;
        if (!std::isfinite(RangeEnd) || RangeEnd < 0.0f || RangeEnd > 1.0f || RangeStart > RangeEnd) return false;
        if (!std::isfinite(ChunkLength) || ChunkLength < 0.0f || ChunkLength > 100000.0f) return false;
        return true;
    }

    bool Read(const std::string& text) {
        std::istringstream in(text);
        in.imbue(std::locale::classic());
        std::string tag;
        if (!(in >> tag) || tag != "spline-deformer-v1") return false;

        NativeSplineMeshDeformer parsed;
        std::uint32_t axisU32 = 0u;
        std::uint32_t scaleWidthU32 = 0u;
        std::uint32_t colliderU32 = 1u;
        std::string meshTok, matTok, startCapTok, endCapTok;

        if (!(in >> parsed.TargetSplineEntityUUID >> meshTok >> matTok >> startCapTok >> endCapTok
                 >> axisU32 >> parsed.Spacing >> scaleWidthU32 >> parsed.LateralOffset >> parsed.VerticalOffset
                 >> parsed.RangeStart >> parsed.RangeEnd >> parsed.ChunkLength >> colliderU32)) {
            return false;
        }
        if (axisU32 > static_cast<std::uint32_t>(SplineDeformAxis::NegX)) return false;
        if (!detail::DecodeHexToken(meshTok, parsed.MeshPath) ||
            !detail::DecodeHexToken(matTok, parsed.MaterialPath) ||
            !detail::DecodeHexToken(startCapTok, parsed.StartCapMeshPath) ||
            !detail::DecodeHexToken(endCapTok, parsed.EndCapMeshPath)) {
            return false;
        }

        parsed.DeformAxis = static_cast<SplineDeformAxis>(axisU32);
        parsed.ScaleToWidth = (scaleWidthU32 != 0u);
        parsed.GenerateCollider = (colliderU32 != 0u);

        in >> std::ws;
        if (!in.eof() || !parsed.Valid()) return false;
        *this = std::move(parsed);
        GeometryDirty = true;
        return true;
    }

    std::string Write() const {
        if (!Valid()) return {};
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::setprecision(9)
            << "spline-deformer-v1 "
            << TargetSplineEntityUUID << ' '
            << detail::EncodeHexToken(MeshPath) << ' '
            << detail::EncodeHexToken(MaterialPath) << ' '
            << detail::EncodeHexToken(StartCapMeshPath) << ' '
            << detail::EncodeHexToken(EndCapMeshPath) << ' '
            << static_cast<std::uint32_t>(DeformAxis) << ' '
            << Spacing << ' '
            << (ScaleToWidth ? 1u : 0u) << ' '
            << LateralOffset << ' '
            << VerticalOffset << ' '
            << RangeStart << ' '
            << RangeEnd << ' '
            << ChunkLength << ' '
            << (GenerateCollider ? 1u : 0u);
        return out.str();
    }

    void RemapEntities(const Kite::SDK::EntityRemap* remaps, std::uint32_t count) noexcept {
        if (!remaps || count == 0u || TargetSplineEntityUUID == 0u) return;
        for (std::uint32_t i = 0u; i < count; ++i) {
            if (remaps[i].Source == TargetSplineEntityUUID) {
                TargetSplineEntityUUID = remaps[i].Destination;
                break;
            }
        }
    }
};

} // namespace KiteSpline
