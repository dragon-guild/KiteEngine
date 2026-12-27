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

#include <Kite/DestructibleMeshAsset.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/Compression.hpp>
#include <Kite/FileSystem.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <sstream>
#include <unordered_map>

namespace Kite {
namespace {

    void AppendRaw(std::vector<uint8_t>& dst, const void* src, size_t bytes) {
        if (bytes == 0u) return;
        const auto* p = static_cast<const uint8_t*>(src);
        dst.insert(dst.end(), p, p + bytes);
    }

    bool ReadRaw(const uint8_t* src, size_t total, size_t& cursor, void* dst, size_t bytes) {
        if (cursor + bytes > total) return false;
        if (bytes > 0u) std::memcpy(dst, src + cursor, bytes);
        cursor += bytes;
        return true;
    }

    std::string LowerAscii(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return s;
    }

} // namespace

void DestructibleConnectivityGraph::BuildFromEdges(uint32_t chunkCount, const std::vector<DestructibleGraphEdge>& edges) {
    RowOffsets.assign(static_cast<size_t>(chunkCount) + 1u, 0u);
    Neighbors.clear();
    EdgeWeights.clear();
    SharedAreas.clear();
    if (chunkCount == 0u) return;

    // Symmetrize and deduplicate (a,b) pairs by accumulating area/weight
    struct PairHash {
        size_t operator()(uint64_t k) const noexcept { return std::hash<uint64_t>{}(k); }
    };
    std::unordered_map<uint64_t, std::pair<float, float>, PairHash> merged;
    merged.reserve(edges.size() * 2u + 8u);
    for (const auto& e : edges) {
        if (e.ChunkA >= chunkCount || e.ChunkB >= chunkCount || e.ChunkA == e.ChunkB) continue;
        if (e.SharedArea <= 0.0f && e.Weight <= 0.0f) continue;
        const uint64_t kAB = (static_cast<uint64_t>(e.ChunkA) << 32u) | e.ChunkB;
        const uint64_t kBA = (static_cast<uint64_t>(e.ChunkB) << 32u) | e.ChunkA;
        merged[kAB].first += e.SharedArea;
        merged[kAB].second += e.Weight;
        merged[kBA].first += e.SharedArea;
        merged[kBA].second += e.Weight;
    }

    std::vector<std::vector<std::tuple<uint32_t, float, float>>> adj(chunkCount);
    for (const auto& [k, val] : merged) {
        const uint32_t a = static_cast<uint32_t>(k >> 32u);
        const uint32_t b = static_cast<uint32_t>(k & 0xFFFFFFFFu);
        adj[a].emplace_back(b, val.first, val.second);
    }

    for (uint32_t i = 0; i < chunkCount; ++i) {
        std::sort(adj[i].begin(), adj[i].end(),
                  [](const auto& lhs, const auto& rhs) { return std::get<0>(lhs) < std::get<0>(rhs); });
        RowOffsets[i] = static_cast<uint32_t>(Neighbors.size());
        for (const auto& [nbr, area, weight] : adj[i]) {
            Neighbors.push_back(nbr);
            SharedAreas.push_back(area);
            EdgeWeights.push_back(weight);
        }
    }
    RowOffsets[chunkCount] = static_cast<uint32_t>(Neighbors.size());
}

const char* DestructibleMeshData::FractureModeToString(FractureMode mode) {
    switch (mode) {
        case FractureMode::VoronoiRadial: return "VoronoiRadial";
        case FractureMode::BrickMasonry:  return "BrickMasonry";
        case FractureMode::PlanarSlice:   return "PlanarSlice";
        case FractureMode::VoronoiUniform:
        default:                          return "VoronoiUniform";
    }
}

FractureMode DestructibleMeshData::StringToFractureMode(const std::string& str) {
    const std::string l = LowerAscii(str);
    if (l == "voronoiradial" || l == "radial") return FractureMode::VoronoiRadial;
    if (l == "brickmasonry" || l == "brick" || l == "masonry") return FractureMode::BrickMasonry;
    if (l == "planarslice" || l == "planar" || l == "slice") return FractureMode::PlanarSlice;
    return FractureMode::VoronoiUniform;
}

DestructibleAssetStats DestructibleMeshData::ComputeStats(uint64_t compressedFileBytes) const {
    DestructibleAssetStats s{};
    for (const auto& c : Chunks) {
        if (c.Level == 0u) ++s.ChunkCountL0;
        else if (c.Level == 1u) ++s.ChunkCountL1;
        else ++s.ChunkCountL2;
        if (c.IsAnchor != 0u) ++s.AnchorCount;
        s.MaxHullVertices = std::max(s.MaxHullVertices, c.HullVertexCount);
    }
    for (size_t i = 0; i + 2u < Indices.size(); i += 3u) {
        const uint32_t vIdx = Indices[i];
        if (vIdx < Vertices.size()) {
            if (Vertices[vIdx].MaterialSlot == 0u) ++s.ExteriorTriangles;
            else ++s.InteriorTriangles;
        }
    }
    s.CsrDirectedEdges = Graph.GetEdgeCount();
    s.CookedHullBytes = static_cast<uint32_t>(CookedHullBlobs.size());
    s.UncompressedBytes = static_cast<uint64_t>(Chunks.size()) * sizeof(DestructibleChunkDesc) +
                          static_cast<uint64_t>(Vertices.size()) * sizeof(DestructibleChunkVertex) +
                          static_cast<uint64_t>(Indices.size()) * sizeof(uint32_t) +
                          static_cast<uint64_t>(HullVertices.size()) * sizeof(glm::vec3) +
                          static_cast<uint64_t>(CookedHullBlobs.size()) +
                          static_cast<uint64_t>(Graph.RowOffsets.size()) * sizeof(uint32_t) +
                          static_cast<uint64_t>(Graph.Neighbors.size()) * (sizeof(uint32_t) + sizeof(float) * 2u);
    s.CompressedBytes = compressedFileBytes;
    return s;
}

bool DestructibleMeshData::IsValid(std::string* outError) const {
    if (Chunks.empty()) {
        if (outError) *outError = "DestructibleMesh has no chunks";
        return false;
    }
    for (const auto& c : Chunks) {
        if (c.HullVertexCount > kDestructibleMaxHullVertices) {
            if (outError) *outError = "Chunk " + std::to_string(c.ChunkId) + " exceeds 24-vertex hull budget";
            return false;
        }
        if (static_cast<size_t>(c.VertexOffset) + c.VertexCount > Vertices.size() ||
            static_cast<size_t>(c.IndexOffset) + c.IndexCount > Indices.size() ||
            static_cast<size_t>(c.HullVertexOffset) + c.HullVertexCount > HullVertices.size()) {
            if (outError) *outError = "Chunk " + std::to_string(c.ChunkId) + " slice out of bounds";
            return false;
        }
        if (static_cast<size_t>(c.CookedHullBlobOffset) + c.CookedHullBlobSize > CookedHullBlobs.size()) {
            if (outError) *outError = "Chunk " + std::to_string(c.ChunkId) + " cooked hull blob out of bounds";
            return false;
        }
    }
    return true;
}

bool DestructibleMeshData::SerializeFracBinToBytes(std::vector<uint8_t>& outBytes, std::string* outError) const {
    if (!IsValid(outError)) return false;

    std::vector<uint8_t> secChnk;
    const uint32_t chnkCount = static_cast<uint32_t>(Chunks.size());
    AppendRaw(secChnk, &chnkCount, sizeof(uint32_t));
    AppendRaw(secChnk, Chunks.data(), Chunks.size() * sizeof(DestructibleChunkDesc));

    std::vector<uint8_t> secGeom;
    const uint32_t vCount = static_cast<uint32_t>(Vertices.size());
    const uint32_t iCount = static_cast<uint32_t>(Indices.size());
    AppendRaw(secGeom, &vCount, sizeof(uint32_t));
    AppendRaw(secGeom, &iCount, sizeof(uint32_t));
    AppendRaw(secGeom, Vertices.data(), Vertices.size() * sizeof(DestructibleChunkVertex));
    AppendRaw(secGeom, Indices.data(), Indices.size() * sizeof(uint32_t));

    std::vector<uint8_t> secHull;
    const uint32_t hvCount = static_cast<uint32_t>(HullVertices.size());
    const uint32_t blobSize = static_cast<uint32_t>(CookedHullBlobs.size());
    AppendRaw(secHull, &hvCount, sizeof(uint32_t));
    AppendRaw(secHull, &blobSize, sizeof(uint32_t));
    AppendRaw(secHull, HullVertices.data(), HullVertices.size() * sizeof(glm::vec3));
    AppendRaw(secHull, CookedHullBlobs.data(), CookedHullBlobs.size());

    std::vector<uint8_t> secGrph;
    const uint32_t rowCount = static_cast<uint32_t>(Graph.RowOffsets.size());
    const uint32_t edgeCount = static_cast<uint32_t>(Graph.Neighbors.size());
    AppendRaw(secGrph, &rowCount, sizeof(uint32_t));
    AppendRaw(secGrph, &edgeCount, sizeof(uint32_t));
    AppendRaw(secGrph, Graph.RowOffsets.data(), Graph.RowOffsets.size() * sizeof(uint32_t));
    AppendRaw(secGrph, Graph.Neighbors.data(), Graph.Neighbors.size() * sizeof(uint32_t));
    AppendRaw(secGrph, Graph.EdgeWeights.data(), Graph.EdgeWeights.size() * sizeof(float));
    AppendRaw(secGrph, Graph.SharedAreas.data(), Graph.SharedAreas.size() * sizeof(float));

    const auto stats = ComputeStats();
    DestructibleFracHeader hdr{};
    hdr.Version = kDestructibleSchemaVersion;
    hdr.FractureMode = static_cast<uint32_t>(Mode);
    hdr.Seed = Seed;
    hdr.ChunkCount = chnkCount;
    hdr.AnchorCount = stats.AnchorCount;
    hdr.MaxHullVertexCount = stats.MaxHullVertices;
    hdr.VertexCount = vCount;
    hdr.IndexCount = iCount;
    hdr.EdgeCount = edgeCount;
    hdr.BoundsMin[0] = BoundsMin.x; hdr.BoundsMin[1] = BoundsMin.y; hdr.BoundsMin[2] = BoundsMin.z;
    hdr.BoundsMax[0] = BoundsMax.x; hdr.BoundsMax[1] = BoundsMax.y; hdr.BoundsMax[2] = BoundsMax.z;

    const char tags[4][4]{ {'C','H','N','K'}, {'G','E','O','M'}, {'H','U','L','L'}, {'G','R','P','H'} };
    const std::vector<uint8_t>* rawSections[4]{ &secChnk, &secGeom, &secHull, &secGrph };
    std::vector<uint8_t> compSections[4];

    uint32_t offset = static_cast<uint32_t>(sizeof(DestructibleFracHeader));
    for (int i = 0; i < 4; ++i) {
        if (!CompressLZ4(*rawSections[i], compSections[i], false, 9, outError)) return false;
        std::memcpy(hdr.Sections[i].Tag, tags[i], 4);
        hdr.Sections[i].Offset = offset;
        hdr.Sections[i].CompressedSize = static_cast<uint32_t>(compSections[i].size());
        hdr.Sections[i].UncompressedSize = static_cast<uint32_t>(rawSections[i]->size());
        offset += hdr.Sections[i].CompressedSize;
    }

    outBytes.clear();
    outBytes.reserve(offset);
    AppendRaw(outBytes, &hdr, sizeof(hdr));
    for (int i = 0; i < 4; ++i) {
        AppendRaw(outBytes, compSections[i].data(), compSections[i].size());
    }
    return true;
}

bool DestructibleMeshData::DeserializeFracBinFromBytes(const uint8_t* data, size_t size, std::string* outError) {
    if (!data || size < sizeof(DestructibleFracHeader)) {
        if (outError) *outError = "Buffer smaller than KTDC FRAC header";
        return false;
    }
    DestructibleFracHeader hdr{};
    std::memcpy(&hdr, data, sizeof(hdr));
    if (std::memcmp(hdr.Magic, "KTDCFRAC", 8) != 0 || hdr.Version != kDestructibleSchemaVersion) {
        if (outError) *outError = "Invalid KTDC FRAC magic or schema version";
        return false;
    }
    std::vector<uint8_t> raw[4];
    const char tags[4][4]{ {'C','H','N','K'}, {'G','E','O','M'}, {'H','U','L','L'}, {'G','R','P','H'} };
    for (int i = 0; i < 4; ++i) {
        const auto& se = hdr.Sections[i];
        if (std::memcmp(se.Tag, tags[i], 4) != 0 ||
            static_cast<uint64_t>(se.Offset) + se.CompressedSize > size) {
            if (outError) *outError = "Invalid or truncated KTDC FRAC section header";
            return false;
        }
        raw[i].resize(se.UncompressedSize);
        if (!DecompressLZ4Into({data + se.Offset, se.CompressedSize}, raw[i], outError)) return false;
    }

    // CHNK
    {
        size_t cur = 0u;
        uint32_t cnt = 0u;
        if (!ReadRaw(raw[0].data(), raw[0].size(), cur, &cnt, sizeof(uint32_t))) return false;
        Chunks.resize(cnt);
        if (!ReadRaw(raw[0].data(), raw[0].size(), cur, Chunks.data(), cnt * sizeof(DestructibleChunkDesc))) return false;
    }
    // GEOM
    {
        size_t cur = 0u;
        uint32_t vCnt = 0u, iCnt = 0u;
        if (!ReadRaw(raw[1].data(), raw[1].size(), cur, &vCnt, sizeof(uint32_t)) ||
            !ReadRaw(raw[1].data(), raw[1].size(), cur, &iCnt, sizeof(uint32_t))) return false;
        Vertices.resize(vCnt);
        Indices.resize(iCnt);
        if (!ReadRaw(raw[1].data(), raw[1].size(), cur, Vertices.data(), vCnt * sizeof(DestructibleChunkVertex)) ||
            !ReadRaw(raw[1].data(), raw[1].size(), cur, Indices.data(), iCnt * sizeof(uint32_t))) return false;
    }
    // HULL
    {
        size_t cur = 0u;
        uint32_t hvCnt = 0u, bSize = 0u;
        if (!ReadRaw(raw[2].data(), raw[2].size(), cur, &hvCnt, sizeof(uint32_t)) ||
            !ReadRaw(raw[2].data(), raw[2].size(), cur, &bSize, sizeof(uint32_t))) return false;
        HullVertices.resize(hvCnt);
        CookedHullBlobs.resize(bSize);
        if (!ReadRaw(raw[2].data(), raw[2].size(), cur, HullVertices.data(), hvCnt * sizeof(glm::vec3)) ||
            !ReadRaw(raw[2].data(), raw[2].size(), cur, CookedHullBlobs.data(), bSize)) return false;
    }
    // GRPH
    {
        size_t cur = 0u;
        uint32_t rCnt = 0u, eCnt = 0u;
        if (!ReadRaw(raw[3].data(), raw[3].size(), cur, &rCnt, sizeof(uint32_t)) ||
            !ReadRaw(raw[3].data(), raw[3].size(), cur, &eCnt, sizeof(uint32_t))) return false;
        Graph.RowOffsets.resize(rCnt);
        Graph.Neighbors.resize(eCnt);
        Graph.EdgeWeights.resize(eCnt);
        Graph.SharedAreas.resize(eCnt);
        if (!ReadRaw(raw[3].data(), raw[3].size(), cur, Graph.RowOffsets.data(), rCnt * sizeof(uint32_t)) ||
            !ReadRaw(raw[3].data(), raw[3].size(), cur, Graph.Neighbors.data(), eCnt * sizeof(uint32_t)) ||
            !ReadRaw(raw[3].data(), raw[3].size(), cur, Graph.EdgeWeights.data(), eCnt * sizeof(float)) ||
            !ReadRaw(raw[3].data(), raw[3].size(), cur, Graph.SharedAreas.data(), eCnt * sizeof(float))) return false;
    }

    Mode = static_cast<FractureMode>(hdr.FractureMode);
    Seed = hdr.Seed;
    BoundsMin = {hdr.BoundsMin[0], hdr.BoundsMin[1], hdr.BoundsMin[2]};
    BoundsMax = {hdr.BoundsMax[0], hdr.BoundsMax[1], hdr.BoundsMax[2]};
    return IsValid(outError);
}

bool DestructibleMeshData::SaveFracBin(const std::filesystem::path& path, std::string* outError) const {
    std::vector<uint8_t> bytes;
    if (!SerializeFracBinToBytes(bytes, outError)) return false;
    if (!path.parent_path().empty()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    return FileSystem::WriteBinaryFileAtomically(path, bytes.data(), bytes.size(), outError);
}

bool DestructibleMeshData::LoadFracBin(const std::filesystem::path& path, std::string* outError) {
    const std::vector<uint8_t> bytes = FileSystem::ReadBinaryFile(path);
    if (bytes.empty()) {
        if (outError) *outError = "Failed to read .fracbin file: " + path.string();
        return false;
    }
    return DeserializeFracBinFromBytes(bytes.data(), bytes.size(), outError);
}

bool DestructibleMeshData::InspectFracBinHeader(const std::filesystem::path& path,
                                                DestructibleFracHeader& outHeader,
                                                uint64_t& outFileSize,
                                                std::string* outError) {
    const auto st = FileSystem::StatFile(path);
    if (!st.Exists || st.Size < sizeof(DestructibleFracHeader)) {
        if (outError) *outError = "Missing or truncated .fracbin file";
        return false;
    }
    outFileSize = st.Size;
    std::vector<uint8_t> head;
    if (!FileSystem::ReadFileRange(path, 0u, sizeof(DestructibleFracHeader), head) ||
        head.size() < sizeof(DestructibleFracHeader)) {
        if (outError) *outError = "Failed to read KTDC FRAC header";
        return false;
    }
    std::memcpy(&outHeader, head.data(), sizeof(DestructibleFracHeader));
    if (std::memcmp(outHeader.Magic, "KTDCFRAC", 8) != 0 || outHeader.Version != kDestructibleSchemaVersion) {
        if (outError) *outError = "Invalid KTDC FRAC magic or version";
        return false;
    }
    return true;
}

std::string DestructibleMeshData::SerializeAssetDSL() const {
    const auto stats = ComputeStats();
    std::ostringstream oss;
    oss << "DestructibleMesh {\n"
        << "    schemaVersion: " << SchemaVersion << ";\n"
        << "    name: " << AssetDSL::QuoteString(Name) << ";\n"
        << "    sourceMesh: " << AssetDSL::QuoteString(SourceMeshPath) << ";\n"
        << "    fracBin: " << AssetDSL::QuoteString(FracBinPath) << ";\n"
        << "    exteriorMaterial: " << AssetDSL::QuoteString(ExteriorMaterialPath) << ";\n"
        << "    interiorMaterial: " << AssetDSL::QuoteString(InteriorMaterialPath) << ";\n"
        << "    mode: " << AssetDSL::QuoteString(FractureModeToString(Mode)) << ";\n"
        << "    seed: " << Seed << ";\n"
        << "    chunkCount: " << Chunks.size() << ";\n"
        << "    anchorCount: " << stats.AnchorCount << ";\n"
        << "    maxHullVertices: " << stats.MaxHullVertices << ";\n"
        << "    damageThresholds: [" << ClusterDamageThreshold[0] << ", "
        << ClusterDamageThreshold[1] << ", " << ClusterDamageThreshold[2] << "];\n"
        << "    boundsMin: [" << BoundsMin.x << ", " << BoundsMin.y << ", " << BoundsMin.z << "];\n"
        << "    boundsMax: [" << BoundsMax.x << ", " << BoundsMax.y << ", " << BoundsMax.z << "];\n"
        << "}\n";
    return oss.str();
}

bool DestructibleMeshData::DeserializeAssetDSL(const std::string& dslText, std::string* outError) {
    AssetDocument doc;
    if (!AssetDSL::ParseSource(dslText, doc, outError) || !doc.Root || doc.Root->Type != "DestructibleMesh") {
        if (outError) *outError = "Failed to parse DestructibleMesh .kiteasset DSL";
        return false;
    }
    const auto& r = *doc.Root;
    SchemaVersion = r.GetUInt("schemaVersion", kDestructibleSchemaVersion);
    Name = r.GetString("name", "");
    SourceMeshPath = r.GetString("sourceMesh", "");
    FracBinPath = r.GetString("fracBin", "");
    ExteriorMaterialPath = r.GetString("exteriorMaterial", "");
    InteriorMaterialPath = r.GetString("interiorMaterial", "");
    Mode = StringToFractureMode(r.GetString("mode", "VoronoiUniform"));
    Seed = r.GetUInt("seed", 1337u);
    if (const auto* prop = r.GetProperty("damageThresholds")) {
        const auto vals = prop->AsFloatArray();
        for (size_t i = 0; i < std::min<size_t>(vals.size(), 3u); ++i) ClusterDamageThreshold[i] = vals[i];
    }
    BoundsMin = r.GetVec3("boundsMin", BoundsMin);
    BoundsMax = r.GetVec3("boundsMax", BoundsMax);
    return true;
}

} // namespace Kite
