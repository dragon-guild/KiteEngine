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

#include <Kite/TerrainImporter.hpp>

#include <Kite/Compression.hpp>
#include <Kite/DataComponents.hpp>
#include <Kite/DecodedImage.hpp>
#include <Kite/Entity.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/SceneData.hpp>
#include <Kite/SceneDataDocument.hpp>
#include <Kite/SectionedBinaryContainer.hpp>
#include <Kite/TerrainCooker.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace Kite {
namespace {

    using namespace AssetImportCommon;

    struct ChunkDirectoryEntryPOD {
        uint32_t HeightOffset = 0u;
        uint32_t HeightStoredSize = 0u;
        uint32_t HeightUncompressedSize = 0u;
        uint8_t HeightCompressed = 0u;
        uint8_t HasHoles = 0u;
        uint8_t Reserved[2]{};
        uint32_t HoleOffset = 0u;
        uint32_t HoleByteSize = 0u;
        uint32_t Splat0Offset = 0u;
        uint32_t Splat0StoredSize = 0u;
        uint32_t Splat0UncompressedSize = 0u;
        uint32_t Splat1Offset = 0u;
        uint32_t Splat1StoredSize = 0u;
        uint32_t Splat1UncompressedSize = 0u;
        uint8_t Splat0Compressed = 0u;
        uint8_t Splat1Compressed = 0u;
        uint8_t Pad2[2]{};
        float ChunkMinY = 0.0f;
        float ChunkMaxY = 0.0f;
    };
    static_assert(std::is_trivially_copyable_v<ChunkDirectoryEntryPOD>);

    struct TerrMetaHeaderPOD {
        uint32_t Magic = 0x54455231u; // '1RET'
        uint32_t Width = 0u;
        uint32_t Depth = 0u;
        uint32_t ChunkSize = 33u;
        uint32_t ChunksX = 0u;
        uint32_t ChunksZ = 0u;
        uint32_t LayerCount = 1u;
        uint32_t SplatResolutionPerChunk = 32u;
        float Spacing = 1.0f;
        float Elevation = 0.0f;
        float MinHeight = 0.0f;
        float MaxHeight = 60.0f;
        float Friction = 0.85f;
        float Restitution = 0.05f;
        uint32_t SurfaceTagLen = 0u;
        uint32_t MaterialPathLen = 0u;
    };
    static_assert(std::is_trivially_copyable_v<TerrMetaHeaderPOD>);

    struct TerrHpgsHeaderPOD {
        uint32_t Magic = 0x53475048u; // 'HPGS'
        uint32_t FormatVersion = 3u;
        uint32_t PixelFormat = 1u;
        uint32_t TileSize = 128u;
        uint32_t TilesX = 0u;
        uint32_t TilesZ = 0u;
        uint32_t PageCount = 0u;
        uint32_t Width = 0u;
        uint32_t Depth = 0u;
        float MinHeight = 0.0f;
        float MaxHeight = 60.0f;
    };
    static_assert(std::is_trivially_copyable_v<TerrHpgsHeaderPOD>);

    struct TerrHpgsPageEntryPOD {
        uint32_t DataOffset = 0u;
        uint32_t StoredSize = 0u;
        uint32_t UncompressedSize = 0u;
        uint16_t PixelWidth = 0u;
        uint16_t PixelHeight = 0u;
        uint8_t Compressed = 0u;
        uint8_t Pad[3]{};
        float MinY = 0.0f;
        float MaxY = 0.0f;
    };
    static_assert(std::is_trivially_copyable_v<TerrHpgsPageEntryPOD>);

    struct TerrClipHeaderPOD {
        uint32_t Magic = 0x50494C43u; // 'CLIP'
        uint32_t FormatVersion = 3u;
        uint8_t RenderMode = 0u;
        uint8_t ClipmapEnabled = 0u;
        uint8_t HeightFormat = 0u;
        uint8_t Reserved = 0u;
        uint32_t AtlasTileSize = 256u;
        uint32_t AtlasTilesPerSide = 8u;
        uint32_t ClipmapRings = 8u;
        uint32_t DeformResolution = 1024u;
        uint32_t MaxPhysicsPatchesPerStep = 4u;
        float BaseCellMeters = 1.0f;
        float ClipmapRadiusMeters = 16384.0f;
        float DeformGridMeters = 256.0f;
        float CollisionDeformThreshold = 0.15f;
        float RTProxyRadiusMeters = 128.0f;
    };
    static_assert(std::is_trivially_copyable_v<TerrClipHeaderPOD>);

    void AppendPod(std::vector<uint8_t>& dst, const void* ptr, size_t size) {
        const auto* b = static_cast<const uint8_t*>(ptr);
        dst.insert(dst.end(), b, b + size);
    }

    void AppendStr(std::vector<uint8_t>& dst, std::string_view s) {
        const uint32_t len = static_cast<uint32_t>(s.size());
        AppendPod(dst, &len, sizeof(len));
        if (len > 0u) {
            dst.insert(dst.end(), reinterpret_cast<const uint8_t*>(s.data()),
                       reinterpret_cast<const uint8_t*>(s.data()) + len);
        }
    }

    uint16_t QuantizeHeightU16(float h, float effMin, float effSpan) noexcept {
        const double norm = std::clamp(static_cast<double>(h - effMin) / static_cast<double>(effSpan), 0.0, 1.0);
        return static_cast<uint16_t>(std::llround(norm * 65535.0));
    }

    void CompressOrStoreChunk(const void* src,
                              size_t srcBytes,
                              std::vector<uint8_t>& outStored,
                              bool& outCompressed) {
        outStored.clear();
        outCompressed = false;
        if (srcBytes == 0u) return;
        std::vector<uint8_t> compressed;
        if (CompressLZ4(std::span<const uint8_t>(static_cast<const uint8_t*>(src), srcBytes),
                        compressed, false, 9, nullptr) &&
            !compressed.empty() &&
            compressed.size() < srcBytes) {
            outStored = std::move(compressed);
            outCompressed = true;
            return;
        }
        const auto* b = static_cast<const uint8_t*>(src);
        outStored.assign(b, b + srcBytes);
    }

    bool ApplyRawSplatBank(const std::filesystem::path& rawPath,
                           uint32_t splatW,
                           uint32_t splatH,
                           bool isSecondBank,
                           ParsedTerrainKtdc& terrain,
                           std::string& outError) {
        if (rawPath.empty()) return true;
        if (splatW < 2u || splatH < 2u) {
            outError = "Splatmap import requires valid --splat-width and --splat-height (>= 2)";
            return false;
        }
        const auto raw = FileSystem::ReadBinaryFile(rawPath);
        const size_t expected = static_cast<size_t>(splatW) * splatH * 4u;
        if (raw.size() < expected) {
            outError = "Splatmap raw RGBA8 file is smaller than expected width*height*4: " + PathToUtf8(rawPath);
            return false;
        }

        const uint32_t splatRes = terrain.SplatResolutionPerChunk;
        const size_t chunkBytes = static_cast<size_t>(splatRes) * splatRes * 4u;
        const float worldW = static_cast<float>(std::max(1u, terrain.Width - 1u));
        const float worldD = static_cast<float>(std::max(1u, terrain.Depth - 1u));
        const float step = static_cast<float>(terrain.ChunkSize - 1u);

        for (uint32_t cz = 0u; cz < terrain.ChunksZ; ++cz) {
            for (uint32_t cx = 0u; cx < terrain.ChunksX; ++cx) {
                auto& dstVec = isSecondBank
                    ? terrain.Chunks[cz * terrain.ChunksX + cx].Splat1RGBA
                    : terrain.Chunks[cz * terrain.ChunksX + cx].Splat0RGBA;
                dstVec.resize(chunkBytes);
                const float chunkMinX = static_cast<float>(cx) * step;
                const float chunkMaxX = std::min(worldW, chunkMinX + step);
                const float chunkMinZ = static_cast<float>(cz) * step;
                const float chunkMaxZ = std::min(worldD, chunkMinZ + step);

                for (uint32_t sz = 0u; sz < splatRes; ++sz) {
                    const float v = (splatRes > 1u) ? (static_cast<float>(sz) / static_cast<float>(splatRes - 1u)) : 0.0f;
                    const float gz = chunkMinZ + (chunkMaxZ - chunkMinZ) * v;
                    const uint32_t py = std::min(splatH - 1u, static_cast<uint32_t>(std::llround((gz / worldD) * (splatH - 1u))));
                    for (uint32_t sx = 0u; sx < splatRes; ++sx) {
                        const float u = (splatRes > 1u) ? (static_cast<float>(sx) / static_cast<float>(splatRes - 1u)) : 0.0f;
                        const float gx = chunkMinX + (chunkMaxX - chunkMinX) * u;
                        const uint32_t px = std::min(splatW - 1u, static_cast<uint32_t>(std::llround((gx / worldW) * (splatW - 1u))));
                        const size_t srcIdx = (static_cast<size_t>(py) * splatW + px) * 4u;
                        const size_t dstIdx = (static_cast<size_t>(sz) * splatRes + sx) * 4u;
                        for (int c = 0; c < 4; ++c) {
                            dstVec[dstIdx + c] = raw[srcIdx + c];
                        }
                    }
                }
            }
        }
        return true;
    }

    float SmoothRangeScore(float val, float minVal, float maxVal, float softMargin) noexcept {
        if (maxVal <= minVal) {
            return (std::abs(val - minVal) <= softMargin) ? 1.0f : 0.0f;
        }
        const float m = std::max(0.01f, softMargin);
        const float lo = std::clamp((val - (minVal - m)) / m, 0.0f, 1.0f);
        const float hi = std::clamp(((maxVal + m) - val) / m, 0.0f, 1.0f);
        return lo * hi;
    }

    std::array<uint8_t, 8> QuantizeWeightsSum255(const std::array<float, 8>& scores, uint32_t count) noexcept {
        const uint32_t n = std::clamp(count, 1u, 8u);
        float sum = 0.0f;
        for (uint32_t i = 0u; i < n; ++i) {
            sum += std::max(0.0f, scores[i]);
        }
        std::array<uint8_t, 8> out{};
        if (sum <= 1e-6f) {
            out[0] = 255u;
            return out;
        }
        std::array<float, 8> frac{};
        int total = 0;
        for (uint32_t i = 0u; i < n; ++i) {
            const float scaled = (std::max(0.0f, scores[i]) / sum) * 255.0f;
            const int floored = static_cast<int>(std::floor(scaled));
            out[i] = static_cast<uint8_t>(std::clamp(floored, 0, 255));
            frac[i] = scaled - static_cast<float>(floored);
            total += out[i];
        }
        while (total < 255) {
            uint32_t best = 0u;
            for (uint32_t i = 1u; i < n; ++i) {
                if (frac[i] > frac[best]) best = i;
            }
            ++out[best];
            frac[best] = -1.0f;
            ++total;
        }
        while (total > 255) {
            uint32_t best = 0u;
            for (uint32_t i = 1u; i < n; ++i) {
                if (out[i] > 0u && frac[i] < frac[best]) best = i;
            }
            if (out[best] == 0u) break;
            --out[best];
            frac[best] = 2.0f;
            --total;
        }
        return out;
    }

    std::vector<CookedTerrainLayerInfo> BuildTerrainLayers(const TerrainImportRequest& request) {
        std::vector<CookedTerrainLayerInfo> layers;
        std::string biomeLower = request.BiomePreset;
        std::transform(biomeLower.begin(), biomeLower.end(), biomeLower.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });

        if (biomeLower == "island") {
            const float minH = request.MinHeight;
            const float maxH = request.MaxHeight;
            const float span = std::max(10.0f, maxH - minH);
            const float seaY = request.AddOcean
                ? static_cast<float>(request.OceanSeaLevelY)
                : (minH + span * 0.004f);

            CookedTerrainLayerInfo sand{};
            sand.Name = "Sand";
            sand.SurfaceTag = "Sand";
            sand.GroundAlbedoRGB = { 0.84f, 0.72f, 0.56f };
            sand.RoughnessScale = 0.90f;
            sand.TilingScale = 0.07f;
            sand.SlopeMinDeg = 0.0f;
            sand.SlopeMaxDeg = 22.0f;
            sand.HeightMin = minH - 50.0f;
            sand.HeightMax = seaY + std::max(2.2f, span * 0.015f);

            CookedTerrainLayerInfo grass{};
            grass.Name = "Grass";
            grass.SurfaceTag = "Grass";
            grass.GroundAlbedoRGB = { 0.42f, 0.52f, 0.22f };
            grass.RoughnessScale = 0.88f;
            grass.TilingScale = 0.08f;
            grass.SlopeMinDeg = 0.0f;
            grass.SlopeMaxDeg = 34.0f;
            grass.HeightMin = seaY + std::max(1.0f, span * 0.006f);
            grass.HeightMax = minH + span * 0.54f;

            CookedTerrainLayerInfo dirt{};
            dirt.Name = "Dirt_Moss";
            dirt.SurfaceTag = "Dirt";
            dirt.GroundAlbedoRGB = { 0.54f, 0.44f, 0.32f };
            dirt.RoughnessScale = 0.90f;
            dirt.TilingScale = 0.06f;
            dirt.SlopeMinDeg = 26.0f;
            dirt.SlopeMaxDeg = 42.0f;
            dirt.HeightMin = seaY + std::max(1.2f, span * 0.008f);
            dirt.HeightMax = minH + span * 0.78f;

            CookedTerrainLayerInfo rock{};
            rock.Name = "Cliff_Rock";
            rock.SurfaceTag = "Rock";
            rock.GroundAlbedoRGB = { 0.42f, 0.39f, 0.36f };
            rock.RoughnessScale = 0.84f;
            rock.TilingScale = 0.035f;
            rock.SlopeMinDeg = 35.0f;
            rock.SlopeMaxDeg = 90.0f;
            rock.HeightMin = seaY + 0.5f;
            rock.HeightMax = maxH + 500.0f;

            CookedTerrainLayerInfo snow{};
            snow.Name = "Snow";
            snow.SurfaceTag = "Snow";
            snow.GroundAlbedoRGB = { 0.90f, 0.92f, 0.95f };
            snow.RoughnessScale = 0.70f;
            snow.TilingScale = 0.06f;
            snow.SlopeMinDeg = 0.0f;
            snow.SlopeMaxDeg = 40.0f;
            snow.HeightMin = minH + span * 0.72f;
            snow.HeightMax = maxH + 500.0f;

            layers = { sand, grass, dirt, rock, snow };
        } else {
            CookedTerrainLayerInfo def{};
            def.Name = "Default";
            def.SurfaceTag = "Terrain";
            layers.push_back(std::move(def));
        }

        for (const auto& ov : request.LayerOverrides) {
            if (ov.LayerIndex >= 8u) continue;
            while (layers.size() <= ov.LayerIndex) {
                CookedTerrainLayerInfo extra{};
                extra.Name = "Layer_" + std::to_string(layers.size());
                extra.SurfaceTag = "Terrain";
                layers.push_back(std::move(extra));
            }
            auto& dst = layers[ov.LayerIndex];
            if (!ov.Name.empty()) dst.Name = ov.Name;
            if (!ov.MaterialPath.empty()) {
                dst.MaterialPath = ov.MaterialPath;
                dst.SyncFromMaterialAsset = true;
            }
            if (!ov.AlbedoPath.empty()) dst.AlbedoPath = ov.AlbedoPath;
            if (!ov.NormalPath.empty()) dst.NormalPath = ov.NormalPath;
            if (!ov.ORMPath.empty()) dst.ORMPath = ov.ORMPath;
            if (ov.HasTiling) dst.TilingScale = std::max(1e-3f, ov.TilingScale);
            if (ov.HasColor) dst.GroundAlbedoRGB = ov.GroundAlbedoRGB;
        }
        return layers;
    }

    float Hash2D(int32_t x, int32_t z) noexcept {
        uint32_t h = (static_cast<uint32_t>(x) * 0x27d4eb2du) ^ (static_cast<uint32_t>(z) * 0x165667b1u);
        h ^= h >> 15u; h *= 0x85ebca6bu;
        h ^= h >> 13u; h *= 0xc2b2ae35u;
        h ^= h >> 16u;
        return static_cast<float>(h & 0xFFFFu) * (1.0f / 65536.0f);
    }

    float ValueNoise2D(float x, float z) noexcept {
        const float fx = std::floor(x);
        const float fz = std::floor(z);
        const int32_t ix = static_cast<int32_t>(fx);
        const int32_t iz = static_cast<int32_t>(fz);
        const float tx = x - fx;
        const float tz = z - fz;
        const float ux = tx * tx * (3.0f - 2.0f * tx);
        const float uz = tz * tz * (3.0f - 2.0f * tz);
        const float a = Hash2D(ix, iz);
        const float b = Hash2D(ix + 1, iz);
        const float c = Hash2D(ix, iz + 1);
        const float d = Hash2D(ix + 1, iz + 1);
        const float ab = a + (b - a) * ux;
        const float cd = c + (d - c) * ux;
        return ab + (cd - ab) * uz;
    }

    // Deterministic world-space 3-octave FBM in [-1, 1] for breaking uniform slope/altitude splat bands.
    float Fbm2D(float wx, float wz) noexcept {
        const float o0 = ValueNoise2D(wx * 0.008f, wz * 0.008f) * 2.0f - 1.0f;
        const float o1 = ValueNoise2D(wx * 0.025f + 17.3f, wz * 0.025f - 29.1f) * 2.0f - 1.0f;
        const float o2 = ValueNoise2D(wx * 0.075f - 41.7f, wz * 0.075f + 13.9f) * 2.0f - 1.0f;
        return o0 * 0.55f + o1 * 0.30f + o2 * 0.15f;
    }

    void ComputeAutoSplatFromHeightAndSlope(ParsedTerrainKtdc& terrain, bool fillBank0, bool fillBank1) {
        if ((!fillBank0 && !fillBank1) || terrain.Width < 2u || terrain.Depth < 2u || terrain.Heights.empty()) {
            return;
        }
        const uint32_t activeLayers = std::clamp<uint32_t>(static_cast<uint32_t>(terrain.Layers.size()), 1u, 8u);
        const uint32_t step = terrain.ChunkSize - 1u;
        const uint32_t splatRes = terrain.SplatResolutionPerChunk;
        const size_t chunkBytes = static_cast<size_t>(splatRes) * splatRes * 4u;
        const float spacing = std::max(0.0625f, terrain.Spacing);
        const float spanH = std::max(1.0f, terrain.MaxHeight - terrain.MinHeight);
        const float heightMargin = std::max(2.0f, spanH * 0.04f);

        auto readH = [&](uint32_t x, uint32_t z) noexcept -> float {
            const uint32_t cx = std::min(x, terrain.Width - 1u);
            const uint32_t cz = std::min(z, terrain.Depth - 1u);
            return terrain.Heights[static_cast<size_t>(cz) * terrain.Width + cx];
        };

        for (uint32_t cz = 0u; cz < terrain.ChunksZ; ++cz) {
            const uint32_t startZ = cz * step;
            const uint32_t endZ = std::min(startZ + step, terrain.Depth - 1u);
            for (uint32_t cx = 0u; cx < terrain.ChunksX; ++cx) {
                const uint32_t startX = cx * step;
                const uint32_t endX = std::min(startX + step, terrain.Width - 1u);
                auto& chunk = terrain.Chunks[cz * terrain.ChunksX + cx];
                if (fillBank0) chunk.Splat0RGBA.assign(chunkBytes, 0u);
                if (fillBank1) chunk.Splat1RGBA.assign(chunkBytes, 0u);

                for (uint32_t py = 0u; py < splatRes; ++py) {
                    const float v = (splatRes > 1u) ? (static_cast<float>(py) / static_cast<float>(splatRes - 1u)) : 0.0f;
                    const float gzF = static_cast<float>(startZ) + v * static_cast<float>(std::max(1u, endZ - startZ));
                    const uint32_t z0 = std::min(static_cast<uint32_t>(std::floor(gzF)), terrain.Depth - 2u);
                    const float tz = std::clamp(gzF - static_cast<float>(z0), 0.0f, 1.0f);

                    for (uint32_t px = 0u; px < splatRes; ++px) {
                        const float u = (splatRes > 1u) ? (static_cast<float>(px) / static_cast<float>(splatRes - 1u)) : 0.0f;
                        const float gxF = static_cast<float>(startX) + u * static_cast<float>(std::max(1u, endX - startX));
                        const uint32_t x0 = std::min(static_cast<uint32_t>(std::floor(gxF)), terrain.Width - 2u);
                        const float tx = std::clamp(gxF - static_cast<float>(x0), 0.0f, 1.0f);

                        const float h00 = readH(x0, z0);
                        const float h10 = readH(x0 + 1u, z0);
                        const float h01 = readH(x0, z0 + 1u);
                        const float h11 = readH(x0 + 1u, z0 + 1u);
                        const float localH = terrain.Elevation +
                            (h00 + (h10 - h00) * tx) * (1.0f - tz) +
                            (h01 + (h11 - h01) * tx) * tz;

                        const float dhdx = ((h10 - h00) * (1.0f - tz) + (h11 - h01) * tz) / spacing;
                        const float dhdz = ((h01 - h00) * (1.0f - tx) + (h11 - h10) * tx) / spacing;
                        const float slopeDeg = std::atan(std::hypot(dhdx, dhdz)) * (180.0f / 3.14159265359f);

                        const float wx = gxF * spacing;
                        const float wz = gzF * spacing;
                        const float slopeNoise = Fbm2D(wx, wz);
                        const float heightNoise = Fbm2D(wx + 317.3f, wz - 149.7f);
                        const float patchNoise = Fbm2D(wx * 0.7f - 83.1f, wz * 0.7f + 211.9f);
                        const float shoreGuard = std::clamp((localH - (terrain.MinHeight + 2.5f)) / 6.0f, 0.0f, 1.0f);
                        const float noisySlope = std::clamp(slopeDeg + slopeNoise * 7.5f * shoreGuard, 0.0f, 90.0f);
                        const float noisyH = localH + heightNoise * (spanH * 0.06f) * shoreGuard;
                        const float dirtMod = 0.55f + 0.45f * std::clamp(0.5f + 0.5f * patchNoise, 0.0f, 1.0f);

                        std::array<float, 8> scores{};
                        for (uint32_t l = 0u; l < activeLayers; ++l) {
                            const auto& lr = terrain.Layers[l];
                            const float sScore = SmoothRangeScore(noisySlope, lr.SlopeMinDeg, lr.SlopeMaxDeg, 7.5f);
                            const float hScore = SmoothRangeScore(noisyH, lr.HeightMin, lr.HeightMax, heightMargin);
                            float score = sScore * hScore;
                            if (lr.SurfaceTag == "Dirt" || lr.Name.find("Dirt") != std::string::npos) {
                                const float pocket = SmoothRangeScore(slopeDeg, 10.0f, 26.0f, 5.0f) *
                                                     SmoothRangeScore(noisyH, lr.HeightMin, lr.HeightMax, heightMargin) *
                                                     std::max(0.0f, patchNoise) * 0.65f;
                                score = std::max(score * dirtMod, pocket);
                            }
                            scores[l] = score;
                        }
                        const auto w = QuantizeWeightsSum255(scores, activeLayers);
                        const size_t dstIdx = (static_cast<size_t>(py) * splatRes + px) * 4u;
                        if (fillBank0) {
                            for (int c = 0; c < 4; ++c) chunk.Splat0RGBA[dstIdx + c] = w[c];
                        }
                        if (fillBank1) {
                            for (int c = 0; c < 4; ++c) chunk.Splat1RGBA[dstIdx + c] = w[4 + c];
                        }
                    }
                }
            }
        }
    }

    bool SceneHasSection(const SceneData& sceneData, std::string_view sectionName) {
        const auto& reg = sceneData.GetRegistry();
        for (const auto id : reg.view<IDComponent>()) {
            Entity e{ id, const_cast<SceneData*>(&sceneData) };
            const auto* passive = sceneData.GetPassiveSections(e);
            if (!passive) continue;
            for (const auto& sec : *passive) {
                if (sec.SectionName == sectionName) return true;
            }
        }
        return false;
    }

    void AddDefaultSkyAndSunIfMissing(SceneData& sceneData) {
        if (!SceneHasSection(sceneData, "SkyboxComponent")) {
            Entity sky = sceneData.CreateEntity("Atmospheric Skybox");
            sky.GetComponent<TransformComponent>() = TransformComponent(
                glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f));
            sceneData.StorePassiveSection(sky, "SkyboxComponent", {
                "      Enabled: true",
                "      EnvironmentLighting: true",
                "      SkyboxType: 2",
                "      Intensity: 1.000000",
                "      Exposure: 1.000000",
                "      ZenithColor: [ 0.180000 , 0.420000 , 0.780000 ]",
                "      HorizonColor: [ 0.700000 , 0.820000 , 0.950000 ]",
                "      GroundColor: [ 0.180000 , 0.160000 , 0.140000 ]",
                "      SyncWithSun: true",
                "      HemisphereAmbient: true",
                "      GroundAlbedo: [ 0.280000 , 0.320000 , 0.260000 ]",
                "      LowerHemisphereColor: [ 0.300000 , 0.420000 , 0.450000 ]",
                "      AerialPerspectiveDistanceKm: 28.000000",
                "      AerialPerspectiveIntensity: 0.550000"
            });
        }
        if (!SceneHasSection(sceneData, "DirectionalLightComponent")) {
            Entity sun = sceneData.CreateEntity("Directional Light");
            sun.GetComponent<TransformComponent>() = TransformComponent(
                glm::vec3(0.0f, 25.0f, 0.0f),
                glm::quat(0.837319f, -0.390448f, 0.346829f, 0.161729f),
                glm::vec3(1.0f));
            sceneData.StorePassiveSection(sun, "DirectionalLightComponent", {
                "      Color: [ 1.000000 , 0.980000 , 0.920000 ]",
                "      Intensity: 1.000000",
                "      AmbientIntensity: 0.420000",
                "      SourceAngleDeg: 0.530000",
                "      AtmosphereSunLight: true",
                "      AtmosphereSunIndex: 0",
                "      DirectionMode: 1",
                "      Azimuth: 55.000000",
                "      Elevation: 42.000000",
                "      CastShadows: true"
            });
        }
    }

} // namespace

    std::string TerrainCooker::HexEncode(std::string_view text) {
        static constexpr char kHex[] = "0123456789abcdef";
        std::string out;
        out.reserve(text.size() * 2u);
        for (unsigned char c : text) {
            out.push_back(kHex[(c >> 4u) & 0xFu]);
            out.push_back(kHex[c & 0xFu]);
        }
        return out;
    }

    std::string TerrainCooker::EncodeHexToken(std::string_view text) {
        if (text.empty()) return "-";
        return "h:" + HexEncode(text);
    }

    bool TerrainCooker::BuildPassiveTerrainV2Payload(const ParsedPassiveTerrainV2& desc,
                                                     std::string& outPayloadText,
                                                     std::string& outHexPayload) {
        outPayloadText.clear();
        outHexPayload.clear();
        if (desc.Width < 2u || desc.Depth < 2u || desc.Width > 8192u || desc.Depth > 8192u ||
            (desc.ChunkSize != 33u && desc.ChunkSize != 65u) ||
            desc.SplatResolutionPerChunk == 0u || desc.SplatResolutionPerChunk > 512u ||
            desc.Layers.empty() || desc.Layers.size() > 8u) {
            return false;
        }

        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::setprecision(9)
            << "terrain-native-v2 "
            << desc.Width << ' '
            << desc.Depth << ' '
            << desc.ChunkSize << ' '
            << desc.SplatResolutionPerChunk << ' '
            << desc.Spacing << ' '
            << desc.Elevation << ' '
            << desc.MinHeight << ' '
            << desc.MaxHeight << ' '
            << desc.Friction << ' '
            << desc.Restitution << ' '
            << EncodeHexToken(desc.SurfaceTag.empty() ? "Terrain" : desc.SurfaceTag) << ' '
            << EncodeHexToken(desc.AssetPath) << ' '
            << EncodeHexToken(desc.DataPath) << ' '
            << EncodeHexToken(desc.MaterialPath) << ' '
            << desc.Layers.size();

        for (const auto& l : desc.Layers) {
            out << ' ' << EncodeHexToken(l.Name)
                << ' ' << EncodeHexToken(l.AlbedoPath)
                << ' ' << EncodeHexToken(l.NormalPath)
                << ' ' << EncodeHexToken(l.ORMPath)
                << ' ' << EncodeHexToken(l.SurfaceTag.empty() ? "Terrain" : l.SurfaceTag)
                << ' ' << l.TilingScale
                << ' ' << l.RoughnessScale
                << ' ' << l.MetallicScale
                << ' ' << l.GroundAlbedoRGB[0]
                << ' ' << l.GroundAlbedoRGB[1]
                << ' ' << l.GroundAlbedoRGB[2]
                << ' ' << l.SlopeMinDeg
                << ' ' << l.SlopeMaxDeg
                << ' ' << l.HeightMin
                << ' ' << l.HeightMax;
        }

        if (desc.EnableStreaming) {
            out << " streaming=1 "
                << desc.StreamInRadius << ' '
                << desc.StreamOutRadius << ' '
                << desc.StreamRamBudgetBytes << ' '
                << desc.StreamVramBudgetBytes << ' '
                << std::clamp(desc.StreamMaxConcurrentLoads, 1u, 16u);
        }
        if (desc.HasClipmapConfig || desc.ClipmapEnabled) {
            out << " clipmap=" << (desc.ClipmapEnabled ? 1 : 0) << ' '
                << desc.ClipmapHeightFormat << ' '
                << desc.ClipmapAtlasTileSize << ' '
                << desc.ClipmapAtlasTilesPerSide << ' '
                << desc.ClipmapRings << ' '
                << std::max(0.0625f, desc.ClipmapBaseCellMeters) << ' '
                << std::max(64.0f, desc.ClipmapRadiusMeters) << ' '
                << std::clamp(desc.DeformResolution, 128u, 2048u) << ' '
                << std::max(16.0f, desc.DeformGridMeters) << ' '
                << std::clamp(desc.CollisionDeformThreshold, 0.005f, 5.0f) << ' '
                << std::clamp(desc.MaxPhysicsPatchesPerStep, 1u, 64u) << ' '
                << std::max(0.0f, desc.RTProxyRadiusMeters);
        }

        outPayloadText = out.str();
        outHexPayload = HexEncode(outPayloadText);
        return !outHexPayload.empty();
    }

    bool TerrainCooker::SerializeTerrainKtdc(const ParsedTerrainKtdc& terrain,
                                             bool includeClipmap,
                                             bool clipmapEnabled,
                                             std::vector<uint8_t>& outBytes,
                                             std::string* outError) {
        outBytes.clear();
        if (terrain.Width < 2u || terrain.Depth < 2u || terrain.Width > 8192u || terrain.Depth > 8192u ||
            (terrain.ChunkSize != 33u && terrain.ChunkSize != 65u) ||
            terrain.SplatResolutionPerChunk == 0u || terrain.SplatResolutionPerChunk > 512u ||
            terrain.Layers.empty() || terrain.Layers.size() > 8u) {
            if (outError) *outError = "Invalid terrain dimensions, chunk size, splat resolution, or layers";
            return false;
        }
        const uint32_t step = terrain.ChunkSize - 1u;
        const uint32_t cxCount = (terrain.Width - 2u) / step + 1u;
        const uint32_t czCount = (terrain.Depth - 2u) / step + 1u;
        const uint32_t totalChunks = cxCount * czCount;
        if (totalChunks == 0u) {
            if (outError) *outError = "Terrain reports zero chunks";
            return false;
        }

        float effMin = terrain.MinHeight;
        float effMax = terrain.MaxHeight;
        for (float h : terrain.Heights) {
            if (std::isfinite(h)) {
                effMin = std::min(effMin, h);
                effMax = std::max(effMax, h);
            }
        }
        if (effMax - effMin < 1.0f) effMax = effMin + 1.0f;
        const float heightSpan = effMax - effMin;

        const uint32_t splatRes = terrain.SplatResolutionPerChunk;
        const size_t splatBytes = static_cast<size_t>(splatRes) * splatRes * 4u;

        std::vector<ChunkDirectoryEntryPOD> chunkDir(totalChunks);
        std::vector<uint8_t> chkhBytes;
        std::vector<uint8_t> holeBytes;
        std::vector<uint8_t> splaBytes;
        std::vector<uint16_t> haloU16(static_cast<size_t>(totalChunks) * 4u * terrain.ChunkSize, 0u);
        std::vector<uint16_t> chunkU16(static_cast<size_t>(terrain.ChunkSize) * terrain.ChunkSize);
        std::vector<uint8_t> holeBits;
        std::vector<uint8_t> scratch;
        std::vector<uint8_t> splatDefault;

        auto readGlobalH = [&](int64_t gx, int64_t gz) noexcept -> float {
            if (terrain.Heights.empty()) return 0.0f;
            const uint32_t cx = static_cast<uint32_t>(std::clamp<int64_t>(gx, 0, terrain.Width - 1u));
            const uint32_t cz = static_cast<uint32_t>(std::clamp<int64_t>(gz, 0, terrain.Depth - 1u));
            return terrain.Heights[static_cast<size_t>(cz) * terrain.Width + cx];
        };

        for (uint32_t cz = 0u; cz < czCount; ++cz) {
            for (uint32_t cx = 0u; cx < cxCount; ++cx) {
                const uint32_t chunkIdx = cz * cxCount + cx;
                auto& dir = chunkDir[chunkIdx];
                const uint32_t baseX = cx * step;
                const uint32_t baseZ = cz * step;
                float cMinY = 1e20f;
                float cMaxY = -1e20f;

                for (uint32_t lz = 0u; lz < terrain.ChunkSize; ++lz) {
                    const uint32_t gz = std::min(baseZ + lz, terrain.Depth - 1u);
                    for (uint32_t lx = 0u; lx < terrain.ChunkSize; ++lx) {
                        const uint32_t gx = std::min(baseX + lx, terrain.Width - 1u);
                        const float h = terrain.Heights.empty()
                            ? 0.0f
                            : terrain.Heights[static_cast<size_t>(gz) * terrain.Width + gx];
                        cMinY = std::min(cMinY, h);
                        cMaxY = std::max(cMaxY, h);
                        chunkU16[static_cast<size_t>(lz) * terrain.ChunkSize + lx] =
                            QuantizeHeightU16(h, effMin, heightSpan);
                    }
                }
                dir.ChunkMinY = cMinY;
                dir.ChunkMaxY = cMaxY;

                const size_t haloBase = static_cast<size_t>(chunkIdx) * 4u * terrain.ChunkSize;
                const int64_t endX = std::min<int64_t>(static_cast<int64_t>(baseX) + step, terrain.Width - 1u);
                const int64_t endZ = std::min<int64_t>(static_cast<int64_t>(baseZ) + step, terrain.Depth - 1u);
                for (uint32_t i = 0u; i < terrain.ChunkSize; ++i) {
                    const int64_t gz = std::min<int64_t>(static_cast<int64_t>(baseZ) + i, terrain.Depth - 1u);
                    const int64_t gx = std::min<int64_t>(static_cast<int64_t>(baseX) + i, terrain.Width - 1u);
                    haloU16[haloBase + 0u * terrain.ChunkSize + i] = QuantizeHeightU16(readGlobalH(static_cast<int64_t>(baseX) - 1, gz), effMin, heightSpan);
                    haloU16[haloBase + 1u * terrain.ChunkSize + i] = QuantizeHeightU16(readGlobalH(endX + 1, gz), effMin, heightSpan);
                    haloU16[haloBase + 2u * terrain.ChunkSize + i] = QuantizeHeightU16(readGlobalH(gx, static_cast<int64_t>(baseZ) - 1), effMin, heightSpan);
                    haloU16[haloBase + 3u * terrain.ChunkSize + i] = QuantizeHeightU16(readGlobalH(gx, endZ + 1), effMin, heightSpan);
                }

                bool hComp = false;
                CompressOrStoreChunk(chunkU16.data(), chunkU16.size() * sizeof(uint16_t), scratch, hComp);
                dir.HeightOffset = static_cast<uint32_t>(chkhBytes.size());
                dir.HeightStoredSize = static_cast<uint32_t>(scratch.size());
                dir.HeightUncompressedSize = static_cast<uint32_t>(chunkU16.size() * sizeof(uint16_t));
                dir.HeightCompressed = hComp ? 1u : 0u;
                chkhBytes.insert(chkhBytes.end(), scratch.begin(), scratch.end());

                const uint32_t qSide = terrain.ChunkSize - 1u;
                const uint32_t bitBytes = (qSide * qSide + 7u) / 8u;
                holeBits.assign(bitBytes, 0u);
                bool anyHole = false;
                for (uint32_t lqz = 0u; lqz < qSide; ++lqz) {
                    const uint32_t gqz = baseZ + lqz;
                    if (gqz + 1u >= terrain.Depth) continue;
                    for (uint32_t lqx = 0u; lqx < qSide; ++lqx) {
                        const uint32_t gqx = baseX + lqx;
                        if (gqx + 1u >= terrain.Width) continue;
                        const size_t globalQuad = static_cast<size_t>(gqz) * (terrain.Width - 1u) + gqx;
                        if (globalQuad < terrain.HoleQuads.size() && terrain.HoleQuads[globalQuad] != 0u) {
                            const uint32_t localBit = lqz * qSide + lqx;
                            holeBits[localBit >> 3u] |= static_cast<uint8_t>(1u << (localBit & 7u));
                            anyHole = true;
                        }
                    }
                }
                dir.HasHoles = anyHole ? 1u : 0u;
                dir.HoleOffset = static_cast<uint32_t>(holeBytes.size());
                dir.HoleByteSize = bitBytes;
                holeBytes.insert(holeBytes.end(), holeBits.begin(), holeBits.end());

                const auto* chunkPtr = (chunkIdx < terrain.Chunks.size()) ? &terrain.Chunks[chunkIdx] : nullptr;
                const uint8_t* srcSplat0 = (chunkPtr && chunkPtr->Splat0RGBA.size() == splatBytes)
                    ? chunkPtr->Splat0RGBA.data() : nullptr;
                if (!srcSplat0) {
                    splatDefault.assign(splatBytes, 0u);
                    for (size_t p = 0u; p < splatBytes; p += 4u) splatDefault[p] = 255u;
                    srcSplat0 = splatDefault.data();
                }
                bool s0Comp = false;
                CompressOrStoreChunk(srcSplat0, splatBytes, scratch, s0Comp);
                dir.Splat0Offset = static_cast<uint32_t>(splaBytes.size());
                dir.Splat0StoredSize = static_cast<uint32_t>(scratch.size());
                dir.Splat0UncompressedSize = static_cast<uint32_t>(splatBytes);
                dir.Splat0Compressed = s0Comp ? 1u : 0u;
                splaBytes.insert(splaBytes.end(), scratch.begin(), scratch.end());

                const uint8_t* srcSplat1 = (chunkPtr && chunkPtr->Splat1RGBA.size() == splatBytes)
                    ? chunkPtr->Splat1RGBA.data() : nullptr;
                if (!srcSplat1) {
                    splatDefault.assign(splatBytes, 0u);
                    srcSplat1 = splatDefault.data();
                }
                bool s1Comp = false;
                CompressOrStoreChunk(srcSplat1, splatBytes, scratch, s1Comp);
                dir.Splat1Offset = static_cast<uint32_t>(splaBytes.size());
                dir.Splat1StoredSize = static_cast<uint32_t>(scratch.size());
                dir.Splat1UncompressedSize = static_cast<uint32_t>(splatBytes);
                dir.Splat1Compressed = s1Comp ? 1u : 0u;
                splaBytes.insert(splaBytes.end(), scratch.begin(), scratch.end());
            }
        }

        std::vector<uint8_t> metaBytes;
        TerrMetaHeaderPOD meta{};
        meta.Width = terrain.Width;
        meta.Depth = terrain.Depth;
        meta.ChunkSize = terrain.ChunkSize;
        meta.ChunksX = cxCount;
        meta.ChunksZ = czCount;
        meta.LayerCount = static_cast<uint32_t>(terrain.Layers.size());
        meta.SplatResolutionPerChunk = splatRes;
        meta.Spacing = terrain.Spacing;
        meta.Elevation = terrain.Elevation;
        meta.MinHeight = effMin;
        meta.MaxHeight = effMax;
        meta.Friction = terrain.Friction;
        meta.Restitution = terrain.Restitution;
        AppendPod(metaBytes, &meta, sizeof(meta));
        AppendStr(metaBytes, terrain.SurfaceTag.empty() ? "Terrain" : terrain.SurfaceTag);
        AppendStr(metaBytes, terrain.MaterialPath);
        AppendPod(metaBytes, chunkDir.data(), chunkDir.size() * sizeof(ChunkDirectoryEntryPOD));
        for (const auto& l : terrain.Layers) {
            AppendStr(metaBytes, l.Name);
            AppendStr(metaBytes, l.AlbedoPath);
            AppendStr(metaBytes, l.NormalPath);
            AppendStr(metaBytes, l.ORMPath);
            AppendStr(metaBytes, l.SurfaceTag.empty() ? "Terrain" : l.SurfaceTag);
            AppendPod(metaBytes, &l.TilingScale, sizeof(l.TilingScale));
            AppendPod(metaBytes, &l.RoughnessScale, sizeof(l.RoughnessScale));
            AppendPod(metaBytes, &l.MetallicScale, sizeof(l.MetallicScale));
            AppendPod(metaBytes, l.GroundAlbedoRGB.data(), sizeof(float) * 3u);
            AppendPod(metaBytes, &l.SlopeMinDeg, sizeof(l.SlopeMinDeg));
            AppendPod(metaBytes, &l.SlopeMaxDeg, sizeof(l.SlopeMaxDeg));
            AppendPod(metaBytes, &l.HeightMin, sizeof(l.HeightMin));
            AppendPod(metaBytes, &l.HeightMax, sizeof(l.HeightMax));
        }

        std::vector<SectionedBinaryWriter::SectionInput> sections;
        auto pushSec = [&](const char fcc[4], uint32_t ver, uint32_t flags, std::vector<uint8_t> data) {
            SectionedBinaryWriter::SectionInput s{};
            std::memcpy(s.FourCC, fcc, 4u);
            s.SchemaVersion = ver;
            s.Flags = flags;
            s.Data = std::move(data);
            sections.push_back(std::move(s));
        };

        pushSec("META", 1u, KTDC_SECTION_MANDATORY, std::move(metaBytes));
        pushSec("CHKH", 1u, KTDC_SECTION_MANDATORY, std::move(chkhBytes));
        pushSec("HOLE", 1u, KTDC_SECTION_MANDATORY, std::move(holeBytes));
        pushSec("SPLA", 1u, KTDC_SECTION_MANDATORY, std::move(splaBytes));

        if (!haloU16.empty()) {
            std::vector<uint8_t> haloRaw(haloU16.size() * sizeof(uint16_t));
            std::memcpy(haloRaw.data(), haloU16.data(), haloRaw.size());
            pushSec("HALO", 1u, KTDC_SECTION_OPTIONAL_FALLBACK, std::move(haloRaw));
        }

        if (!terrain.Heights.empty()) {
            const uint32_t pageTileSize = 128u;
            const uint32_t pTilesX = (terrain.Width + pageTileSize - 1u) / pageTileSize;
            const uint32_t pTilesZ = (terrain.Depth + pageTileSize - 1u) / pageTileSize;
            const uint32_t pageCount = pTilesX * pTilesZ;
            TerrHpgsHeaderPOD hpgsHdr{};
            hpgsHdr.TileSize = pageTileSize;
            hpgsHdr.TilesX = pTilesX;
            hpgsHdr.TilesZ = pTilesZ;
            hpgsHdr.PageCount = pageCount;
            hpgsHdr.Width = terrain.Width;
            hpgsHdr.Depth = terrain.Depth;
            hpgsHdr.MinHeight = effMin;
            hpgsHdr.MaxHeight = effMax;

            std::vector<TerrHpgsPageEntryPOD> pageDir(pageCount);
            std::vector<uint8_t> pageDataBlob;
            std::vector<uint16_t> pageU16;
            for (uint32_t tz = 0u; tz < pTilesZ; ++tz) {
                for (uint32_t tx = 0u; tx < pTilesX; ++tx) {
                    const uint32_t pi = tz * pTilesX + tx;
                    const uint32_t px0 = tx * pageTileSize;
                    const uint32_t pz0 = tz * pageTileSize;
                    const uint32_t pw = std::min(pageTileSize, terrain.Width - px0);
                    const uint32_t ph = std::min(pageTileSize, terrain.Depth - pz0);
                    pageU16.resize(static_cast<size_t>(pw) * ph);
                    float pMinY = 1e20f;
                    float pMaxY = -1e20f;
                    for (uint32_t lz = 0u; lz < ph; ++lz) {
                        const size_t srcRow = static_cast<size_t>(pz0 + lz) * terrain.Width + px0;
                        const size_t dstRow = static_cast<size_t>(lz) * pw;
                        for (uint32_t lx = 0u; lx < pw; ++lx) {
                            const float h = terrain.Heights[srcRow + lx];
                            pMinY = std::min(pMinY, h);
                            pMaxY = std::max(pMaxY, h);
                            pageU16[dstRow + lx] = QuantizeHeightU16(h, effMin, heightSpan);
                        }
                    }
                    bool pComp = false;
                    CompressOrStoreChunk(pageU16.data(), pageU16.size() * sizeof(uint16_t), scratch, pComp);
                    auto& pe = pageDir[pi];
                    pe.DataOffset = static_cast<uint32_t>(pageDataBlob.size());
                    pe.StoredSize = static_cast<uint32_t>(scratch.size());
                    pe.UncompressedSize = static_cast<uint32_t>(pageU16.size() * sizeof(uint16_t));
                    pe.PixelWidth = static_cast<uint16_t>(pw);
                    pe.PixelHeight = static_cast<uint16_t>(ph);
                    pe.Compressed = pComp ? 1u : 0u;
                    pe.MinY = pMinY;
                    pe.MaxY = pMaxY;
                    pageDataBlob.insert(pageDataBlob.end(), scratch.begin(), scratch.end());
                }
            }

            std::vector<uint8_t> hpgsPayload;
            hpgsPayload.reserve(sizeof(hpgsHdr) + pageDir.size() * sizeof(TerrHpgsPageEntryPOD) + pageDataBlob.size());
            AppendPod(hpgsPayload, &hpgsHdr, sizeof(hpgsHdr));
            AppendPod(hpgsPayload, pageDir.data(), pageDir.size() * sizeof(TerrHpgsPageEntryPOD));
            if (!pageDataBlob.empty()) {
                AppendPod(hpgsPayload, pageDataBlob.data(), pageDataBlob.size());
            }
            pushSec("HPGS", 3u, 0u, std::move(hpgsPayload));
        }

        if (includeClipmap || clipmapEnabled) {
            TerrClipHeaderPOD clipHdr{};
            clipHdr.RenderMode = clipmapEnabled ? 1u : 0u;
            clipHdr.ClipmapEnabled = clipmapEnabled ? 1u : 0u;
            clipHdr.HeightFormat = 0u; // R16_UNORM
            clipHdr.BaseCellMeters = std::max(0.0625f, terrain.Spacing);
            std::vector<uint8_t> clipPayload(sizeof(clipHdr));
            std::memcpy(clipPayload.data(), &clipHdr, sizeof(clipHdr));
            pushSec("CLIP", 3u, 0u, std::move(clipPayload));
        }

        {
            std::vector<uint8_t> m51Payload;
            const uint32_t lc = static_cast<uint32_t>(terrain.Layers.size());
            AppendPod(m51Payload, &lc, sizeof(lc));
            for (const auto& l : terrain.Layers) {
                AppendStr(m51Payload, l.MaterialPath);
                AppendStr(m51Payload, l.HeightPath);
                AppendStr(m51Payload, l.DetailNormalPath);
                const uint8_t syncByte = l.SyncFromMaterialAsset ? 1u : 0u;
                AppendPod(m51Payload, &syncByte, sizeof(syncByte));
                AppendPod(m51Payload, &l.NormalStrength, sizeof(l.NormalStrength));
                AppendPod(m51Payload, &l.HeightScale, sizeof(l.HeightScale));
                AppendPod(m51Payload, &l.DisplacementMagnitude, sizeof(l.DisplacementMagnitude));
                AppendPod(m51Payload, &l.DisplacementCenter, sizeof(l.DisplacementCenter));
                AppendPod(m51Payload, &l.ReliefMode, sizeof(l.ReliefMode));
            }
            pushSec("M51L", 1u, KTDC_SECTION_OPTIONAL_FALLBACK, std::move(m51Payload));
        }

        return SectionedBinaryWriter::Serialize("TERR", SHA256Digest{}, sections, outBytes, 0u, outError);
    }

    TerrainImportResult TerrainImporter::Import(const TerrainImportRequest& rawRequest) {
        TerrainImportResult result{};
        result.DryRun = rawRequest.DryRun;

        std::error_code ec;
        const std::filesystem::path callerCwd = std::filesystem::current_path(ec);
        TerrainImportRequest request = rawRequest;
        request.ProjectPath = AbsolutizeFromCallerCwd(request.ProjectPath, callerCwd);
        request.SourcePath = AbsolutizeFromCallerCwd(request.SourcePath, callerCwd);
        request.SplatBank0Path = AbsolutizeFromCallerCwd(request.SplatBank0Path, callerCwd);
        request.SplatBank1Path = AbsolutizeFromCallerCwd(request.SplatBank1Path, callerCwd);
        request.EnginePluginRoot = AbsolutizeFromCallerCwd(request.EnginePluginRoot, callerCwd);

        ResolvedProjectContext projCtx{};
        if (!ResolveProjectContext(request.ProjectPath, projCtx, result.ErrorMessage)) {
            return result;
        }
        result.ProjectPath = projCtx.ProjectPath;
        result.AssetDirectory = projCtx.AssetDirectory;

        if (!request.ScenePath.empty() && !request.ScenePath.is_absolute()) {
            const std::filesystem::path cwdScene = (callerCwd / request.ScenePath).lexically_normal();
            if (IsInsideDirectory(projCtx.AssetDirectory, cwdScene) &&
                (std::filesystem::exists(cwdScene, ec) || request.CreateSceneIfMissing)) {
                request.ScenePath = cwdScene;
            }
        }

        if (request.SourcePath.empty() || !std::filesystem::is_regular_file(request.SourcePath, ec)) {
            result.ErrorMessage = "Terrain heightmap source file does not exist: " + PathToUtf8(request.SourcePath);
            return result;
        }
        result.SourcePath = std::filesystem::weakly_canonical(request.SourcePath, ec);
        if (ec || result.SourcePath.empty()) result.SourcePath = request.SourcePath;

        if (request.ChunkSize != 33u && request.ChunkSize != 65u) {
            result.ErrorMessage = "Unsupported --chunk-size (expected 33 or 65)";
            return result;
        }
        if (request.SplatResolution < 8u || request.SplatResolution > 256u) {
            result.ErrorMessage = "Unsupported --splat-res (expected 8..256)";
            return result;
        }
        if (!std::isfinite(request.Spacing) || request.Spacing < 0.01f || request.Spacing > 10000.0f) {
            result.ErrorMessage = "Unsupported --spacing (expected 0.01..10000)";
            return result;
        }
        if (!std::isfinite(request.Elevation) || !std::isfinite(request.MinHeight) || !std::isfinite(request.MaxHeight) ||
            request.MaxHeight <= request.MinHeight) {
            result.ErrorMessage = "Invalid elevation or height range (--max-height must be > --min-height)";
            return result;
        }

        const std::string ext = NormalizedExt(result.SourcePath);
        const bool isPng = (ext == ".png");
        const bool isRaw = (ext == ".r16" || ext == ".raw");
        if (!isPng && !isRaw) {
            result.ErrorMessage = "Unsupported heightmap extension '" + ext + "' (expected .png, .r16, or .raw)";
            return result;
        }

        const std::vector<uint8_t> srcBytes = FileSystem::ReadBinaryFile(result.SourcePath);
        if (srcBytes.empty()) {
            result.ErrorMessage = "Failed reading heightmap source file: " + PathToUtf8(result.SourcePath);
            return result;
        }

        uint32_t width = 0u;
        uint32_t depth = 0u;
        DecodedImage16 decodedPng{};
        if (isPng) {
            if (request.DryRun) {
                ImageInfo info{};
                if (!ProbeImageInfo(srcBytes, info, &result.ErrorMessage)) {
                    if (result.ErrorMessage.empty()) result.ErrorMessage = "Failed probing PNG heightmap header";
                    return result;
                }
                width = info.Width;
                depth = info.Height;
            } else {
                if (!DecodeImage16(srcBytes, 1u, decodedPng, &result.ErrorMessage)) {
                    if (result.ErrorMessage.empty()) result.ErrorMessage = "Failed decoding 16-bit PNG heightmap";
                    return result;
                }
                width = decodedPng.Width;
                depth = decodedPng.Height;
            }
        } else {
            if (request.RawWidth < 2u || request.RawDepth < 2u || request.RawWidth > 8192u || request.RawDepth > 8192u) {
                result.ErrorMessage = "RAW16 import requires --raw-width and --raw-depth in [2, 8192]";
                return result;
            }
            const size_t expectedBytes = static_cast<size_t>(request.RawWidth) * request.RawDepth * 2u;
            if (srcBytes.size() < expectedBytes) {
                result.ErrorMessage = "RAW16 heightmap is smaller than expected width*depth*2 bytes";
                return result;
            }
            width = request.RawWidth;
            depth = request.RawDepth;
        }

        if (width < 2u || depth < 2u || width > 8192u || depth > 8192u) {
            result.ErrorMessage = "Terrain dimensions must be within [2, 8192]";
            return result;
        }

        result.ResolvedName = SanitizeIdentifier(
            request.AssetName.empty() ? PathToUtf8(result.SourcePath.stem()) : request.AssetName);
        std::filesystem::path outRel = request.OutputRelativePath.empty()
            ? (std::filesystem::path("terrain") / (result.ResolvedName + ".kiteterrain"))
            : NormalizeExtension(request.OutputRelativePath, ".kiteterrain");
        result.DestinationPath = ResolveRelativeInsideRoot(projCtx.AssetDirectory, outRel, result.ErrorMessage);
        if (!result.ErrorMessage.empty()) return result;

        std::optional<ScopedAssetDirectoryGuard> assetDirGuard;
        assetDirGuard.emplace(projCtx.AssetDirectory, projCtx.ProjectRoot);

        FileSystem::MakeAssetReference(result.DestinationPath, result.DestinationVfs);

        if (!request.ScenePath.empty()) {
            result.ScenePath = ResolveSceneTargetPath(
                request.ScenePath, projCtx.AssetDirectory, request.CreateSceneIfMissing, result.ErrorMessage);
            if (!result.ErrorMessage.empty()) return result;
        }

        const uint32_t step = request.ChunkSize - 1u;
        const uint32_t cxCount = (width - 2u) / step + 1u;
        const uint32_t czCount = (depth - 2u) / step + 1u;

        result.Width = width;
        result.Depth = depth;
        result.ChunkSize = request.ChunkSize;
        result.ChunksX = cxCount;
        result.ChunksZ = czCount;
        result.SplatResolution = request.SplatResolution;
        result.Spacing = request.Spacing;
        result.MinHeight = request.MinHeight;
        result.MaxHeight = request.MaxHeight;
        result.EnableClipmap = request.EnableClipmap;
        result.EnableStreaming = request.EnableStreaming;
        result.SpawnedEntityTag = request.EntityTag.empty() ? std::string("Terrain") : request.EntityTag;

        if (!request.SplatBank0Path.empty() && !std::filesystem::is_regular_file(request.SplatBank0Path, ec)) {
            result.ErrorMessage = "Splat bank 0 file does not exist: " + PathToUtf8(request.SplatBank0Path);
            return result;
        }
        if (!request.SplatBank1Path.empty() && !std::filesystem::is_regular_file(request.SplatBank1Path, ec)) {
            result.ErrorMessage = "Splat bank 1 file does not exist: " + PathToUtf8(request.SplatBank1Path);
            return result;
        }

        if (request.DryRun) {
            result.Success = true;
            return result;
        }

        const auto builtLayers = BuildTerrainLayers(request);

        const bool skipTerrainWrite = request.SkipExisting && std::filesystem::exists(result.DestinationPath, ec);
        if (!skipTerrainWrite) {
            ParsedTerrainKtdc ktdc{};
            ktdc.Width = width;
            ktdc.Depth = depth;
            ktdc.ChunkSize = request.ChunkSize;
            ktdc.ChunksX = cxCount;
            ktdc.ChunksZ = czCount;
            ktdc.SplatResolutionPerChunk = request.SplatResolution;
            ktdc.Spacing = request.Spacing;
            ktdc.Elevation = request.Elevation;
            ktdc.MinHeight = request.MinHeight;
            ktdc.MaxHeight = request.MaxHeight;
            ktdc.Friction = 0.85f;
            ktdc.Restitution = 0.05f;
            ktdc.SurfaceTag = "Terrain";
            ktdc.Layers = builtLayers;

            const size_t vertCount = static_cast<size_t>(width) * depth;
            ktdc.Heights.resize(vertCount);
            const float span = request.MaxHeight - request.MinHeight;

            if (isPng) {
                if (decodedPng.Pixels.size() < vertCount * decodedPng.Channels) {
                    result.ErrorMessage = "Decoded PNG16 pixel buffer is smaller than expected";
                    return result;
                }
                for (size_t i = 0u; i < vertCount; ++i) {
                    const uint16_t s = decodedPng.Pixels[i * decodedPng.Channels];
                    ktdc.Heights[i] = request.MinHeight + (static_cast<float>(s) / 65535.0f) * span;
                }
            } else {
                for (size_t i = 0u; i < vertCount; ++i) {
                    const uint8_t b0 = srcBytes[i * 2u + 0u];
                    const uint8_t b1 = srcBytes[i * 2u + 1u];
                    const uint16_t s = request.RawBigEndian
                        ? static_cast<uint16_t>((static_cast<uint16_t>(b0) << 8u) | b1)
                        : static_cast<uint16_t>(static_cast<uint16_t>(b0) | (static_cast<uint16_t>(b1) << 8u));
                    ktdc.Heights[i] = request.MinHeight + (static_cast<float>(s) / 65535.0f) * span;
                }
            }

            ktdc.Chunks.resize(static_cast<size_t>(cxCount) * czCount);
            if (request.AutoSplat) {
                ComputeAutoSplatFromHeightAndSlope(
                    ktdc,
                    request.SplatBank0Path.empty(),
                    request.SplatBank1Path.empty() && ktdc.Layers.size() > 4u);
            }
            if (!ApplyRawSplatBank(request.SplatBank0Path, request.SplatWidth, request.SplatHeight, false, ktdc, result.ErrorMessage) ||
                !ApplyRawSplatBank(request.SplatBank1Path, request.SplatWidth, request.SplatHeight, true, ktdc, result.ErrorMessage)) {
                return result;
            }

            std::vector<uint8_t> ktdcBytes;
            if (!TerrainCooker::SerializeTerrainKtdc(ktdc, true, request.EnableClipmap, ktdcBytes, &result.ErrorMessage) ||
                ktdcBytes.empty()) {
                if (result.ErrorMessage.empty()) result.ErrorMessage = "Failed serializing KTDC TERR binary";
                return result;
            }
            std::filesystem::create_directories(result.DestinationPath.parent_path(), ec);
            if (!FileSystem::WriteBinaryFileAtomically(
                    result.DestinationPath, ktdcBytes.data(), ktdcBytes.size(), &result.ErrorMessage)) {
                if (result.ErrorMessage.empty()) {
                    result.ErrorMessage = "Failed writing KTDC terrain file: " + PathToUtf8(result.DestinationPath);
                }
                return result;
            }
        }

        if (!result.ScenePath.empty()) {
            SceneData sceneData;
            sceneData.SetPassiveOnlyDocument(true);

            std::string sceneName = PathToUtf8(result.ScenePath.stem());
            if (std::filesystem::exists(result.ScenePath, ec)) {
                const std::string rawSceneText = StripCarriageReturns(FileSystem::ReadTextFile(result.ScenePath));
                if (rawSceneText.empty() || !SceneDataDocument::Deserialize(rawSceneText, sceneData)) {
                    result.ErrorMessage = "SceneDataDocument::Deserialize failed on: " + PathToUtf8(result.ScenePath);
                    return result;
                }
                sceneName = ExtractSceneHeaderName(rawSceneText, sceneName);
            } else if (!request.CreateSceneIfMissing) {
                result.ErrorMessage = "Target scene does not exist: " + PathToUtf8(result.ScenePath);
                return result;
            }

            if (request.ReplaceExistingEntity) {
                std::vector<Entity> toDestroy;
                auto tagView = sceneData.GetRegistry().view<TagComponent>();
                for (const auto id : tagView) {
                    Entity candidate{ id, &sceneData };
                    if (candidate.GetComponent<TagComponent>().Tag != result.SpawnedEntityTag) continue;
                    const bool isRoot = !candidate.HasComponent<HierarchyComponent>() ||
                                        candidate.GetComponent<HierarchyComponent>().Parent == entt::null;
                    if (isRoot) toDestroy.push_back(candidate);
                }
                for (Entity ent : toDestroy) {
                    sceneData.DestroyEntity(ent);
                }
            }

            if (request.AddSkyRig) {
                AddDefaultSkyAndSunIfMissing(sceneData);
            }

            if (request.AddOcean) {
                constexpr std::string_view kWaterOceanSection = "KitePlugin_6b6974652e77617465722f4f6365616e";
                if (request.ReplaceExistingEntity) {
                    std::vector<Entity> oldOceans;
                    for (const auto id : sceneData.GetRegistry().view<TagComponent>()) {
                        Entity candidate{ id, &sceneData };
                        if (candidate.GetComponent<TagComponent>().Tag == "Ocean") {
                            oldOceans.push_back(candidate);
                        }
                    }
                    for (Entity ent : oldOceans) sceneData.DestroyEntity(ent);
                }
                if (!SceneHasSection(sceneData, kWaterOceanSection)) {
                    std::ostringstream wout;
                    wout.imbue(std::locale::classic());
                    wout << "water-native-v1 ocean "
                         << std::setprecision(17) << request.OceanSeaLevelY
                         << " 0.06 24 0.25 0.30 0.6 35 6 32768 0.25 10 1 1 1 1 1 \"\" "
                         << "4.8 1.8 1.5 0.14 0.27 0.25 0.55 0.22 1.333 0.12 0.40 0.06 0.10 0.72 0.25 0.18";
                    Entity oceanEnt = sceneData.CreateEntity("Ocean");
                    oceanEnt.GetComponent<TransformComponent>() = TransformComponent(
                        glm::vec3(0.0f, static_cast<float>(request.OceanSeaLevelY), 0.0f),
                        glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
                        glm::vec3(1.0f));
                    sceneData.StorePassiveSection(oceanEnt, std::string(kWaterOceanSection), {
                        "      Schema: 1",
                        "      Required: false",
                        "      EntityReferences: false",
                        "      Payload: " + TerrainCooker::HexEncode(wout.str())
                    });
                }
            }

            ParsedPassiveTerrainV2 passiveDesc{};
            passiveDesc.Width = width;
            passiveDesc.Depth = depth;
            passiveDesc.ChunkSize = request.ChunkSize;
            passiveDesc.SplatResolutionPerChunk = request.SplatResolution;
            passiveDesc.Spacing = request.Spacing;
            passiveDesc.Elevation = request.Elevation;
            passiveDesc.MinHeight = request.MinHeight;
            passiveDesc.MaxHeight = request.MaxHeight;
            passiveDesc.DataPath = result.DestinationVfs;
            passiveDesc.Layers = builtLayers;
            passiveDesc.EnableStreaming = request.EnableStreaming;
            passiveDesc.HasClipmapConfig = true;
            passiveDesc.ClipmapEnabled = request.EnableClipmap;
            passiveDesc.ClipmapBaseCellMeters = std::max(0.0625f, request.Spacing);

            std::string payloadText, payloadHex;
            if (!TerrainCooker::BuildPassiveTerrainV2Payload(passiveDesc, payloadText, payloadHex)) {
                result.ErrorMessage = "Failed encoding terrain-native-v2 payload";
                return result;
            }

            Entity terrainEnt = sceneData.CreateEntity(result.SpawnedEntityTag);
            terrainEnt.GetComponent<TransformComponent>() = TransformComponent(
                request.Position, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f));
            sceneData.StorePassiveSection(terrainEnt, std::string(kTerrainPluginPassiveSection), {
                "      Schema: 2",
                "      Required: true",
                "      EntityReferences: false",
                "      Payload: " + payloadHex
            });
            sceneData.UpdateWorldTransforms();
            result.SpawnedEntityUUID = static_cast<uint64_t>(terrainEnt.GetUUID());

            const std::string outSceneText = ReplaceSceneHeaderName(SceneDataDocument::Serialize(sceneData), sceneName);
            std::filesystem::create_directories(result.ScenePath.parent_path(), ec);
            if (!FileSystem::WriteIdentifiedTextFile(result.ScenePath, outSceneText, &result.ErrorMessage)) {
                if (result.ErrorMessage.empty()) {
                    result.ErrorMessage = "Failed writing updated scene: " + PathToUtf8(result.ScenePath);
                }
                return result;
            }
        }

        assetDirGuard.reset();

        if (request.RunLint) {
            result.LintReport = RunProjectLint(result.ProjectPath, request.EnginePluginRoot);
            result.LintExecuted = true;
            result.LintPassed = result.LintReport.Passed();
            result.LintErrorCount = result.LintReport.ErrorCount;
            result.LintWarningCount = result.LintReport.WarningCount;
        }

        result.Success = true;
        return result;
    }

    std::string TerrainImportResult::FormatText() const {
        std::ostringstream oss;
        if (!Success) {
            oss << "KiteCooker import-terrain FAIL: " << ErrorMessage << "\n";
            return oss.str();
        }
        oss << "KiteCooker import-terrain " << (DryRun ? "DRY-RUN PASS" : "PASS")
            << " [" << ResolvedName << "]\n"
            << "  Project:   " << PathToUtf8(ProjectPath) << "\n"
            << "  Source:    " << PathToUtf8(SourcePath) << "\n"
            << "  Output:    " << PathToUtf8(DestinationPath) << " (vfs=" << DestinationVfs << ")\n"
            << "  Grid:      " << Width << "x" << Depth << " (chunk=" << ChunkSize
            << ", chunks=" << ChunksX << "x" << ChunksZ << ", splatRes=" << SplatResolution << ")\n"
            << "  Scale:     spacing=" << Spacing << "m, height=[" << MinHeight << ", " << MaxHeight << "]m"
            << ", clipmap=" << (EnableClipmap ? "on" : "off")
            << ", streaming=" << (EnableStreaming ? "on" : "off") << "\n";
        if (!ScenePath.empty()) {
            oss << "  Scene:     " << PathToUtf8(ScenePath) << " (tag=" << SpawnedEntityTag
                << ", uuid=" << SpawnedEntityUUID << ")\n";
        }
        if (LintExecuted) {
            oss << "  Lint:      " << (LintPassed ? "PASS" : "FAIL")
                << " (" << LintErrorCount << " errors, " << LintWarningCount << " warnings)\n";
        }
        return oss.str();
    }

    std::string TerrainImportResult::FormatJsonV1() const {
        std::ostringstream out;
        out << "{\"schemaVersion\":1"
            << ",\"importer\":\"terrain\""
            << ",\"status\":\"" << (Success ? "pass" : "fail") << "\""
            << ",\"dryRun\":" << (DryRun ? "true" : "false")
            << ",\"error\":\"" << EscapeJsonString(ErrorMessage) << "\""
            << ",\"projectPath\":\"" << EscapeJsonString(PathToUtf8(ProjectPath)) << "\""
            << ",\"assetDirectory\":\"" << EscapeJsonString(PathToUtf8(AssetDirectory)) << "\""
            << ",\"resolvedName\":\"" << EscapeJsonString(ResolvedName) << "\""
            << ",\"source\":\"" << EscapeJsonString(PathToUtf8(SourcePath)) << "\""
            << ",\"destination\":\"" << EscapeJsonString(PathToUtf8(DestinationPath)) << "\""
            << ",\"destinationVfs\":\"" << EscapeJsonString(DestinationVfs) << "\""
            << ",\"scenePath\":\"" << EscapeJsonString(PathToUtf8(ScenePath)) << "\""
            << ",\"width\":" << Width
            << ",\"depth\":" << Depth
            << ",\"chunkSize\":" << ChunkSize
            << ",\"chunksX\":" << ChunksX
            << ",\"chunksZ\":" << ChunksZ
            << ",\"splatResolution\":" << SplatResolution
            << ",\"spacing\":" << Spacing
            << ",\"minHeight\":" << MinHeight
            << ",\"maxHeight\":" << MaxHeight
            << ",\"enableClipmap\":" << (EnableClipmap ? "true" : "false")
            << ",\"enableStreaming\":" << (EnableStreaming ? "true" : "false")
            << ",\"spawnedEntityUUID\":" << SpawnedEntityUUID
            << ",\"spawnedEntityTag\":\"" << EscapeJsonString(SpawnedEntityTag) << "\""
            << ",\"lintExecuted\":" << (LintExecuted ? "true" : "false")
            << ",\"lintPassed\":" << (LintPassed ? "true" : "false")
            << ",\"lintErrorCount\":" << LintErrorCount
            << ",\"lintWarningCount\":" << LintWarningCount
            << "}";
        return out.str();
    }

} // namespace Kite
