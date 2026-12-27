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

#include <Kite/VFXVolumeSequence.hpp>
#include <Kite/FileSystem.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Kite {
namespace {

    uint16_t FloatToHalf(float value) {
        uint32_t f = 0u;
        std::memcpy(&f, &value, sizeof(float));
        const uint32_t sign = (f >> 16u) & 0x8000u;
        int32_t exp = static_cast<int32_t>((f >> 23u) & 0xFFu) - 127 + 15;
        uint32_t mant = f & 0x7FFFFFu;
        if (exp <= 0) {
            if (exp < -10) return static_cast<uint16_t>(sign);
            mant = (mant | 0x800000u) >> (1 - exp);
            return static_cast<uint16_t>(sign | (mant >> 13u));
        }
        if (exp >= 31) {
            return static_cast<uint16_t>(sign | 0x7BFFu);
        }
        return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exp) << 10u) | (mant >> 13u));
    }

    float HalfToFloat(uint16_t h) {
        const uint32_t s = (h & 0x8000u) << 16u;
        uint32_t e = (h >> 10u) & 0x1Fu;
        uint32_t m = h & 0x3FFu;
        uint32_t out = 0u;
        if (e == 0u) {
            if (m != 0u) {
                e = 127u - 14u;
                while ((m & 0x400u) == 0u) { m <<= 1u; --e; }
                m &= 0x3FFu;
                out = s | (e << 23u) | (m << 13u);
            } else {
                out = s;
            }
        } else if (e == 31u) {
            out = s | 0x7F800000u | (m << 13u);
        } else {
            out = s | ((e + (127u - 15u)) << 23u) | (m << 13u);
        }
        float f = 0.0f;
        std::memcpy(&f, &out, sizeof(float));
        return f;
    }

    float Hash31(int x, int y, int z) {
        uint32_t h = static_cast<uint32_t>(x) * 374761393u +
                     static_cast<uint32_t>(y) * 668265263u +
                     static_cast<uint32_t>(z) * 2147483647u;
        h = (h ^ (h >> 13u)) * 1274126177u;
        return static_cast<float>((h ^ (h >> 16u)) & 0xFFFFu) / 65535.0f;
    }

    float SmoothNoise3(const glm::vec3& p) {
        const glm::ivec3 i = glm::ivec3(glm::floor(p));
        const glm::vec3 f = glm::fract(p);
        const glm::vec3 u = f * f * (3.0f - 2.0f * f);
        auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
        const float n000 = Hash31(i.x, i.y, i.z);
        const float n100 = Hash31(i.x + 1, i.y, i.z);
        const float n010 = Hash31(i.x, i.y + 1, i.z);
        const float n110 = Hash31(i.x + 1, i.y + 1, i.z);
        const float n001 = Hash31(i.x, i.y, i.z + 1);
        const float n101 = Hash31(i.x + 1, i.y, i.z + 1);
        const float n011 = Hash31(i.x, i.y + 1, i.z + 1);
        const float n111 = Hash31(i.x + 1, i.y + 1, i.z + 1);
        const float nx00 = lerp(n000, n100, u.x);
        const float nx10 = lerp(n010, n110, u.x);
        const float nx01 = lerp(n001, n101, u.x);
        const float nx11 = lerp(n011, n111, u.x);
        const float nxy0 = lerp(nx00, nx10, u.y);
        const float nxy1 = lerp(nx01, nx11, u.y);
        return lerp(nxy0, nxy1, u.z);
    }

    void AppendBytes(std::vector<uint8_t>& dst, const void* src, size_t n) {
        const auto* b = static_cast<const uint8_t*>(src);
        dst.insert(dst.end(), b, b + n);
    }

} // namespace

VFXVolumeStats VFXVolumeSequence::ComputeStats(uint64_t fileBytes) const {
    VFXVolumeStats s{};
    s.GridDimX = GridDimX;
    s.GridDimY = GridDimY;
    s.GridDimZ = GridDimZ;
    s.BrickGridX = GetBrickGridX();
    s.BrickGridY = GetBrickGridY();
    s.BrickGridZ = GetBrickGridZ();
    s.FrameCount = static_cast<uint32_t>(Frames.size());
    s.TotalPossibleBricks = s.BrickGridX * s.BrickGridY * s.BrickGridZ * s.FrameCount;
    for (const auto& f : Frames) {
        s.TotalActiveBricks += static_cast<uint32_t>(f.ActiveBricks.size());
    }
    if (s.TotalPossibleBricks > 0u) {
        s.OccupancyRatio = static_cast<float>(s.TotalActiveBricks) / static_cast<float>(s.TotalPossibleBricks);
    }
    s.FileBytes = fileBytes;
    return s;
}

bool VFXVolumeSequence::IsBrickOccupied(uint32_t frameIdx, uint32_t bx, uint32_t by, uint32_t bz) const {
    if (frameIdx >= Frames.size()) return false;
    const uint32_t bgx = GetBrickGridX();
    const uint32_t bgy = GetBrickGridY();
    const uint32_t bgz = GetBrickGridZ();
    if (bx >= bgx || by >= bgy || bz >= bgz) return false;
    const uint32_t linearIdx = (bz * bgy + by) * bgx + bx;
    const uint32_t word = linearIdx >> 5u;
    const uint32_t bit = linearIdx & 31u;
    const auto& bits = Frames[frameIdx].OccupancyBits;
    if (word >= bits.size()) return false;
    return ((bits[word] >> bit) & 1u) != 0u;
}

void VFXVolumeSequence::BuildDenseFrameRG(uint32_t frameIdx, std::vector<float>& outRG) const {
    const size_t totalVoxels = static_cast<size_t>(GridDimX) * GridDimY * GridDimZ;
    outRG.assign(totalVoxels * 2u, 0.0f);
    if (frameIdx >= Frames.size() || totalVoxels == 0u) return;

    const auto& frame = Frames[frameIdx];
    for (const auto& brick : frame.ActiveBricks) {
        if (brick.Density.size() != kVFXVolumeBrickVoxels ||
            brick.Temperature.size() != kVFXVolumeBrickVoxels) {
            continue;
        }
        const uint32_t baseX = static_cast<uint32_t>(brick.BrickX) * kVFXVolumeBrickDim;
        const uint32_t baseY = static_cast<uint32_t>(brick.BrickY) * kVFXVolumeBrickDim;
        const uint32_t baseZ = static_cast<uint32_t>(brick.BrickZ) * kVFXVolumeBrickDim;
        for (uint32_t lz = 0; lz < kVFXVolumeBrickDim; ++lz) {
            const uint32_t z = baseZ + lz;
            if (z >= GridDimZ) break;
            for (uint32_t ly = 0; ly < kVFXVolumeBrickDim; ++ly) {
                const uint32_t y = baseY + ly;
                if (y >= GridDimY) break;
                for (uint32_t lx = 0; lx < kVFXVolumeBrickDim; ++lx) {
                    const uint32_t x = baseX + lx;
                    if (x >= GridDimX) break;
                    const size_t localIdx = (static_cast<size_t>(lz) * kVFXVolumeBrickDim + ly) * kVFXVolumeBrickDim + lx;
                    const size_t dstIdx = ((static_cast<size_t>(z) * GridDimY + y) * GridDimX + x) * 2u;
                    outRG[dstIdx + 0u] = brick.Density[localIdx];
                    outRG[dstIdx + 1u] = brick.Temperature[localIdx];
                }
            }
        }
    }
}

bool VFXVolumeSequence::SerializeToBytes(std::vector<uint8_t>& outBytes, std::string* outError) const {
    if (!IsValid()) {
        if (outError) *outError = "VolumeSequence is invalid or empty";
        return false;
    }
    const uint32_t bgx = GetBrickGridX();
    const uint32_t bgy = GetBrickGridY();
    const uint32_t bgz = GetBrickGridZ();
    const uint32_t bricksPerFrame = bgx * bgy * bgz;
    const uint32_t occWordsPerFrame = (bricksPerFrame + 31u) / 32u;
    const size_t voxelBytes = (Format == VFXVolumeFormat::FP16) ? 4u : 2u;

    VFXVolumeHeader hdr{};
    hdr.Version = 1u;
    hdr.Format = static_cast<uint32_t>(Format);
    hdr.GridDimX = static_cast<uint16_t>(std::min<uint32_t>(GridDimX, 65535u));
    hdr.GridDimY = static_cast<uint16_t>(std::min<uint32_t>(GridDimY, 65535u));
    hdr.GridDimZ = static_cast<uint16_t>(std::min<uint32_t>(GridDimZ, 65535u));
    hdr.BrickDim = static_cast<uint16_t>(kVFXVolumeBrickDim);
    hdr.FrameCount = static_cast<uint32_t>(Frames.size());
    hdr.BricksPerFrame = bricksPerFrame;
    hdr.BoundsMin[0] = BoundsMin.x; hdr.BoundsMin[1] = BoundsMin.y; hdr.BoundsMin[2] = BoundsMin.z;
    hdr.BoundsMax[0] = BoundsMax.x; hdr.BoundsMax[1] = BoundsMax.y; hdr.BoundsMax[2] = BoundsMax.z;
    hdr.FPS = FPS;

    uint32_t totalActive = 0u;
    for (const auto& f : Frames) totalActive += static_cast<uint32_t>(f.ActiveBricks.size());
    hdr.TotalActiveBricks = totalActive;

    std::vector<uint8_t> tableAndMeta;
    for (const auto& f : Frames) {
        std::vector<uint32_t> occ(occWordsPerFrame, 0u);
        for (const auto& b : f.ActiveBricks) {
            const uint32_t lin = (static_cast<uint32_t>(b.BrickZ) * bgy + b.BrickY) * bgx + b.BrickX;
            if (lin < bricksPerFrame) occ[lin >> 5u] |= (1u << (lin & 31u));
        }
        AppendBytes(tableAndMeta, occ.data(), occ.size() * sizeof(uint32_t));
        const uint32_t count = static_cast<uint32_t>(f.ActiveBricks.size());
        AppendBytes(tableAndMeta, &count, sizeof(uint32_t));
        for (const auto& b : f.ActiveBricks) {
            const uint16_t coords[4]{b.BrickX, b.BrickY, b.BrickZ, 0u};
            AppendBytes(tableAndMeta, coords, sizeof(coords));
        }
    }

    hdr.PayloadOffset = static_cast<uint32_t>(sizeof(VFXVolumeHeader) + tableAndMeta.size());
    hdr.PayloadBytes = static_cast<uint32_t>(static_cast<uint64_t>(totalActive) * kVFXVolumeBrickVoxels * voxelBytes);

    outBytes.clear();
    outBytes.reserve(hdr.PayloadOffset + hdr.PayloadBytes);
    AppendBytes(outBytes, &hdr, sizeof(hdr));
    AppendBytes(outBytes, tableAndMeta.data(), tableAndMeta.size());

    for (const auto& f : Frames) {
        for (const auto& b : f.ActiveBricks) {
            if (Format == VFXVolumeFormat::FP16) {
                std::vector<uint16_t> packed(kVFXVolumeBrickVoxels * 2u, 0u);
                for (uint32_t i = 0; i < kVFXVolumeBrickVoxels; ++i) {
                    const float d = (i < b.Density.size()) ? b.Density[i] : 0.0f;
                    const float t = (i < b.Temperature.size()) ? b.Temperature[i] : 0.0f;
                    packed[i * 2u + 0u] = FloatToHalf(std::clamp(d, 0.0f, 64.0f));
                    packed[i * 2u + 1u] = FloatToHalf(std::clamp(t, 0.0f, 1.0f));
                }
                AppendBytes(outBytes, packed.data(), packed.size() * sizeof(uint16_t));
            } else {
                std::vector<uint8_t> packed(kVFXVolumeBrickVoxels * 2u, 0u);
                for (uint32_t i = 0; i < kVFXVolumeBrickVoxels; ++i) {
                    const float d = (i < b.Density.size()) ? b.Density[i] : 0.0f;
                    const float t = (i < b.Temperature.size()) ? b.Temperature[i] : 0.0f;
                    packed[i * 2u + 0u] = static_cast<uint8_t>(std::clamp(d, 0.0f, 1.0f) * 255.0f + 0.5f);
                    packed[i * 2u + 1u] = static_cast<uint8_t>(std::clamp(t, 0.0f, 1.0f) * 255.0f + 0.5f);
                }
                AppendBytes(outBytes, packed.data(), packed.size());
            }
        }
    }
    return true;
}

bool VFXVolumeSequence::DeserializeFromBytes(const uint8_t* data, size_t size, std::string* outError) {
    if (!data || size < sizeof(VFXVolumeHeader)) {
        if (outError) *outError = "Volume buffer smaller than KTDC VOLU header";
        return false;
    }
    VFXVolumeHeader hdr{};
    std::memcpy(&hdr, data, sizeof(hdr));
    if (std::memcmp(hdr.Magic, "KTDCVOLU", 8) != 0 || hdr.Version != 1u || hdr.BrickDim != kVFXVolumeBrickDim) {
        if (outError) *outError = "Invalid KTDC VOLU magic, version, or brick dimension";
        return false;
    }
    if (hdr.GridDimX == 0u || hdr.GridDimY == 0u || hdr.GridDimZ == 0u || hdr.FrameCount == 0u) {
        if (outError) *outError = "KTDC VOLU has zero dimensions or frames";
        return false;
    }
    if (hdr.PayloadOffset > size || static_cast<uint64_t>(hdr.PayloadOffset) + hdr.PayloadBytes > size) {
        if (outError) *outError = "KTDC VOLU truncated payload";
        return false;
    }

    Format = (hdr.Format == static_cast<uint32_t>(VFXVolumeFormat::FP16)) ? VFXVolumeFormat::FP16 : VFXVolumeFormat::R8;
    GridDimX = hdr.GridDimX;
    GridDimY = hdr.GridDimY;
    GridDimZ = hdr.GridDimZ;
    BoundsMin = {hdr.BoundsMin[0], hdr.BoundsMin[1], hdr.BoundsMin[2]};
    BoundsMax = {hdr.BoundsMax[0], hdr.BoundsMax[1], hdr.BoundsMax[2]};
    FPS = hdr.FPS;

    const uint32_t occWords = (hdr.BricksPerFrame + 31u) / 32u;
    const size_t voxelBytes = (Format == VFXVolumeFormat::FP16) ? 4u : 2u;
    const size_t brickPayloadBytes = static_cast<size_t>(kVFXVolumeBrickVoxels) * voxelBytes;

    size_t metaCursor = sizeof(VFXVolumeHeader);
    size_t payloadCursor = hdr.PayloadOffset;
    Frames.clear();
    Frames.resize(hdr.FrameCount);

    for (uint32_t fi = 0; fi < hdr.FrameCount; ++fi) {
        auto& frame = Frames[fi];
        const size_t occBytes = static_cast<size_t>(occWords) * sizeof(uint32_t);
        if (metaCursor + occBytes + sizeof(uint32_t) > hdr.PayloadOffset) {
            if (outError) *outError = "KTDC VOLU corrupted frame occupancy table";
            return false;
        }
        frame.OccupancyBits.resize(occWords);
        std::memcpy(frame.OccupancyBits.data(), data + metaCursor, occBytes);
        metaCursor += occBytes;

        uint32_t activeCount = 0u;
        std::memcpy(&activeCount, data + metaCursor, sizeof(uint32_t));
        metaCursor += sizeof(uint32_t);
        if (metaCursor + static_cast<size_t>(activeCount) * 8u > hdr.PayloadOffset) {
            if (outError) *outError = "KTDC VOLU corrupted brick coordinate table";
            return false;
        }
        frame.ActiveBricks.resize(activeCount);
        for (uint32_t bi = 0; bi < activeCount; ++bi) {
            uint16_t coords[4]{};
            std::memcpy(coords, data + metaCursor, sizeof(coords));
            metaCursor += sizeof(coords);
            auto& b = frame.ActiveBricks[bi];
            b.BrickX = coords[0];
            b.BrickY = coords[1];
            b.BrickZ = coords[2];
            if (payloadCursor + brickPayloadBytes > size) {
                if (outError) *outError = "KTDC VOLU truncated brick payload";
                return false;
            }
            b.Density.resize(kVFXVolumeBrickVoxels);
            b.Temperature.resize(kVFXVolumeBrickVoxels);
            if (Format == VFXVolumeFormat::FP16) {
                const auto* p16 = reinterpret_cast<const uint16_t*>(data + payloadCursor);
                for (uint32_t v = 0; v < kVFXVolumeBrickVoxels; ++v) {
                    b.Density[v] = HalfToFloat(p16[v * 2u + 0u]);
                    b.Temperature[v] = HalfToFloat(p16[v * 2u + 1u]);
                }
            } else {
                const uint8_t* p8 = data + payloadCursor;
                for (uint32_t v = 0; v < kVFXVolumeBrickVoxels; ++v) {
                    b.Density[v] = static_cast<float>(p8[v * 2u + 0u]) / 255.0f;
                    b.Temperature[v] = static_cast<float>(p8[v * 2u + 1u]) / 255.0f;
                }
            }
            payloadCursor += brickPayloadBytes;
        }
    }
    return true;
}

bool VFXVolumeSequence::SaveToFile(const std::filesystem::path& path, std::string* outError) const {
    std::vector<uint8_t> bytes;
    if (!SerializeToBytes(bytes, outError)) return false;
    if (!path.parent_path().empty()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    if (!FileSystem::WriteBinaryFileAtomically(path, bytes.data(), bytes.size(), outError)) {
        return false;
    }
    return true;
}

bool VFXVolumeSequence::LoadFromFile(const std::filesystem::path& path, std::string* outError) {
    std::vector<uint8_t> bytes = FileSystem::ReadBinaryFile(path);
    if (bytes.empty()) {
        if (outError) *outError = "Failed to read .kitevol file: " + path.string();
        return false;
    }
    return DeserializeFromBytes(bytes.data(), bytes.size(), outError);
}

bool VFXVolumeSequence::InspectHeaderFile(const std::filesystem::path& path,
                                          VFXVolumeHeader& outHeader,
                                          uint64_t& outFileSize,
                                          std::string* outError) {
    const auto st = FileSystem::StatFile(path);
    if (!st.Exists || st.Size < sizeof(VFXVolumeHeader)) {
        if (outError) *outError = "Volume file missing or smaller than header";
        return false;
    }
    outFileSize = st.Size;
    std::vector<uint8_t> head;
    if (!FileSystem::ReadFileRange(path, 0u, sizeof(VFXVolumeHeader), head) || head.size() < sizeof(VFXVolumeHeader)) {
        if (outError) *outError = "Failed to read KTDC VOLU header";
        return false;
    }
    std::memcpy(&outHeader, head.data(), sizeof(VFXVolumeHeader));
    if (std::memcmp(outHeader.Magic, "KTDCVOLU", 8) != 0) {
        if (outError) *outError = "Invalid KTDC VOLU magic bytes";
        return false;
    }
    if (outHeader.Version != 1u || outHeader.BrickDim != kVFXVolumeBrickDim ||
        outHeader.GridDimX == 0u || outHeader.GridDimY == 0u || outHeader.GridDimZ == 0u) {
        if (outError) *outError = "Invalid KTDC VOLU header fields";
        return false;
    }
    return true;
}

VFXVolumeSequence VFXVolumeSequence::GenerateProceduralFireSmoke(uint32_t gridDim,
                                                               uint32_t frameCount,
                                                               float fps,
                                                               VFXVolumeFormat format) {
    const uint32_t dim = std::clamp(gridDim, 16u, 64u);
    const uint32_t frames = std::clamp(frameCount, 1u, 64u);

    VFXVolumeSequence seq;
    seq.Format = format;
    seq.GridDimX = dim;
    seq.GridDimY = dim;
    seq.GridDimZ = dim;
    seq.BoundsMin = {-1.25f, 0.0f, -1.25f};
    seq.BoundsMax = {1.25f, 3.0f, 1.25f};
    seq.FPS = std::max(1.0f, fps);

    const uint32_t bgx = seq.GetBrickGridX();
    const uint32_t bgy = seq.GetBrickGridY();
    const uint32_t bgz = seq.GetBrickGridZ();
    const uint32_t occWords = (bgx * bgy * bgz + 31u) / 32u;

    seq.Frames.resize(frames);
    for (uint32_t fi = 0; fi < frames; ++fi) {
        const float phase = (frames > 1u) ? (static_cast<float>(fi) / static_cast<float>(frames)) : 0.0f;
        const float tOffset = phase * 3.5f;
        auto& frame = seq.Frames[fi];
        frame.OccupancyBits.assign(occWords, 0u);

        for (uint32_t bz = 0; bz < bgz; ++bz) {
            for (uint32_t by = 0; by < bgy; ++by) {
                for (uint32_t bx = 0; bx < bgx; ++bx) {
                    VFXVolumeBrick brick;
                    brick.BrickX = static_cast<uint16_t>(bx);
                    brick.BrickY = static_cast<uint16_t>(by);
                    brick.BrickZ = static_cast<uint16_t>(bz);
                    brick.Density.assign(kVFXVolumeBrickVoxels, 0.0f);
                    brick.Temperature.assign(kVFXVolumeBrickVoxels, 0.0f);

                    bool anyActive = false;
                    for (uint32_t lz = 0; lz < kVFXVolumeBrickDim; ++lz) {
                        const uint32_t z = bz * kVFXVolumeBrickDim + lz;
                        if (z >= dim) break;
                        const float nz = ((static_cast<float>(z) + 0.5f) / static_cast<float>(dim)) * 2.0f - 1.0f;
                        for (uint32_t ly = 0; ly < kVFXVolumeBrickDim; ++ly) {
                            const uint32_t y = by * kVFXVolumeBrickDim + ly;
                            if (y >= dim) break;
                            const float ny = (static_cast<float>(y) + 0.5f) / static_cast<float>(dim); // 0 bottom .. 1 top
                            for (uint32_t lx = 0; lx < kVFXVolumeBrickDim; ++lx) {
                                const uint32_t x = bx * kVFXVolumeBrickDim + lx;
                                if (x >= dim) break;
                                const float nx = ((static_cast<float>(x) + 0.5f) / static_cast<float>(dim)) * 2.0f - 1.0f;

                                // Tapered swirling fire/smoke plume kept sparse so empty corner bricks cull cleanly
                                const float radiusAtH = 0.55f * (1.0f - 0.35f * ny) + 0.12f * std::sin(ny * 6.28f + phase * 6.28f);
                                const float radialDist = std::sqrt(nx * nx + nz * nz);
                                const float n1 = SmoothNoise3({nx * 2.5f, ny * 3.0f - tOffset, nz * 2.5f});
                                const float n2 = SmoothNoise3({nx * 5.0f + 11.3f, ny * 6.0f - tOffset * 1.7f, nz * 5.0f});
                                const float fbm = n1 * 0.65f + n2 * 0.35f;
                                const float shape = 1.0f - (radialDist / std::max(0.15f, radiusAtH));
                                const float heightFade = std::clamp(ny * 5.0f, 0.0f, 1.0f) * std::clamp((1.0f - ny) * 1.45f, 0.0f, 1.0f);
                                const float density = std::clamp((shape + (fbm - 0.45f) * 0.9f) * heightFade * 1.35f, 0.0f, 1.0f);
                                const float temp = std::clamp((1.0f - ny * 1.25f) * density * (0.65f + 0.55f * n2), 0.0f, 1.0f);

                                const size_t idx = (static_cast<size_t>(lz) * kVFXVolumeBrickDim + ly) * kVFXVolumeBrickDim + lx;
                                if (density > 0.04f) {
                                    brick.Density[idx] = density;
                                    brick.Temperature[idx] = temp;
                                    anyActive = true;
                                }
                            }
                        }
                    }

                    if (anyActive) {
                        const uint32_t lin = (bz * bgy + by) * bgx + bx;
                        frame.OccupancyBits[lin >> 5u] |= (1u << (lin & 31u));
                        frame.ActiveBricks.push_back(std::move(brick));
                    }
                }
            }
        }
    }
    return seq;
}

glm::vec3 VFXVolumeSequence::EvaluateBlackbodyRGB(float kelvin) {
    const float t = std::clamp(kelvin, 800.0f, 12000.0f) / 100.0f;
    float r = 1.0f, g = 1.0f, b = 1.0f;
    if (t <= 66.0f) {
        r = 1.0f;
        g = std::clamp((99.4708025861f * std::log(std::max(1.0f, t)) - 161.1195681661f) / 255.0f, 0.0f, 1.0f);
        b = (t <= 19.0f) ? 0.0f : std::clamp((138.5177312231f * std::log(std::max(1.0f, t - 10.0f)) - 305.0447927307f) / 255.0f, 0.0f, 1.0f);
    } else {
        r = std::clamp((329.698727446f * std::pow(t - 60.0f, -0.1332047592f)) / 255.0f, 0.0f, 1.0f);
        g = std::clamp((288.1221695283f * std::pow(t - 60.0f, -0.0755148492f)) / 255.0f, 0.0f, 1.0f);
        b = 1.0f;
    }
    // Convert sRGB-ish approximation to linear
    return {r * r, g * g, b * b};
}

} // namespace Kite
