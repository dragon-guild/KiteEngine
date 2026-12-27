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

#include <Kite/Export.hpp>
#include <glm/glm.hpp>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Kite {

    enum class VFXVolumeFormat : uint8_t {
        R8 = 0,   // 2 bytes/voxel: (density uint8, temperature uint8)
        FP16 = 1  // 4 bytes/voxel: (density fp16, temperature fp16)
    };

    constexpr uint32_t kVFXVolumeBrickDim = 8u;
    constexpr uint32_t kVFXVolumeBrickVoxels = kVFXVolumeBrickDim * kVFXVolumeBrickDim * kVFXVolumeBrickDim; // 512
    constexpr uint64_t kVFXVolumeBudgetBytes = 64ull * 1024ull * 1024ull; // 64 MB lint ceiling

    struct VFXVolumeHeader {
        char Magic[8]{'K', 'T', 'D', 'C', 'V', 'O', 'L', 'U'};
        uint32_t Version = 1u;
        uint32_t Format = static_cast<uint32_t>(VFXVolumeFormat::R8);
        uint16_t GridDimX = 0u;
        uint16_t GridDimY = 0u;
        uint16_t GridDimZ = 0u;
        uint16_t BrickDim = static_cast<uint16_t>(kVFXVolumeBrickDim);
        uint32_t FrameCount = 0u;
        uint32_t BricksPerFrame = 0u;
        uint32_t TotalActiveBricks = 0u;
        float BoundsMin[3]{-1.0f, 0.0f, -1.0f};
        float BoundsMax[3]{1.0f, 2.0f, 1.0f};
        float FPS = 24.0f;
        uint32_t PayloadOffset = 0u;
        uint32_t PayloadBytes = 0u;
        uint32_t Flags = 0u;
    };
    static_assert(sizeof(VFXVolumeHeader) == 76u, "VFXVolumeHeader ABI size changed");

    struct VFXVolumeBrick {
        uint16_t BrickX = 0u;
        uint16_t BrickY = 0u;
        uint16_t BrickZ = 0u;
        uint16_t Reserved = 0u;
        std::vector<float> Density;     // kVFXVolumeBrickVoxels
        std::vector<float> Temperature; // kVFXVolumeBrickVoxels (normalized 0..1)
    };

    struct VFXVolumeFrame {
        std::vector<uint32_t> OccupancyBits; // ceil(BricksPerFrame / 32)
        std::vector<VFXVolumeBrick> ActiveBricks;
    };

    struct VFXVolumeStats {
        uint32_t GridDimX = 0u;
        uint32_t GridDimY = 0u;
        uint32_t GridDimZ = 0u;
        uint32_t BrickGridX = 0u;
        uint32_t BrickGridY = 0u;
        uint32_t BrickGridZ = 0u;
        uint32_t FrameCount = 0u;
        uint32_t TotalPossibleBricks = 0u;
        uint32_t TotalActiveBricks = 0u;
        float OccupancyRatio = 0.0f;
        uint64_t FileBytes = 0ull;
    };

    class VFXVolumeSequence {
    public:
        VFXVolumeFormat Format = VFXVolumeFormat::R8;
        uint32_t GridDimX = 0u;
        uint32_t GridDimY = 0u;
        uint32_t GridDimZ = 0u;
        glm::vec3 BoundsMin{-1.0f, 0.0f, -1.0f};
        glm::vec3 BoundsMax{1.0f, 2.0f, 1.0f};
        float FPS = 24.0f;
        std::vector<VFXVolumeFrame> Frames;

        bool IsValid() const {
            return GridDimX > 0u && GridDimY > 0u && GridDimZ > 0u && !Frames.empty();
        }

        uint32_t GetBrickGridX() const { return (GridDimX + kVFXVolumeBrickDim - 1u) / kVFXVolumeBrickDim; }
        uint32_t GetBrickGridY() const { return (GridDimY + kVFXVolumeBrickDim - 1u) / kVFXVolumeBrickDim; }
        uint32_t GetBrickGridZ() const { return (GridDimZ + kVFXVolumeBrickDim - 1u) / kVFXVolumeBrickDim; }

        KITE_API VFXVolumeStats ComputeStats(uint64_t fileBytes = 0ull) const;
        KITE_API bool IsBrickOccupied(uint32_t frameIdx, uint32_t bx, uint32_t by, uint32_t bz) const;

        // Reconstruct dense (density, temperature) RG pair per voxel for GPU 3D texture upload.
        KITE_API void BuildDenseFrameRG(uint32_t frameIdx, std::vector<float>& outRG) const;

        KITE_API bool SerializeToBytes(std::vector<uint8_t>& outBytes, std::string* outError = nullptr) const;
        KITE_API bool DeserializeFromBytes(const uint8_t* data, size_t size, std::string* outError = nullptr);
        KITE_API bool SaveToFile(const std::filesystem::path& path, std::string* outError = nullptr) const;
        KITE_API bool LoadFromFile(const std::filesystem::path& path, std::string* outError = nullptr);

        // Quick header-only check used by AssetLinter V008 without decompressing brick payloads.
        KITE_API static bool InspectHeaderFile(const std::filesystem::path& path,
                                               VFXVolumeHeader& outHeader,
                                               uint64_t& outFileSize,
                                               std::string* outError = nullptr);

        // Generate a procedural sparse fire & smoke plume sequence for demos, tests & import-volume.
        KITE_API static VFXVolumeSequence GenerateProceduralFireSmoke(uint32_t gridDim = 32u,
                                                                      uint32_t frameCount = 16u,
                                                                      float fps = 24.0f,
                                                                      VFXVolumeFormat format = VFXVolumeFormat::R8);

        // Physically-inspired blackbody Kelvin -> linear RGB emission.
        KITE_API static glm::vec3 EvaluateBlackbodyRGB(float kelvin);
    };

} // namespace Kite
