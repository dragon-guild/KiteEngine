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

#include "ClipmapRingMesh.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace Kite::Passes {

    namespace {

        void AppendGridSubmesh(uint32_t quads,
                               bool hollowCenter,
                               std::vector<RHI::RHIVertex3D>& ioVerts,
                               std::vector<uint32_t>& ioIndices,
                               uint32_t& outFirstIndex,
                               uint32_t& outIndexCount) {
            const uint32_t rowStride = quads + 1u;
            const uint32_t baseVert = static_cast<uint32_t>(ioVerts.size());
            outFirstIndex = static_cast<uint32_t>(ioIndices.size());

            const uint32_t q1 = quads / 4u;
            const uint32_t q3 = (quads * 3u) / 4u;

            for (uint32_t z = 0u; z <= quads; ++z) {
                const float tz = static_cast<float>(z) / static_cast<float>(quads);
                const float uz = tz * 2.0f - 1.0f;
                for (uint32_t x = 0u; x <= quads; ++x) {
                    const float tx = static_cast<float>(x) / static_cast<float>(quads);
                    const float ux = tx * 2.0f - 1.0f;
                    const float ringRadius = std::max(std::abs(ux), std::abs(uz));
                    // Color.r encodes smooth outer-band vertex morph eligibility (0 inside, 1 on outer fringe).
                    const float morphMask = std::clamp((ringRadius - 0.65f) / 0.35f, 0.0f, 1.0f);

                    RHI::RHIVertex3D v{};
                    v.Position = { ux, 0.0f, uz };
                    v.Normal   = { 0.0f, 1.0f, 0.0f };
                    v.Tangent  = { 1.0f, 0.0f, 0.0f, 1.0f };
                    v.TexCoord = { tx, tz };
                    v.Color    = { morphMask, 0.0f, 0.0f, 1.0f };
                    ioVerts.push_back(v);
                }
            }

            const uint32_t holePad = (quads >= 16u) ? 1u : 0u;
            for (uint32_t z = 0u; z < quads; ++z) {
                for (uint32_t x = 0u; x < quads; ++x) {
                    if (hollowCenter && x >= (q1 + holePad) && x < (q3 - holePad) &&
                        z >= (q1 + holePad) && z < (q3 - holePad)) {
                        continue;
                    }
                    const uint32_t i00 = baseVert + z * rowStride + x;
                    const uint32_t i10 = i00 + 1u;
                    const uint32_t i01 = i00 + rowStride;
                    const uint32_t i11 = i01 + 1u;
                    ioIndices.push_back(i00);
                    ioIndices.push_back(i01);
                    ioIndices.push_back(i10);
                    ioIndices.push_back(i10);
                    ioIndices.push_back(i01);
                    ioIndices.push_back(i11);
                }
            }

            // Downward outer perimeter skirts (Normal.y = -1.0 flags skirt drop in TerrainHeightfieldVis.hlsl)
            // preventing micro-cracks at coarser LOD ring borders.
            const uint32_t skirtStartVert = static_cast<uint32_t>(ioVerts.size());
            std::vector<uint32_t> borderSkirtMap(static_cast<size_t>(rowStride) * rowStride, skirtStartVert);
            uint32_t skirtOffset = 0u;
            for (uint32_t z = 0u; z <= quads; ++z) {
                for (uint32_t x = 0u; x <= quads; ++x) {
                    const bool onOuterBorder = (x == 0u || x == quads || z == 0u || z == quads);
                    if (!onOuterBorder) continue;
                    RHI::RHIVertex3D sv = ioVerts[baseVert + z * rowStride + x];
                    sv.Normal = { 0.0f, -1.0f, 0.0f };
                    ioVerts.push_back(sv);
                    borderSkirtMap[static_cast<size_t>(z) * rowStride + x] = skirtStartVert + skirtOffset;
                    ++skirtOffset;
                }
            }
            auto addSkirtQuad = [&](uint32_t ax, uint32_t az, uint32_t bx, uint32_t bz) {
                const uint32_t tA = baseVert + az * rowStride + ax;
                const uint32_t tB = baseVert + bz * rowStride + bx;
                const uint32_t bA = borderSkirtMap[static_cast<size_t>(az) * rowStride + ax];
                const uint32_t bB = borderSkirtMap[static_cast<size_t>(bz) * rowStride + bx];
                ioIndices.push_back(tA); ioIndices.push_back(bA); ioIndices.push_back(tB);
                ioIndices.push_back(tB); ioIndices.push_back(bA); ioIndices.push_back(bB);
            };
            for (uint32_t x = 0u; x < quads; ++x) {
                addSkirtQuad(x, 0u, x + 1u, 0u);
                addSkirtQuad(x + 1u, quads, x, quads);
            }
            for (uint32_t z = 0u; z < quads; ++z) {
                addSkirtQuad(quads, z, quads, z + 1u);
                addSkirtQuad(0u, z + 1u, 0u, z);
            }

            outIndexCount = static_cast<uint32_t>(ioIndices.size()) - outFirstIndex;
        }

    } // namespace

    bool ClipmapRingMesh::Init(uint32_t gridQuads) {
        Shutdown();
        m_GridQuads = std::clamp((gridQuads / 4u) * 4u, 16u, 256u);

        std::vector<RHI::RHIVertex3D> verts;
        std::vector<uint32_t> indices;
        verts.reserve(2u * (m_GridQuads + 1u) * (m_GridQuads + 1u) + 8u * m_GridQuads);
        indices.reserve(2u * m_GridQuads * m_GridQuads * 6u + 48u * m_GridQuads);

        AppendGridSubmesh(m_GridQuads, false, verts, indices, m_CenterFirstIndex, m_CenterIndexCount);
        AppendGridSubmesh(m_GridQuads, true,  verts, indices, m_OuterRingFirstIndex, m_OuterRingIndexCount);

        m_Mesh = std::make_shared<RHI::RHIMesh>();
        if (!m_Mesh->Init(verts, indices, "TerrainClipmapRingMesh")) {
            Shutdown();
            return false;
        }
        m_MeshView = m_Mesh->CaptureView();
        m_GPUBufferBytes = static_cast<uint64_t>(verts.size()) * sizeof(RHI::RHIVertex3D) +
                           static_cast<uint64_t>(indices.size()) * sizeof(uint32_t);
        return IsValid();
    }

    void ClipmapRingMesh::Shutdown() {
        m_MeshView.reset();
        m_Mesh.reset();
        m_CenterFirstIndex = 0u;
        m_CenterIndexCount = 0u;
        m_OuterRingFirstIndex = 0u;
        m_OuterRingIndexCount = 0u;
        m_GPUBufferBytes = 0ull;
    }

    bool ClipmapRingMesh::IsValid() const noexcept {
        return m_MeshView && m_MeshView->IsValid() && m_CenterIndexCount > 0u && m_OuterRingIndexCount > 0u;
    }

    uint64_t ClipmapRingMesh::GetGPUBufferBytes() const noexcept {
        return m_GPUBufferBytes;
    }

    namespace {

        struct CDLODFrustumPlane {
            glm::vec3 Normal{ 0.0f };
            float D = 0.0f;
        };

        bool ExtractFrustumPlanesZO(const glm::mat4& vp, std::array<CDLODFrustumPlane, 6>& outPlanes) noexcept {
            for (int c = 0; c < 4; ++c) {
                for (int r = 0; r < 4; ++r) {
                    if (!std::isfinite(vp[c][r])) return false;
                }
            }
            // Extract rows from column-major glm::mat4 for Zero-to-One clip volume:
            // -w <= x <= w, -w <= y <= w, 0 <= z <= w.
            const glm::vec4 r0(vp[0][0], vp[1][0], vp[2][0], vp[3][0]);
            const glm::vec4 r1(vp[0][1], vp[1][1], vp[2][1], vp[3][1]);
            const glm::vec4 r2(vp[0][2], vp[1][2], vp[2][2], vp[3][2]);
            const glm::vec4 r3(vp[0][3], vp[1][3], vp[2][3], vp[3][3]);

            const std::array<glm::vec4, 6> raw{
                r3 + r0, // Left
                r3 - r0, // Right
                r3 + r1, // Bottom
                r3 - r1, // Top
                r2,      // Near (z >= 0)
                r3 - r2  // Far  (z <= w)
            };
            for (size_t i = 0; i < 6; ++i) {
                const glm::vec3 n(raw[i].x, raw[i].y, raw[i].z);
                const float len = glm::length(n);
                if (!std::isfinite(len) || len <= 1e-6f) return false;
                const float inv = 1.0f / len;
                outPlanes[i].Normal = n * inv;
                outPlanes[i].D = raw[i].w * inv;
            }
            return true;
        }

        bool IsAABBVisibleInFrustum(const std::array<CDLODFrustumPlane, 6>& planes,
                                    const glm::vec3& bMin,
                                    const glm::vec3& bMax) noexcept {
            for (const auto& p : planes) {
                const glm::vec3 posVertex(
                    (p.Normal.x >= 0.0f) ? bMax.x : bMin.x,
                    (p.Normal.y >= 0.0f) ? bMax.y : bMin.y,
                    (p.Normal.z >= 0.0f) ? bMax.z : bMin.z);
                if (glm::dot(p.Normal, posVertex) + p.D < 0.0f) {
                    return false;
                }
            }
            return true;
        }

        float ComputeAABBMinDistance(const glm::vec3& pt, const glm::vec3& bMin, const glm::vec3& bMax) noexcept {
            const glm::vec3 clamped = glm::clamp(pt, bMin, bMax);
            return glm::length(pt - clamped);
        }

        struct PendingCDLODPatch {
            ClipmapRingInstance Inst;
            float MinDist = 0.0f;
        };

    } // namespace

    void ClipmapRingMesh::BuildRingInstances(const RenderTerrainClipmap& clipmap,
                                             const ViewContext& view,
                                             std::vector<ClipmapRingInstance>& outRings) const {
        outRings.clear();
        if (!IsValid() || (clipmap.Flags & RenderTerrainClipmapFlagVisible) == 0u) {
            return;
        }

        const auto& viewIn = view.GetInput();
        const PerspectiveCamera relCam = viewIn.Camera.MakeRelativeToOrigin(viewIn.ViewOriginD);
        const glm::vec3 camRelPos = relCam.GetPosition();

        const float spanX = std::max(1.0f, clipmap.BoundsMax.x - clipmap.BoundsMin.x);
        const float spanZ = std::max(1.0f, clipmap.BoundsMax.z - clipmap.BoundsMin.z);
        const glm::vec2 atlasMinXZ(clipmap.Position.x, clipmap.Position.z);
        const glm::vec2 atlasMaxXZ = atlasMinXZ + glm::vec2(spanX, spanZ);
        const float minY = clipmap.Position.y + clipmap.MinHeightMeters - 4.0f;
        const float maxY = clipmap.Position.y + clipmap.MaxHeightMeters + 4.0f;

        std::array<CDLODFrustumPlane, 6> frustumPlanes{};
        const bool useFrustum = !relCam.IsOrthographic() &&
                                ExtractFrustumPlanesZO(relCam.GetViewProjectionMatrixZO(), frustumPlanes);

        const float baseCell = std::max(0.125f, clipmap.BaseCellMeters);
        const float basePatchSize = baseCell * static_cast<float>(m_GridQuads);
        const float maxSpan = std::max(spanX, spanZ);

        uint32_t maxLevel = 0u;
        float rootSize = basePatchSize;
        while (maxLevel < 12u && rootSize < maxSpan) {
            ++maxLevel;
            rootSize *= 2.0f;
        }

        constexpr float kRangeMul = 3.5f;
        constexpr float kFrustumMargin = 16.0f;
        constexpr size_t kMaxPatches = 512u;

        auto levelRange = [&](uint32_t lvl) noexcept -> float {
            return basePatchSize * kRangeMul * std::ldexp(1.0f, static_cast<int>(lvl));
        };

        std::vector<PendingCDLODPatch> selected;
        selected.reserve(128u);

        auto traverse = [&](auto& self, uint32_t level, const glm::vec2& nodeMinXZ, float nodeSize) -> void {
            if (selected.size() >= kMaxPatches) return;

            const glm::vec2 nodeMaxXZ = nodeMinXZ + glm::vec2(nodeSize);
            if (nodeMaxXZ.x <= atlasMinXZ.x || nodeMinXZ.x >= atlasMaxXZ.x ||
                nodeMaxXZ.y <= atlasMinXZ.y || nodeMinXZ.y >= atlasMaxXZ.y) {
                return;
            }

            const glm::vec2 cMinXZ = glm::max(nodeMinXZ, atlasMinXZ);
            const glm::vec2 cMaxXZ = glm::min(nodeMaxXZ, atlasMaxXZ);
            const glm::vec3 aabbMin(cMinXZ.x, minY, cMinXZ.y);
            const glm::vec3 aabbMax(cMaxXZ.x, maxY, cMaxXZ.y);

            if (useFrustum) {
                const glm::vec3 fMin = aabbMin - glm::vec3(kFrustumMargin);
                const glm::vec3 fMax = aabbMax + glm::vec3(kFrustumMargin);
                if (!IsAABBVisibleInFrustum(frustumPlanes, fMin, fMax)) {
                    return;
                }
            }

            const float dMin = ComputeAABBMinDistance(camRelPos, aabbMin, aabbMax);
            if (level > 0u && dMin < levelRange(level - 1u)) {
                const float halfSize = nodeSize * 0.5f;
                const glm::vec2 offsets[4]{
                    { 0.0f, 0.0f },
                    { halfSize, 0.0f },
                    { 0.0f, halfSize },
                    { halfSize, halfSize }
                };
                // Visit nearer children first so early cap hits only very distant leaves if ever reached.
                std::array<std::pair<float, uint32_t>, 4> childOrder{};
                for (uint32_t ci = 0u; ci < 4u; ++ci) {
                    const glm::vec2 chMin = nodeMinXZ + offsets[ci];
                    const glm::vec2 chCenter = chMin + glm::vec2(halfSize * 0.5f);
                    const float dx = camRelPos.x - chCenter.x;
                    const float dz = camRelPos.z - chCenter.y;
                    childOrder[ci] = { dx * dx + dz * dz, ci };
                }
                std::sort(childOrder.begin(), childOrder.end(), [](const auto& a, const auto& b) {
                    return a.first < b.first;
                });
                for (const auto& entry : childOrder) {
                    self(self, level - 1u, nodeMinXZ + offsets[entry.second], halfSize);
                }
                return;
            }

            ClipmapRingInstance inst{};
            inst.RingOriginRelXZ = nodeMinXZ + glm::vec2(nodeSize * 0.5f);
            inst.RingCellMeters = nodeSize / static_cast<float>(m_GridQuads);
            inst.RingExtentMeters = nodeSize * 0.5f;
            inst.InnerHoleExtentMeters = 0.0f;
            inst.RingIndex = level;
            if (level >= maxLevel) {
                inst.GeomorphStartMeters = 1e9f;
                inst.GeomorphEndMeters = 2e9f;
            } else {
                const float r = levelRange(level);
                inst.GeomorphStartMeters = r * 0.70f;
                inst.GeomorphEndMeters = r * 0.98f;
            }
            inst.FirstIndex = m_CenterFirstIndex;
            inst.IndexCount = m_CenterIndexCount;
            selected.push_back({ inst, dMin });
        };

        traverse(traverse, maxLevel, atlasMinXZ, rootSize);

        std::sort(selected.begin(), selected.end(), [](const PendingCDLODPatch& a, const PendingCDLODPatch& b) {
            if (a.MinDist != b.MinDist) return a.MinDist < b.MinDist;
            return a.Inst.RingIndex < b.Inst.RingIndex;
        });

        outRings.reserve(selected.size());
        for (const auto& p : selected) {
            outRings.push_back(p.Inst);
        }
    }

} // namespace Kite::Passes
