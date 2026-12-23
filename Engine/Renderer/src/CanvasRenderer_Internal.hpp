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
#include <Kite/CanvasRenderPacket.hpp>
#include <Kite/CanvasRenderer.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHIDescriptorRing.hpp>
#include <Kite/RHI/RHIFrameContext.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHISampler.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Kite {

    struct CanvasRenderer::Storage {
        struct BufferSlot {
            RHI::RHIBuffer Vertices;
            RHI::RHIBuffer Indices;
            RHI::RHIBuffer UIFrameCB;
            std::vector<RHI::RHIBuffer> MaterialParamCBs;
            RHI::RHICompletionToken LastUsedToken{};
            bool NeedsCompletionStamp = false;
        };

        struct TimestampSlot {
            nri::QueryPool* Pool = nullptr;
            RHI::RHIBuffer Readback;
            RHI::RHICompletionToken Completion{};
            bool Pending = false;
        };

        struct MaterialPipelineEntry {
            RHI::RHIAutoPipelineLayout AutoLayout{};
            RHI::RHIPipelineLayout Layout{};
            nri::Pipeline* Pipeline = nullptr;
            int32_t FrameCBRootSlot = -1;
            int32_t ParamCBRootSlot = -1;
            int32_t Space1SetIndex = -1;
            uint64_t Revision = 0ull;
            bool Valid = false;
        };

        struct ResolvedBatchMaterial {
            bool Valid = false;
            MaterialPipelineEntry* PipelineEntry = nullptr;
            nri::DescriptorSet* Space1Set = nullptr;
            RHI::RHIBuffer* ParamCB = nullptr;
        };

        uint64_t Epoch = 0;
        RHI::RHIFrameContext Frame;
        RHI::RHIPipelineLayout Layout;
        RHI::RHISampler Sampler;
        RHI::RHISampler SamplerLinearRepeat;
        RHI::RHISampler SamplerLinearClamp;
        RHI::RHISampler SamplerPointRepeat;
        RHI::RHISampler SamplerPointClamp;
        RHI::RHIShaderBytecode VS, PS;
        std::vector<BufferSlot> BufferRing;
        size_t ActiveBufferSlot = 0;
        RHI::RHIDescriptorRing DescriptorRing;
        std::vector<std::shared_ptr<RHI::RHITexture>> Images;

        std::unordered_map<std::string, MaterialPipelineEntry> MaterialPipelines;
        std::unordered_set<std::string> LoggedMissingMaterials;

        std::array<TimestampSlot, 4> TimestampRing{};
        size_t ActiveTimestampSlot = 0;
        double LastCompletedGpuMs = 0.0;
        bool HasCompletedGpuTiming = false;

        ~Storage();

        bool InitNative();
        bool InitMaterialSamplers();
        void InitTimestampRing(RHI::RHIDevice& device);
        void DestroyTimestampRing(RHI::RHIDevice* device);
        void PollCompletedTimestamps(RHI::RHIDevice& device);
        BufferSlot* AcquireIdleBufferSlot(RHI::RHIDevice& device);

        MaterialPipelineEntry* GetOrCreateMaterialPipeline(const CanvasMaterialProgram& program,
                                                           nri::Format targetFormat,
                                                           std::string& outError);

        void ResolveFrameMaterials(std::span<const CanvasMaterialInstanceSpec> materials,
                                   RHI::RHIShaderFormat shaderFormat,
                                   nri::Format targetFormat,
                                   BufferSlot& bufSlot,
                                   std::vector<CanvasMaterialProgram>& outPrograms,
                                   std::vector<MaterialPipelineEntry*>& outPipelines,
                                   std::vector<bool>& outValid,
                                   uint32_t& outFallbackCount,
                                   uint32_t& outRequiredSets,
                                   uint32_t& outRequiredTextures,
                                   uint32_t& outRequiredSamplers);

        bool PopulateFrameMaterialDescriptors(std::span<const CanvasMaterialInstanceSpec> materials,
                                              const std::vector<CanvasMaterialProgram>& programs,
                                              const std::vector<MaterialPipelineEntry*>& pipelines,
                                              const std::vector<bool>& validFlags,
                                              BufferSlot& bufSlot,
                                              RHI::RHIDescriptorPool& pool,
                                              std::vector<ResolvedBatchMaterial>& outResolved);

        static CanvasSubmission SubmitBatchedPacket(
            std::unique_ptr<Storage>& storage,
            const glm::vec2& extent,
            std::span<const CanvasVertex> vertices,
            std::span<const uint32_t> indices,
            std::span<const ImageSourceData> images,
            std::span<const std::string> runtimeTargets,
            std::span<const CanvasMaterialInstanceSpec> materials,
            std::span<const CanvasDrawBatch> batches,
            float timeSeconds,
            bool clearTarget,
            const glm::vec4& clearColor,
            RHI::RHITexture* target
        );
    };

} // namespace Kite
