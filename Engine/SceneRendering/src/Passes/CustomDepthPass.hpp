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
#include <Kite/RenderContracts.hpp>
#include <Kite/RenderGraph.hpp>
#include <Kite/RenderPass.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHIDescriptorPool.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Kite::Passes {

    struct CustomDepthResources {
        RenderGraph::Resource CustomDepth = UINT32_MAX;
        RenderGraph::Resource CustomStencil = UINT32_MAX;
        bool UseCustomDepth = false;
    };

    struct CustomDepthFrameBinding {
        CustomDepthResources Resources;
        const RenderWorld* World = nullptr;
        RHI::RHITexture* CustomDepthTexture = nullptr;
        RHI::RHITexture* CustomStencilTexture = nullptr;
        glm::mat4 ViewProjectionZO{ 1.0f };
        ViewPixelRect Viewport{};
        bool ReverseWinding = false;
        uint32_t* DrawCallCount = nullptr;
    };

    class CustomDepthPass final : public IRenderPass {
    public:
        static constexpr size_t kMaxFramesInFlight = 3u;

        CustomDepthPass() = default;
        ~CustomDepthPass() override { Shutdown(); }

        CustomDepthPass(const CustomDepthPass&) = delete;
        CustomDepthPass& operator=(const CustomDepthPass&) = delete;

        bool Init(RHI::RHIDevice& device);
        void Shutdown();

        bool IsInitialized() const { return m_Initialized && m_ShadersReady; }
        RHI::RHITexture* EnsureFallbackDepthTarget(uint32_t width, uint32_t height);
        RHI::RHITexture* EnsureFallbackStencilTarget(uint32_t width, uint32_t height);

        void SetFrameInputs(const CustomDepthFrameBinding& binding) { m_Frame = binding; }
        void ClearFrameInputs() { m_Frame.reset(); }
        const CustomDepthFrameStats& GetLastStats() const { return m_LastStats; }
        void ResetLastStats() { m_LastStats = {}; }

        const char* GetName() const override { return "CustomDepthPass"; }
        RenderPassResult Configure(const RenderPassContext& context) override;
        void Declare(RenderGraph& graph) override;
        RenderPassResult Prepare(const RenderPassContext& context) override;
        RenderPassResult Record(const RenderPassContext& context) override;
        void Finalize(const RenderPassContext& context, const RenderPassResult& result) override;

    private:
        struct alignas(16) PassConstantsGPU {
            glm::mat4 ViewProjection{ 1.0f };
            glm::uvec4 PassParams{ 0u };
        };

        struct alignas(16) DrawRecordGPU {
            glm::mat4 WorldMatrix{ 1.0f };
            glm::uvec4 Meta{ 0u }; // x = stencil, y = boneRowOffset, z = jointCount, w = flags
        };

        struct PreparedDraw {
            enum class GeometryKind : uint8_t {
                StaticOrNaniteLOD = 0,
                SkinnedVertexShader = 1
            };

            GeometryKind Kind = GeometryKind::StaticOrNaniteLOD;
            nri::Pipeline* Pipeline = nullptr;
            uint32_t RecordIndex = 0u;
            std::shared_ptr<const RHI::RHIMeshView> StaticMesh;
            std::shared_ptr<const RHI::RHISkinnedMeshView> SkinnedMesh;
            uint32_t IndexCount = 0u;
            bool IsNaniteIndexed = false;
        };

        struct FrameSlot {
            RHI::RHIDescriptorPool DescriptorPool;
            nri::DescriptorSet* Space1Set = nullptr;
            RHI::RHIBuffer PassConstantsBuffer;
            RHI::RHIBuffer DrawRecordsBuffer;
            RHI::RHIBuffer SkinBonesBuffer;
            uint32_t DrawRecordCapacity = 0u;
            uint32_t SkinBoneRowCapacity = 0u;
        };

        bool CompileShaders();
        bool CreatePipelineLayout();
        nri::Pipeline* GetOrCreatePipeline(CullMode cullMode, bool reverseWinding, bool skinned);
        bool EnsureSlotBuffers(FrameSlot& slot, uint32_t neededDraws, uint32_t neededBoneRows);

        RHI::RHIDevice* m_Device = nullptr;
        bool m_Initialized = false;
        bool m_ShadersReady = false;
        RHI::RHIShaderBytecode m_VertexShaderStatic;
        RHI::RHIShaderBytecode m_VertexShaderSkinned;
        RHI::RHIShaderBytecode m_PixelShader;
        RHI::RHIPipelineLayout m_PipelineLayout;

        std::array<FrameSlot, kMaxFramesInFlight> m_Slots{};
        uint32_t m_RingIndex = 0u;

        uint64_t m_PipelineCacheEpoch = 0ull;
        std::unordered_map<uint64_t, RHI::RHIResourceRef<nri::Pipeline>> m_PipelineCache;

        // Lazily initialized only on non-transient paths when tagged primitives are present.
        std::unique_ptr<RHI::RHITexture> m_FallbackDepth;
        std::unique_ptr<RHI::RHITexture> m_FallbackStencil;

        std::optional<CustomDepthFrameBinding> m_Frame;
        std::vector<DrawRecordGPU> m_PreparedRecords;
        std::vector<glm::vec4> m_PreparedBoneRows;
        std::vector<PreparedDraw> m_PreparedDraws;
        PassRecorder m_Recorder;
        CustomDepthFrameStats m_LastStats{};
        std::string m_Diagnostic;
    };

} // namespace Kite::Passes
