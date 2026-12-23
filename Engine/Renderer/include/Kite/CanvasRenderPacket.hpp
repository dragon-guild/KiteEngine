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
#include <Kite/CanvasMaterial.hpp>
#include <Kite/CanvasRenderer.hpp>
#include <Kite/DecodedImage.hpp>
#include <Kite/Export.hpp>
#include <glm/glm.hpp>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Kite {

    struct CanvasDrawBatch {
        uint32_t IndexStart = 0;
        uint32_t IndexCount = 0;
        uint32_t TextureIndex = 0;
        glm::vec4 ScissorRect{ 0.0f }; // x, y, width, height in physical pixels
        uint32_t MaterialIndex = 0;    // 0 = default Canvas2D.hlsl, 1 + i = Materials[i]
    };

    /// @brief Immutable Canvas2D frame submission packet produced on CPU and consumed by CanvasRenderer.
    struct CanvasRenderPacket {
        uint64_t Generation = 0;
        glm::vec2 Extent{ 0.0f, 0.0f };
        std::vector<CanvasVertex> Vertices;
        std::vector<uint32_t> Indices;
        std::vector<ImageSourceData> Images;
        std::vector<std::string> RuntimeTargets;
        std::vector<CanvasMaterialInstanceSpec> Materials;
        std::vector<CanvasDrawBatch> Batches;
        float TimeSeconds = 0.0f;
        bool ClearTarget = false;
        glm::vec4 ClearColor{ 0.0f };
    };

    class UICanvasPacketBuilder {
    public:
        KITE_API static glm::vec4 ClampScissorToExtent(const glm::vec4& rect, uint32_t extentW, uint32_t extentH) noexcept;

        /// @brief Coalesces adjacent quads with identical (MaterialIndex, TextureIndex, ClippedScissorRect) into contiguous batches.
        KITE_API static std::vector<CanvasDrawBatch> BuildBatches(
            std::span<const CanvasVertex> vertices,
            std::span<const uint32_t> indices,
            std::span<const glm::vec4> quadClips,
            const glm::vec2& extent,
            std::span<const uint32_t> quadMaterials = {}
        );

        KITE_API static std::shared_ptr<const CanvasRenderPacket> BuildPacket(
            uint64_t generation,
            const glm::vec2& extent,
            std::vector<CanvasVertex> vertices,
            std::vector<uint32_t> indices,
            std::vector<ImageSourceData> images,
            std::vector<std::string> runtimeTargets,
            std::span<const glm::vec4> quadClips,
            bool clearTarget = false,
            const glm::vec4& clearColor = glm::vec4(0.0f),
            std::vector<CanvasMaterialInstanceSpec> materials = {},
            std::span<const uint32_t> quadMaterials = {},
            float timeSeconds = 0.0f
        );
    };

} // namespace Kite
