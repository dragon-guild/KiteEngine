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

#include "PassShaderUtils.hpp"
#include <Kite/RenderGraph.hpp>
#include <Kite/RenderPass.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/TerrainRVTPagePool.hpp>
#include <Kite/RHI/RHIBufferRing.hpp>
#include <Kite/RHI/RHIDescriptorRing.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHISampler.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace Kite {
    class PerspectiveCamera;
    struct SceneRenderSettings;
}

namespace Kite::Passes {

    struct alignas(256) RHITerrainRVTBakeConstants {
        glm::vec4 TileInfo0{ 0.0f };      // xy = TileOriginRelXZ, z = TileWorldSizeMeters, w = PageResolution
        glm::vec4 TileInfo1{ 0.0f };      // xy = SlotOriginPx, z = BorderTexels, w = LayerCount
        glm::vec4 MaterialInfo{ 0.25f, 0.05f, 0.25f, 1.0f }; // TilingScale, FarTilingScale, HeightContrast, ChunkCount
        glm::vec4 ChunkRect[4]{};         // xy = ChunkMinRelXZ, zw = ChunkSizeXZ
        glm::vec4 ChunkSlices{ 0.0f };    // ChunkSliceIndex[0..3]
        glm::vec4 Padding[8]{};
    };
    static_assert(sizeof(RHITerrainRVTBakeConstants) == 256, "RHITerrainRVTBakeConstants must be 256 bytes");

    struct TerrainRVTFrameInfo {
        bool Active = false;
        glm::vec4 RVTParams{ 16.0f, 32.0f, 16.0f, 0.0f };
        glm::vec4 RVTOriginAndBorder{ 0.0f, 0.0f, 128.0f, 2.0f };
        std::shared_ptr<const RHI::RHITexture> AlbedoRoughAtlas;
        std::shared_ptr<const RHI::RHITexture> NormalORMAtlas;
        std::shared_ptr<const RHI::RHITexture> IndirectionTex;
        RenderGraph::Resource AlbedoRoughRes = UINT32_MAX;
        RenderGraph::Resource NormalORMRes = UINT32_MAX;
        RenderGraph::Resource IndirectionRes = UINT32_MAX;
        uint32_t PlannedBakeCount = 0u;
        bool NeedsPass = false;
    };

    struct TerrainRVTBakeDispatch {
        RHITerrainRVTBakeConstants Constants{};
        std::shared_ptr<const RHI::RHITexture> AlbedoArray;
        std::shared_ptr<const RHI::RHITexture> NormalArray;
        std::shared_ptr<const RHI::RHITexture> ORMArray;
        std::shared_ptr<const RHI::RHITexture> SplatWeight0;
        std::shared_ptr<const RHI::RHITexture> SplatWeight1;
    };

    struct TerrainRVTBakeBinding {
        bool Enabled = false;
        std::shared_ptr<const RHI::RHITexture> AlbedoRoughAtlas;
        std::shared_ptr<const RHI::RHITexture> NormalORMAtlas;
        std::shared_ptr<const RHI::RHITexture> IndirectionTex;
        RenderGraph::Resource AlbedoRoughRes = UINT32_MAX;
        RenderGraph::Resource NormalORMRes = UINT32_MAX;
        RenderGraph::Resource IndirectionRes = UINT32_MAX;
        bool UploadIndirection = false;
        uint32_t IndirectionDim = 0u;
        uint64_t IndirectionRevision = 0ull;
        std::vector<uint8_t> IndirectionRGBA;
        std::vector<TerrainRVTBakeJob> PlannedJobs;
        std::vector<TerrainRVTBakeDispatch> Dispatches;
        uint32_t* DispatchCount = nullptr;
    };

    class TerrainRVTBakePass final : public IRenderPass {
    public:
        static constexpr uint32_t kMaxBakeDispatchesPerFrame = 16u;

        TerrainRVTBakePass() = default;
        ~TerrainRVTBakePass() override { Shutdown(); }

        const char* GetName() const override { return "TerrainRVTBake"; }
        bool Init(const RHI::RHIDevice& device);
        void Shutdown();
        bool ReloadShaders(const RHI::RHIDevice& device);
        bool IsInitialized() const noexcept { return m_Initialized; }
        uint32_t GetRootDwords() const noexcept { return m_RootDwords; }

        TerrainRVTBakeBinding PrepareTerrainRVTFrame(
            const RenderWorld& world,
            const PerspectiveCamera& camera,
            const SceneRenderSettings& settings,
            RenderGraph* graph,
            TerrainRVTFrameInfo& outInfo,
            uint32_t* dispatchCount);

        void SetFrameInputs(TerrainRVTBakeBinding binding);
        void ClearFrameInputs() noexcept;
        void StampCompletion(RHI::RHICompletionToken completion);

        RenderPassResult Configure(const RenderPassContext& context) override;
        void Declare(RenderGraph& graph) override;
        RenderPassResult Prepare(const RenderPassContext& context) override;
        RenderPassResult Record(const RenderPassContext& context) override;
        void Finalize(const RenderPassContext& context, const RenderPassResult& result) override;

    private:
        bool CompileShaders(const RHI::RHIDevice& device);
        bool CreatePipelineAndRings();
        void RevertPendingFrameIfUnrecorded() noexcept;

        PassRecorder m_Recorder;
        RHI::RHIShaderBytecode m_BakeCS;
        RHI::RHIPipelineLayout m_Layout;
        nri::Pipeline* m_Pipeline = nullptr;
        uint32_t m_RootDwords = 0u;
        uint64_t m_DeviceEpoch = 0ull;
        uint64_t m_FrameTick = 0ull;

        RHI::RHISampler m_LinearRepeatSampler;
        RHI::RHISampler m_LinearClampSampler;
        RHI::RHIDescriptorRing m_DescRing;
        RHI::RHIBufferRing m_ConstantRing;
        RHI::RHIBufferRing m_IndirectionStagingRing;

        std::unordered_map<uint64_t, uint64_t> m_ChunkRevisionCache;
        std::vector<TerrainRVTBakeJob> m_PlannedJobs;
        std::optional<TerrainRVTBakeBinding> m_Frame;
        RHI::RHIBuffer* m_PreparedCB = nullptr;
        RHI::RHIBuffer* m_PreparedIndirStaging = nullptr;
        uint32_t m_PreparedIndirRowPitch = 0u;
        uint32_t m_PreparedIndirSlicePitch = 0u;
        bool m_DispatchesRecorded = false;
        bool m_Initialized = false;
    };

} // namespace Kite::Passes
