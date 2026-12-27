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

#include <Kite/AssetDSL.hpp>
#include <Kite/AssetSerializer.hpp>
#include <Kite/DestructibleMeshAsset.hpp>
#include <Kite/FractureGenerator.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/PhysicsEngine.hpp>

#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

using namespace Kite;

namespace {

    bool Assert(bool cond, const std::string& msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n" << std::flush;
            return false;
        }
        return true;
    }

    bool CheckCsrSymmetry(const DestructibleConnectivityGraph& g) {
        const uint32_t n = g.GetChunkCount();
        for (uint32_t a = 0; a < n; ++a) {
            for (uint32_t ei = g.RowOffsets[a]; ei < g.RowOffsets[a + 1u]; ++ei) {
                const uint32_t b = g.Neighbors[ei];
                const float w = g.EdgeWeights[ei];
                bool found = false;
                for (uint32_t ej = g.RowOffsets[b]; ej < g.RowOffsets[b + 1u]; ++ej) {
                    if (g.Neighbors[ej] == a && std::abs(g.EdgeWeights[ej] - w) < 1e-4f) {
                        found = true;
                        break;
                    }
                }
                if (!found) return false;
            }
        }
        return true;
    }

} // namespace

int main() {
    std::cout << "[Suite] Running M70 Wave 1 Tests (DestructibleMesh KTDC FRAC, 4 Fracture Modes, KTDC PHYS Hulls)...\n";
    bool ok = true;

    ok &= Assert(AssetDSL::StringToAssetKind("DestructibleMesh") == AssetKind::DestructibleMesh,
                 "AssetDSL must recognize DestructibleMesh");
    ok &= Assert(AssetDSL::AssetKindToString(AssetKind::DestructibleMesh) == "DestructibleMesh",
                 "AssetKindToString mismatch");

    const bool ownsPhys = !PhysicsEngine::IsInitialized();
    if (ownsPhys) PhysicsEngine::Init();

    const FractureMode modes[4]{
        FractureMode::VoronoiUniform,
        FractureMode::VoronoiRadial,
        FractureMode::BrickMasonry,
        FractureMode::PlanarSlice
    };

    for (const auto mode : modes) {
        FractureRequest req;
        req.Name = std::string("Test_") + DestructibleMeshData::FractureModeToString(mode);
        req.Mode = mode;
        req.Seed = 4242u;
        req.SiteCount = 12u;
        req.BrickGrid = {4, 4, 1};
        req.SliceCount = 5u;
        req.InteriorMaterialPath = "materials/M_ConcreteInterior.kiteasset";
        req.CookPhysicsHulls = true;

        DestructibleMeshData a, b;
        std::string err;
        ok &= Assert(FractureGenerator::Generate(req, a, &err), "Fracture failed: " + err);
        ok &= Assert(FractureGenerator::Generate(req, b, &err), "Determinism rerun failed: " + err);

        std::vector<uint8_t> bytesA, bytesB;
        ok &= Assert(a.SerializeFracBinToBytes(bytesA, &err) && b.SerializeFracBinToBytes(bytesB, &err),
                     "SerializeFracBinToBytes failed: " + err);
        ok &= Assert(bytesA == bytesB,
                     std::string("Non-deterministic .fracbin output for mode ") +
                     DestructibleMeshData::FractureModeToString(mode));

        DestructibleMeshData loaded;
        ok &= Assert(loaded.DeserializeFracBinFromBytes(bytesA.data(), bytesA.size(), &err),
                     "DeserializeFracBinFromBytes failed: " + err);

        const auto stats = loaded.ComputeStats(bytesA.size());
        ok &= Assert(!loaded.Chunks.empty(), "Chunk list must not be empty");
        ok &= Assert(stats.ExteriorTriangles > 0u && stats.InteriorTriangles > 0u,
                     "Must emit both exterior and interior cut-face triangles");
        ok &= Assert(stats.MaxHullVertices <= kDestructibleMaxHullVertices,
                     "ConvexHull vertex count exceeded 24");
        ok &= Assert(stats.AnchorCount > 0u, "Grounded wall must mark anchor chunks");
        ok &= Assert(stats.CsrDirectedEdges > 0u && CheckCsrSymmetry(loaded.Graph),
                     "CSR ConnectivityGraph must be symmetric and non-empty");
        ok &= Assert(stats.CookedHullBytes > 0u, "Chunks must carry pre-cooked KTDC PHYS hulls");

        // Verify finite planar UVs
        bool uvOk = true;
        for (const auto& v : loaded.Vertices) {
            if (!std::isfinite(v.UV.x) || !std::isfinite(v.UV.y)) { uvOk = false; break; }
        }
        ok &= Assert(uvOk, "Chunk vertex UVs must be finite");

        // Verify strict outward CCW winding & positive signed volume on every chunk
        bool windingOk = true;
        for (const auto& chunk : loaded.Chunks) {
            float signedVol = 0.0f;
            const uint32_t idxEnd = chunk.IndexOffset + chunk.IndexCount;
            for (uint32_t ii = chunk.IndexOffset; ii + 2u < idxEnd; ii += 3u) {
                const auto& v0 = loaded.Vertices[loaded.Indices[ii]];
                const auto& v1 = loaded.Vertices[loaded.Indices[ii + 1u]];
                const auto& v2 = loaded.Vertices[loaded.Indices[ii + 2u]];
                signedVol += glm::dot(v0.Position, glm::cross(v1.Position, v2.Position)) / 6.0f;
                const glm::vec3 triCross = glm::cross(v1.Position - v0.Position, v2.Position - v0.Position);
                const glm::vec3 avgN = v0.Normal + v1.Normal + v2.Normal;
                if (glm::length(triCross) > 1e-7f && glm::dot(triCross, avgN) <= 0.0f) {
                    windingOk = false;
                }
            }
            if (signedVol <= 0.0f) windingOk = false;
        }
        ok &= Assert(windingOk, std::string("Inverted face winding or non-positive volume detected for mode ") +
                                DestructibleMeshData::FractureModeToString(mode));
        ok &= Assert(stats.InteriorTriangles >= loaded.Chunks.size() * 3u,
                     "Interior cut planes must emit rough subdivided facets");

        // Verify DSL round-trip (text metadata lives on .kiteasset, binary geometry/hulls/graph in .fracbin)
        a.FracBinPath = req.Name + ".fracbin";
        const std::string dsl = a.SerializeAssetDSL();
        DestructibleMeshData dslParsed;
        const bool dslOk = dslParsed.DeserializeAssetDSL(dsl, &err);
        ok &= Assert(dslOk, "DestructibleMesh DSL parse failed: " + err);
        ok &= Assert(dslParsed.Mode == mode, "DSL Mode mismatch: got " + std::to_string((int)dslParsed.Mode));
        ok &= Assert(dslParsed.Seed == req.Seed, "DSL Seed mismatch: got " + std::to_string(dslParsed.Seed));
        ok &= Assert(dslParsed.InteriorMaterialPath == req.InteriorMaterialPath,
                     "DSL InteriorMaterialPath mismatch: got '" + dslParsed.InteriorMaterialPath + "'");

        std::cout << "[Metric] Mode=" << DestructibleMeshData::FractureModeToString(mode)
                  << " chunks=" << loaded.Chunks.size()
                  << " anchors=" << stats.AnchorCount
                  << " tris(ext=" << stats.ExteriorTriangles << ",int=" << stats.InteriorTriangles << ")"
                  << " maxHullVerts=" << stats.MaxHullVertices
                  << " edges=" << stats.CsrDirectedEdges
                  << " hullBytes=" << stats.CookedHullBytes
                  << " fracBin=" << bytesA.size() << " B\n";
    }

    // Stage 2.1: Concave Windowed Arch Arbitrary 3D Mesh CSG Fracture Test
    {
        KiteMeshSource arch;
        arch.Name = "TestWindowedArch";
        auto addBox = [&](const glm::vec3& mn, const glm::vec3& mx) {
            const glm::vec3 p[8]{
                {mn.x,mn.y,mn.z},{mx.x,mn.y,mn.z},{mx.x,mx.y,mn.z},{mn.x,mx.y,mn.z},
                {mn.x,mn.y,mx.z},{mx.x,mn.y,mx.z},{mx.x,mx.y,mx.z},{mn.x,mx.y,mx.z}
            };
            const int faces[6][4]{
                {1,2,6,5}, {4,7,3,0}, {3,7,6,2}, {4,0,1,5}, {4,5,6,7}, {1,0,3,2}
            };
            const glm::vec3 norms[6]{
                {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}
            };
            for (int f = 0; f < 6; ++f) {
                const uint32_t bv = static_cast<uint32_t>(arch.Vertices.size());
                for (int k = 0; k < 4; ++k) {
                    const glm::vec3 v = p[faces[f][k]];
                    arch.Vertices.push_back(v);
                    arch.Normals.push_back(norms[f]);
                    arch.UVs.push_back({v.x + v.z, v.y});
                }
                arch.Indices.push_back(bv); arch.Indices.push_back(bv + 1u); arch.Indices.push_back(bv + 2u);
                arch.Indices.push_back(bv); arch.Indices.push_back(bv + 2u); arch.Indices.push_back(bv + 3u);
            }
        };
        // 6m x 3.8m x 0.6m concrete wall with central 2.0m x 1.8m window opening (x in [-1,1], y in [0.9,2.7])
        addBox({-3.0f, 0.0f, -0.3f}, {-1.0f, 3.8f, 0.3f}); // left pier
        addBox({ 1.0f, 0.0f, -0.3f}, { 3.0f, 3.8f, 0.3f}); // right pier
        addBox({-1.0f, 0.0f, -0.3f}, { 1.0f, 0.9f, 0.3f}); // bottom sill
        addBox({-1.0f, 2.7f, -0.3f}, { 1.0f, 3.8f, 0.3f}); // top lintel

        FractureRequest req;
        req.Name = "TestArchCSG";
        req.SourceMesh = &arch;
        req.Mode = FractureMode::VoronoiUniform;
        req.Seed = 7777u;
        req.SiteCount = 16u;
        req.AnchorHeightThreshold = 0.45f;
        req.InteriorNoiseAmplitude = 0.02f;
        req.InteriorMaterialPath = "materials/M_Concrete_Interior_Rubble.kiteasset";
        req.CookPhysicsHulls = true;

        DestructibleMeshData a, b;
        std::string err;
        ok &= Assert(FractureGenerator::Generate(req, a, &err), "Arch CSG fracture failed: " + err);
        ok &= Assert(FractureGenerator::Generate(req, b, &err), "Arch CSG determinism failed: " + err);
        std::vector<uint8_t> ba, bb;
        ok &= Assert(a.SerializeFracBinToBytes(ba, &err) && b.SerializeFracBinToBytes(bb, &err), "Arch CSG serialize failed");
        ok &= Assert(ba == bb, "Arch CSG .fracbin output must be deterministic");

        const auto st = a.ComputeStats(ba.size());
        ok &= Assert(a.Chunks.size() >= 8u && st.AnchorCount > 0u && st.MaxHullVertices <= kDestructibleMaxHullVertices,
                     "Arch CSG chunk/anchor/hull stats invalid");
        ok &= Assert(st.CookedHullBytes > 0u && CheckCsrSymmetry(a.Graph), "Arch CSG hulls or CSR symmetry invalid");

        bool holePreserved = true;
        bool csgWindingOk = true;
        for (const auto& ch : a.Chunks) {
            // Window opening must stay hollow: no chunk centroid inside inner window box
            if (ch.Centroid.x > -0.65f && ch.Centroid.x < 0.65f &&
                ch.Centroid.y > 1.15f && ch.Centroid.y < 2.45f) {
                holePreserved = false;
            }
            float signedVol = 0.0f;
            const uint32_t ie = ch.IndexOffset + ch.IndexCount;
            for (uint32_t ii = ch.IndexOffset; ii + 2u < ie; ii += 3u) {
                const auto& v0 = a.Vertices[a.Indices[ii]];
                const auto& v1 = a.Vertices[a.Indices[ii + 1u]];
                const auto& v2 = a.Vertices[a.Indices[ii + 2u]];
                signedVol += glm::dot(v0.Position, glm::cross(v1.Position, v2.Position)) / 6.0f;
                const glm::vec3 tc = glm::cross(v1.Position - v0.Position, v2.Position - v0.Position);
                const glm::vec3 an = v0.Normal + v1.Normal + v2.Normal;
                if (glm::length(tc) > 1e-7f && glm::dot(tc, an) <= 0.0f) csgWindingOk = false;
            }
            if (signedVol <= 0.0f) csgWindingOk = false;
        }
        ok &= Assert(holePreserved, "Arch CSG fracture filled in hollow window opening!");
        ok &= Assert(csgWindingOk, "Arch CSG fracture produced inverted winding or non-positive volume!");
        std::cout << "[Metric] ArchCSG chunks=" << a.Chunks.size()
                  << " anchors=" << st.AnchorCount
                  << " tris(ext=" << st.ExteriorTriangles << ",int=" << st.InteriorTriangles << ")"
                  << " holePreserved=" << (holePreserved ? "YES" : "NO")
                  << " edges=" << st.CsrDirectedEdges << "\n";
    }

    if (ownsPhys) PhysicsEngine::Shutdown();
    if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    return ok ? 0 : 1;
}
