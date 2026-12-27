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

#include <Kite/FractureGenerator.hpp>
#include <Kite/CryptoHash.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/PhysicsEngine.hpp>
#include <Kite/PhysicsShapeCooker.hpp>

#include <algorithm>
#include <cmath>
#include <random>
#include <unordered_map>

namespace Kite {
namespace {

    struct PolyFace {
        std::vector<glm::vec3> Verts;
        glm::vec3 Normal{0.0f, 1.0f, 0.0f};
        uint32_t MaterialSlot = 0u; // 0=exterior, 1=interior cut plane
        int32_t NeighborSite = -1;
    };

    struct ConvexCell {
        std::vector<PolyFace> Faces;
    };

    void ComputeBasis(const glm::vec3& n, glm::vec3& t, glm::vec3& b) {
        const glm::vec3 up = (std::abs(n.y) < 0.9f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
        t = glm::normalize(glm::cross(up, n));
        b = glm::normalize(glm::cross(n, t));
    }

    float PolygonArea(const std::vector<glm::vec3>& verts) {
        if (verts.size() < 3u) return 0.0f;
        float sum = 0.0f;
        for (size_t i = 1u; i + 1u < verts.size(); ++i) {
            sum += 0.5f * glm::length(glm::cross(verts[i] - verts[0], verts[i + 1u] - verts[0]));
        }
        return sum;
    }

    glm::vec3 PolygonCentroid(const std::vector<glm::vec3>& verts) {
        glm::vec3 c(0.0f);
        for (const auto& v : verts) c += v;
        return verts.empty() ? c : (c / static_cast<float>(verts.size()));
    }

    float HashNoise3D(const glm::vec3& p, uint32_t seed) {
        const int32_t ix = static_cast<int32_t>(std::floor(p.x * 100.0f));
        const int32_t iy = static_cast<int32_t>(std::floor(p.y * 100.0f));
        const int32_t iz = static_cast<int32_t>(std::floor(p.z * 100.0f));
        uint32_t h = seed ^ 0x9e3779b9u;
        h ^= static_cast<uint32_t>(ix) * 0x85ebca6bu;
        h = (h << 13) | (h >> 19);
        h *= 0xc2b2ae35u;
        h ^= static_cast<uint32_t>(iy) * 0x27d4eb2fu;
        h = (h << 17) | (h >> 15);
        h *= 0x165667b1u;
        h ^= static_cast<uint32_t>(iz) * 0xd3a2646cu;
        h ^= h >> 16;
        h *= 0x7feb352du;
        h ^= h >> 15;
        h *= 0x846ca68bu;
        h ^= h >> 16;
        return (static_cast<float>(h & 0x00FFFFFFu) / static_cast<float>(0x007FFFFFu)) - 1.0f;
    }

    void EmitTriangleOutward(DestructibleMeshData& outData,
                             const glm::vec3& a,
                             glm::vec3 b,
                             glm::vec3 c,
                             const glm::vec3& refNormal,
                             const glm::vec3& centroid,
                             const glm::vec3& uvTangent,
                             const glm::vec3& uvBitangent,
                             uint32_t materialSlot,
                             glm::vec3& ioMin,
                             glm::vec3& ioMax) {
        glm::vec3 triCross = glm::cross(b - a, c - a);
        const float triLen = glm::length(triCross);
        if (triLen < 1e-7f) return;
        if (glm::dot(triCross, refNormal) < 0.0f) {
            std::swap(b, c);
            triCross = -triCross;
        }
        const glm::vec3 triN = triCross / triLen;
        glm::vec3 triT = uvTangent - triN * glm::dot(uvTangent, triN);
        const float tLen = glm::length(triT);
        if (tLen > 1e-5f) {
            triT /= tLen;
        } else {
            glm::vec3 unusedB;
            ComputeBasis(triN, triT, unusedB);
        }

        const uint32_t baseV = static_cast<uint32_t>(outData.Vertices.size());
        const glm::vec3 pts[3]{ a, b, c };
        for (const auto& p : pts) {
            ioMin = glm::min(ioMin, p);
            ioMax = glm::max(ioMax, p);
            DestructibleChunkVertex v{};
            v.Position = p - centroid;
            v.Normal = triN;
            v.Tangent = triT;
            v.UV = { glm::dot(p, uvTangent), glm::dot(p, uvBitangent) };
            v.MaterialSlot = materialSlot;
            outData.Vertices.push_back(v);
        }
        outData.Indices.push_back(baseV);
        outData.Indices.push_back(baseV + 1u);
        outData.Indices.push_back(baseV + 2u);
    }

    ConvexCell MakeBoxCell(const glm::vec3& bmin, const glm::vec3& bmax) {
        ConvexCell cell;
        const glm::vec3 p000{bmin.x, bmin.y, bmin.z};
        const glm::vec3 p100{bmax.x, bmin.y, bmin.z};
        const glm::vec3 p110{bmax.x, bmax.y, bmin.z};
        const glm::vec3 p010{bmin.x, bmax.y, bmin.z};
        const glm::vec3 p001{bmin.x, bmin.y, bmax.z};
        const glm::vec3 p101{bmax.x, bmin.y, bmax.z};
        const glm::vec3 p111{bmax.x, bmax.y, bmax.z};
        const glm::vec3 p011{bmin.x, bmax.y, bmax.z};

        // Outward CCW winding: cross(v1 - v0, v2 - v0) aligns with face Normal.
        cell.Faces.push_back({ {p100, p110, p111, p101}, { 1, 0, 0}, 0u, -1 });
        cell.Faces.push_back({ {p001, p011, p010, p000}, {-1, 0, 0}, 0u, -1 });
        cell.Faces.push_back({ {p010, p011, p111, p110}, { 0, 1, 0}, 0u, -1 });
        cell.Faces.push_back({ {p001, p000, p100, p101}, { 0,-1, 0}, 0u, -1 });
        cell.Faces.push_back({ {p001, p101, p111, p011}, { 0, 0, 1}, 0u, -1 });
        cell.Faces.push_back({ {p100, p000, p010, p110}, { 0, 0,-1}, 0u, -1 });
        return cell;
    }

    // Clip convex polyhedron to half-space: dot(normal, x - point) <= 0
    void ClipCellByPlane(ConvexCell& cell, const glm::vec3& planePoint, const glm::vec3& planeNormal, int32_t neighborSite) {
        constexpr float kEps = 1e-5f;
        std::vector<PolyFace> newFaces;
        std::vector<glm::vec3> capPoints;
        newFaces.reserve(cell.Faces.size() + 1u);

        for (const auto& face : cell.Faces) {
            if (face.Verts.size() < 3u) continue;
            std::vector<glm::vec3> clipped;
            const size_t n = face.Verts.size();
            for (size_t i = 0; i < n; ++i) {
                const glm::vec3& a = face.Verts[i];
                const glm::vec3& b = face.Verts[(i + 1u) % n];
                const float da = glm::dot(planeNormal, a - planePoint);
                const float db = glm::dot(planeNormal, b - planePoint);
                const bool inA = da <= kEps;
                const bool inB = db <= kEps;

                if (inA && inB) {
                    clipped.push_back(b);
                    if (std::abs(db) <= kEps) capPoints.push_back(b);
                } else if (inA && !inB) {
                    const float t = da / (da - db);
                    const glm::vec3 inter = a + (b - a) * std::clamp(t, 0.0f, 1.0f);
                    clipped.push_back(inter);
                    capPoints.push_back(inter);
                } else if (!inA && inB) {
                    const float t = da / (da - db);
                    const glm::vec3 inter = a + (b - a) * std::clamp(t, 0.0f, 1.0f);
                    clipped.push_back(inter);
                    capPoints.push_back(inter);
                    clipped.push_back(b);
                }
            }

            // Deduplicate consecutive tiny edges
            std::vector<glm::vec3> clean;
            for (const auto& p : clipped) {
                if (clean.empty() || glm::length(p - clean.back()) > 1e-4f) clean.push_back(p);
            }
            if (clean.size() >= 2u && glm::length(clean.front() - clean.back()) <= 1e-4f) clean.pop_back();
            if (clean.size() >= 3u) {
                newFaces.push_back({ std::move(clean), face.Normal, face.MaterialSlot, face.NeighborSite });
            }
        }

        // Build watertight cap face from intersection points
        std::vector<glm::vec3> uniqCap;
        for (const auto& p : capPoints) {
            bool dup = false;
            for (const auto& q : uniqCap) {
                if (glm::length(p - q) < 1e-4f) { dup = true; break; }
            }
            if (!dup) uniqCap.push_back(p);
        }
        if (uniqCap.size() >= 3u) {
            const glm::vec3 center = PolygonCentroid(uniqCap);
            glm::vec3 tAxis, bAxis;
            ComputeBasis(planeNormal, tAxis, bAxis);
            std::sort(uniqCap.begin(), uniqCap.end(), [&](const glm::vec3& a, const glm::vec3& b) {
                const glm::vec3 da = a - center;
                const glm::vec3 db = b - center;
                return std::atan2(glm::dot(da, bAxis), glm::dot(da, tAxis)) <
                       std::atan2(glm::dot(db, bAxis), glm::dot(db, tAxis));
            });
            if (PolygonArea(uniqCap) > 1e-6f) {
                // Ensure cap winding matches outward planeNormal
                const glm::vec3 fn = glm::cross(uniqCap[1] - uniqCap[0], uniqCap[2] - uniqCap[0]);
                if (glm::dot(fn, planeNormal) < 0.0f) std::reverse(uniqCap.begin(), uniqCap.end());
                newFaces.push_back({ std::move(uniqCap), planeNormal, 1u, neighborSite });
            }
        }
        cell.Faces = std::move(newFaces);
    }

    float ComputeCellVolumeAndCentroid(const ConvexCell& cell, glm::vec3& outCentroid) {
        glm::vec3 avg(0.0f);
        size_t cnt = 0u;
        for (const auto& f : cell.Faces) {
            for (const auto& v : f.Verts) { avg += v; ++cnt; }
        }
        if (cnt == 0u) { outCentroid = glm::vec3(0.0f); return 0.0f; }
        const glm::vec3 ref = avg / static_cast<float>(cnt);
        float volSum = 0.0f;
        glm::vec3 cSum(0.0f);
        for (const auto& f : cell.Faces) {
            if (f.Verts.size() < 3u) continue;
            for (size_t i = 1u; i + 1u < f.Verts.size(); ++i) {
                const glm::vec3 a = f.Verts[0] - ref;
                const glm::vec3 b = f.Verts[i] - ref;
                const glm::vec3 c = f.Verts[i + 1u] - ref;
                const float tetVol = glm::dot(a, glm::cross(b, c)) / 6.0f;
                volSum += tetVol;
                cSum += tetVol * (ref + (a + b + c) * 0.25f);
            }
        }
        const float absVol = std::abs(volSum);
        outCentroid = (absVol > 1e-7f) ? (cSum / volSum) : ref;
        return absVol;
    }

    std::vector<glm::vec3> ClampHullVertices24(const std::vector<glm::vec3>& uniquePts) {
        if (uniquePts.size() <= kDestructibleMaxHullVertices) return uniquePts;
        // Deterministic farthest-point sampling starting from extreme points
        std::vector<glm::vec3> selected;
        selected.reserve(kDestructibleMaxHullVertices);
        selected.push_back(uniquePts.front());
        while (selected.size() < kDestructibleMaxHullVertices) {
            float bestDistSq = -1.0f;
            size_t bestIdx = 0u;
            for (size_t i = 0; i < uniquePts.size(); ++i) {
                float minD = 1e30f;
                for (const auto& s : selected) {
                    const glm::vec3 d = uniquePts[i] - s;
                    minD = std::min(minD, glm::dot(d, d));
                }
                if (minD > bestDistSq) {
                    bestDistSq = minD;
                    bestIdx = i;
                }
            }
            if (bestDistSq <= 1e-10f) break;
            selected.push_back(uniquePts[bestIdx]);
        }
        return selected;
    }

    std::vector<glm::vec3> GenerateSites(const FractureRequest& req) {
        std::mt19937 rng(req.Seed);
        std::uniform_real_distribution<float> u01(0.05f, 0.95f);
        const glm::vec3 ext = glm::max(req.BoundsMax - req.BoundsMin, glm::vec3(0.05f));
        const uint32_t count = std::clamp(req.SiteCount, 2u, 128u);
        std::vector<glm::vec3> sites;

        if (req.Mode == FractureMode::VoronoiRadial) {
            sites.reserve(count);
            sites.push_back(glm::clamp(req.RadialCenter, req.BoundsMin, req.BoundsMax));
            std::uniform_real_distribution<float> ang(0.0f, 6.2831853f);
            for (uint32_t i = 1u; i < count; ++i) {
                const float rFrac = std::pow(static_cast<float>(i) / static_cast<float>(count), 1.35f);
                const float theta = ang(rng);
                const float phi = (u01(rng) - 0.5f) * 3.14159f;
                glm::vec3 dir{std::cos(theta) * std::cos(phi), std::sin(phi), std::sin(theta) * std::cos(phi)};
                glm::vec3 p = req.RadialCenter + dir * (0.5f * ext * rFrac);
                sites.push_back(glm::clamp(p, req.BoundsMin + ext * 0.02f, req.BoundsMax - ext * 0.02f));
            }
        } else {
            sites.reserve(count);
            for (uint32_t i = 0; i < count; ++i) {
                sites.push_back(req.BoundsMin + ext * glm::vec3(u01(rng), u01(rng), u01(rng)));
            }
        }
        return sites;
    }

} // namespace

bool FractureGenerator::Generate(const FractureRequest& req, DestructibleMeshData& outData, std::string* outError) {
    const glm::vec3 ext = req.BoundsMax - req.BoundsMin;
    if (ext.x <= 1e-4f || ext.y <= 1e-4f || ext.z <= 1e-4f) {
        if (outError) *outError = "FractureGenerator: invalid source bounds";
        return false;
    }

    outData = DestructibleMeshData{};
    outData.Name = req.Name;
    outData.SourceMeshPath = req.SourceMeshPath;
    outData.ExteriorMaterialPath = req.ExteriorMaterialPath;
    outData.InteriorMaterialPath = req.InteriorMaterialPath;
    outData.Mode = req.Mode;
    outData.Seed = req.Seed;
    outData.BoundsMin = req.BoundsMin;
    outData.BoundsMax = req.BoundsMax;

    std::vector<ConvexCell> rawCells;
    std::vector<DestructibleGraphEdge> edges;

    if (req.Mode == FractureMode::BrickMasonry) {
        const int nx = std::max(1, req.BrickGrid.x);
        const int ny = std::max(1, req.BrickGrid.y);
        const int nz = std::max(1, req.BrickGrid.z);
        const float dx = ext.x / static_cast<float>(nx);
        const float dy = ext.y / static_cast<float>(ny);
        const float dz = ext.z / static_cast<float>(nz);
        std::vector<std::pair<glm::vec3, glm::vec3>> boxes;
        for (int z = 0; z < nz; ++z) {
            for (int y = 0; y < ny; ++y) {
                const bool oddRow = (y & 1) != 0;
                const int cols = oddRow ? (nx + 1) : nx;
                for (int x = 0; x < cols; ++x) {
                    const float x0 = req.BoundsMin.x + std::max(0.0f, (static_cast<float>(x) - (oddRow ? 0.5f : 0.0f)) * dx);
                    const float x1 = req.BoundsMin.x + std::min(ext.x, (static_cast<float>(x + 1) - (oddRow ? 0.5f : 0.0f)) * dx);
                    if (x1 - x0 <= 1e-4f) continue;
                    glm::vec3 b0{x0, req.BoundsMin.y + y * dy, req.BoundsMin.z + z * dz};
                    glm::vec3 b1{x1, req.BoundsMin.y + (y + 1) * dy, req.BoundsMin.z + (z + 1) * dz};
                    ConvexCell cell = MakeBoxCell(b0, b1);
                    for (auto& f : cell.Faces) {
                        const bool isExt =
                            (std::abs(f.Normal.x) > 0.9f && ((f.Normal.x < 0 && std::abs(b0.x - req.BoundsMin.x) < 1e-4f) || (f.Normal.x > 0 && std::abs(b1.x - req.BoundsMax.x) < 1e-4f))) ||
                            (std::abs(f.Normal.y) > 0.9f && ((f.Normal.y < 0 && std::abs(b0.y - req.BoundsMin.y) < 1e-4f) || (f.Normal.y > 0 && std::abs(b1.y - req.BoundsMax.y) < 1e-4f))) ||
                            (std::abs(f.Normal.z) > 0.9f && ((f.Normal.z < 0 && std::abs(b0.z - req.BoundsMin.z) < 1e-4f) || (f.Normal.z > 0 && std::abs(b1.z - req.BoundsMax.z) < 1e-4f)));
                        f.MaterialSlot = isExt ? 0u : 1u;
                    }
                    boxes.emplace_back(b0, b1);
                    rawCells.push_back(std::move(cell));
                }
            }
        }
        for (size_t i = 0; i < boxes.size(); ++i) {
            for (size_t j = i + 1u; j < boxes.size(); ++j) {
                const glm::vec3 oMin = glm::max(boxes[i].first, boxes[j].first);
                const glm::vec3 oMax = glm::min(boxes[i].second, boxes[j].second);
                const glm::vec3 ov = oMax - oMin;
                if (ov.x < -1e-3f || ov.y < -1e-3f || ov.z < -1e-3f) continue;
                float area = 0.0f;
                if (std::abs(ov.x) < 2e-3f && ov.y > 1e-3f && ov.z > 1e-3f) area = ov.y * ov.z;
                else if (std::abs(ov.y) < 2e-3f && ov.x > 1e-3f && ov.z > 1e-3f) area = ov.x * ov.z;
                else if (std::abs(ov.z) < 2e-3f && ov.x > 1e-3f && ov.y > 1e-3f) area = ov.x * ov.y;
                if (area > 1e-5f) {
                    edges.push_back({static_cast<uint32_t>(i), static_cast<uint32_t>(j), area, area * req.EdgeStrengthPerArea});
                }
            }
        }
    } else if (req.Mode == FractureMode::PlanarSlice) {
        const uint32_t slices = std::clamp(req.SliceCount, 2u, 32u);
        const float dy = ext.y / static_cast<float>(slices);
        for (uint32_t i = 0; i < slices; ++i) {
            glm::vec3 b0{req.BoundsMin.x, req.BoundsMin.y + i * dy, req.BoundsMin.z};
            glm::vec3 b1{req.BoundsMax.x, req.BoundsMin.y + (i + 1u) * dy, req.BoundsMax.z};
            ConvexCell cell = MakeBoxCell(b0, b1);
            for (auto& f : cell.Faces) {
                if (f.Normal.y > 0.9f && i + 1u < slices) f.MaterialSlot = 1u;
                if (f.Normal.y < -0.9f && i > 0u) f.MaterialSlot = 1u;
            }
            rawCells.push_back(std::move(cell));
            if (i > 0u) {
                const float area = ext.x * ext.z;
                edges.push_back({i - 1u, i, area, area * req.EdgeStrengthPerArea});
            }
        }
    } else {
        const auto sites = GenerateSites(req);
        rawCells.reserve(sites.size());
        for (size_t i = 0; i < sites.size(); ++i) {
            ConvexCell cell = MakeBoxCell(req.BoundsMin, req.BoundsMax);
            for (size_t j = 0; j < sites.size(); ++j) {
                if (i == j) continue;
                const glm::vec3 d = sites[j] - sites[i];
                const float len = glm::length(d);
                if (len < 1e-5f) continue;
                const glm::vec3 mid = (sites[i] + sites[j]) * 0.5f;
                ClipCellByPlane(cell, mid, d / len, static_cast<int32_t>(j));
            }
            rawCells.push_back(std::move(cell));
        }
        // Build symmetric edges from shared Voronoi clipping planes
        for (size_t i = 0; i < rawCells.size(); ++i) {
            for (const auto& f : rawCells[i].Faces) {
                if (f.NeighborSite >= 0 && static_cast<size_t>(f.NeighborSite) > i) {
                    const float area = PolygonArea(f.Verts);
                    if (area > 1e-5f) {
                        edges.push_back({static_cast<uint32_t>(i), static_cast<uint32_t>(f.NeighborSite),
                                         area, area * req.EdgeStrengthPerArea});
                    }
                }
            }
        }
    }

    // Emit final chunks (renumbering contiguous IDs if any Voronoi cell vanished)
    std::vector<int32_t> remap(rawCells.size(), -1);
    const uint32_t macroCols = std::max(1u, static_cast<uint32_t>(std::min<size_t>(4u, std::max<size_t>(1u, rawCells.size() / 4u))));
    for (size_t i = 0; i < rawCells.size(); ++i) {
        const auto& cell = rawCells[i];
        if (cell.Faces.size() < 4u) continue;
        glm::vec3 centroid(0.0f);
        const float vol = ComputeCellVolumeAndCentroid(cell, centroid);
        if (vol <= 1e-6f) continue;

        const uint32_t cid = static_cast<uint32_t>(outData.Chunks.size());
        remap[i] = static_cast<int32_t>(cid);

        DestructibleChunkDesc desc{};
        desc.ChunkId = cid;
        const float relX = std::clamp((centroid.x - req.BoundsMin.x) / ext.x, 0.0f, 0.999f);
        desc.ParentClusterId = static_cast<uint32_t>(relX * static_cast<float>(macroCols));
        desc.Level = 2u;
        desc.Centroid = centroid;
        desc.Volume = vol;
        desc.Mass = std::max(0.1f, vol * req.MaterialDensity);
        desc.VertexOffset = static_cast<uint32_t>(outData.Vertices.size());
        desc.IndexOffset = static_cast<uint32_t>(outData.Indices.size());
        desc.HullVertexOffset = static_cast<uint32_t>(outData.HullVertices.size());

        glm::vec3 cmin(1e30f), cmax(-1e30f);
        std::vector<glm::vec3> hullPts;

        for (const auto& f : cell.Faces) {
            if (f.Verts.size() < 3u) continue;
            glm::vec3 tAxis, bAxis;
            ComputeBasis(f.Normal, tAxis, bAxis);

            // Populate convex hull candidates strictly from original watertight cell perimeter.
            for (const auto& p : f.Verts) {
                cmin = glm::min(cmin, p);
                cmax = glm::max(cmax, p);
                const glm::vec3 localP = p - centroid;
                bool dup = false;
                for (const auto& hp : hullPts) {
                    if (glm::length(hp - localP) < 1e-4f) { dup = true; break; }
                }
                if (!dup) hullPts.push_back(localP);
            }

            // Ensure outward CCW order on face perimeter.
            std::vector<glm::vec3> orderedVerts = f.Verts;
            const glm::vec3 faceCross = glm::cross(orderedVerts[1] - orderedVerts[0], orderedVerts[2] - orderedVerts[0]);
            if (glm::dot(faceCross, f.Normal) < 0.0f) {
                std::reverse(orderedVerts.begin(), orderedVerts.end());
            }

            const bool subdivideInterior =
                (f.MaterialSlot == 1u) &&
                (req.InteriorNoiseAmplitude > 1e-4f) &&
                (PolygonArea(orderedVerts) > 1e-4f);

            if (subdivideInterior) {
                const size_t m = orderedVerts.size();
                const glm::vec3 fc = PolygonCentroid(orderedVerts);
                float avgR = 0.0f;
                for (const auto& p : orderedVerts) avgR += glm::length(p - fc);
                avgR /= static_cast<float>(m);
                const float amp = std::min(req.InteriorNoiseAmplitude, avgR * 0.25f);
                const glm::vec3 cPos = fc + f.Normal * (HashNoise3D(fc, req.Seed) * amp);

                std::vector<glm::vec3> ring(m);
                for (size_t k = 0; k < m; ++k) {
                    const glm::vec3 mid = 0.5f * (orderedVerts[k] + orderedVerts[(k + 1u) % m]);
                    const glm::vec3 rkBase = glm::mix(fc, mid, 0.58f);
                    ring[k] = rkBase + f.Normal * (HashNoise3D(rkBase, req.Seed ^ 0x517cc1b7u) * amp);
                }

                for (size_t k = 0; k < m; ++k) {
                    const size_t kn = (k + 1u) % m;
                    // Inner fan triangle + two outer strip triangles tying back to exact perimeter edges.
                    EmitTriangleOutward(outData, cPos, ring[k], ring[kn], f.Normal, centroid, tAxis, bAxis, f.MaterialSlot, cmin, cmax);
                    EmitTriangleOutward(outData, ring[k], orderedVerts[k], orderedVerts[kn], f.Normal, centroid, tAxis, bAxis, f.MaterialSlot, cmin, cmax);
                    EmitTriangleOutward(outData, ring[k], orderedVerts[kn], ring[kn], f.Normal, centroid, tAxis, bAxis, f.MaterialSlot, cmin, cmax);
                }
            } else {
                const uint32_t baseV = static_cast<uint32_t>(outData.Vertices.size());
                for (const auto& p : orderedVerts) {
                    DestructibleChunkVertex v{};
                    v.Position = p - centroid; // stored in chunk-local space around centroid
                    v.Normal = f.Normal;
                    v.Tangent = tAxis;
                    v.UV = { glm::dot(p, tAxis), glm::dot(p, bAxis) };
                    v.MaterialSlot = f.MaterialSlot;
                    outData.Vertices.push_back(v);
                }
                for (size_t k = 1u; k + 1u < orderedVerts.size(); ++k) {
                    outData.Indices.push_back(baseV);
                    outData.Indices.push_back(baseV + static_cast<uint32_t>(k));
                    outData.Indices.push_back(baseV + static_cast<uint32_t>(k + 1u));
                }
            }
        }

        desc.BoundsMin = cmin - centroid;
        desc.BoundsMax = cmax - centroid;
        desc.VertexCount = static_cast<uint32_t>(outData.Vertices.size()) - desc.VertexOffset;
        desc.IndexCount = static_cast<uint32_t>(outData.Indices.size()) - desc.IndexOffset;

        const auto clampedHull = ClampHullVertices24(hullPts);
        desc.HullVertexCount = static_cast<uint32_t>(clampedHull.size());
        for (const auto& p : clampedHull) outData.HullVertices.push_back(p);

        const bool inHeightBand = (cmin.y <= req.BoundsMin.y + req.AnchorHeightThreshold);
        const bool inAnchorBox = req.UseAnchorBox &&
            (cmax.x >= req.AnchorBoxMin.x && cmin.x <= req.AnchorBoxMax.x) &&
            (cmax.y >= req.AnchorBoxMin.y && cmin.y <= req.AnchorBoxMax.y) &&
            (cmax.z >= req.AnchorBoxMin.z && cmin.z <= req.AnchorBoxMax.z);
        desc.IsAnchor = (inHeightBand || inAnchorBox) ? 1u : 0u;

        outData.Chunks.push_back(desc);
    }

    if (outData.Chunks.empty()) {
        if (outError) *outError = "FractureGenerator produced 0 valid chunks";
        return false;
    }

    std::vector<DestructibleGraphEdge> remappedEdges;
    remappedEdges.reserve(edges.size());
    for (const auto& e : edges) {
        if (e.ChunkA < remap.size() && e.ChunkB < remap.size() &&
            remap[e.ChunkA] >= 0 && remap[e.ChunkB] >= 0) {
            remappedEdges.push_back({static_cast<uint32_t>(remap[e.ChunkA]),
                                     static_cast<uint32_t>(remap[e.ChunkB]),
                                     e.SharedArea, e.Weight});
        }
    }
    outData.Graph.BuildFromEdges(static_cast<uint32_t>(outData.Chunks.size()), remappedEdges);

    // M70-A1: Pre-cook <= 24-vertex KTDC PHYS ConvexHull blob per chunk offline
    if (req.CookPhysicsHulls) {
        SHA256Hasher baseHasher;
        baseHasher.Update("KITE_FRAC_HULL_V1");
        baseHasher.UpdateLengthFramed(req.Name);
        baseHasher.UpdateU32(req.Seed);
        const SHA256Digest baseHash = baseHasher.Finalize();

        PhysicsShapeCookRequest cookReq{};
        cookReq.Kind = PhysicsShapeKind::ConvexHull;
        cookReq.HullTolerance = 1.0e-3f;
        cookReq.MaxConvexRadius = 0.02f;

        for (auto& chunk : outData.Chunks) {
            if (chunk.HullVertexCount < 4u) continue;
            KiteMeshSource hullSrc;
            hullSrc.Name = req.Name + "_chunk_" + std::to_string(chunk.ChunkId);
            hullSrc.Vertices.reserve(chunk.HullVertexCount);
            for (uint32_t hi = 0; hi < chunk.HullVertexCount; ++hi) {
                hullSrc.Vertices.push_back(outData.HullVertices[chunk.HullVertexOffset + hi]);
            }
            const SHA256Digest prodKey = PhysicsShapeCooker::ComputePhysicsShapeProductKey(
                static_cast<uint64_t>(chunk.ChunkId) + 1ull, hullSrc.Name, baseHash, baseHash, cookReq);
            const auto cookRes = PhysicsShapeCooker::CookShapeBinary(hullSrc, prodKey, cookReq);
            if (cookRes.Success && !cookRes.CookedBytes.empty()) {
                chunk.CookedHullBlobOffset = static_cast<uint32_t>(outData.CookedHullBlobs.size());
                chunk.CookedHullBlobSize = static_cast<uint32_t>(cookRes.CookedBytes.size());
                outData.CookedHullBlobs.insert(outData.CookedHullBlobs.end(),
                                               cookRes.CookedBytes.begin(), cookRes.CookedBytes.end());
            } else {
                // Safe fallback: cook an axis-aligned box hull from chunk bounds so every chunk gets a valid KTDC PHYS blob
                KiteMeshSource boxSrc;
                boxSrc.Name = hullSrc.Name + "_box";
                const glm::vec3 mn = chunk.BoundsMin, mx = chunk.BoundsMax;
                boxSrc.Vertices = {
                    {mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mx.y, mn.z}, {mn.x, mx.y, mn.z},
                    {mn.x, mn.y, mx.z}, {mx.x, mn.y, mx.z}, {mx.x, mx.y, mx.z}, {mn.x, mx.y, mx.z}
                };
                const auto fbRes = PhysicsShapeCooker::CookShapeBinary(boxSrc, prodKey, cookReq);
                if (fbRes.Success && !fbRes.CookedBytes.empty()) {
                    chunk.CookedHullBlobOffset = static_cast<uint32_t>(outData.CookedHullBlobs.size());
                    chunk.CookedHullBlobSize = static_cast<uint32_t>(fbRes.CookedBytes.size());
                    outData.CookedHullBlobs.insert(outData.CookedHullBlobs.end(),
                                                   fbRes.CookedBytes.begin(), fbRes.CookedBytes.end());
                }
            }
        }
    }

    return outData.IsValid(outError);
}

bool FractureGenerator::GenerateStandalone(const FractureRequest& req,
                                           DestructibleMeshData& outData,
                                           std::string* outError) {
    const bool ownsPhys = !PhysicsEngine::IsInitialized();
    const bool ownsJobs = !JobSystem::IsInitialized();
    if (ownsPhys) PhysicsEngine::Init();
    const bool genOk = Generate(req, outData, outError);
    if (ownsPhys) PhysicsEngine::Shutdown();
    if (ownsJobs && JobSystem::IsInitialized() && JobSystem::IsMainThread()) {
        JobSystem::Shutdown();
    }
    return genOk;
}

} // namespace Kite
