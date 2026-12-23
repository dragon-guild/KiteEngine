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
#include <Kite/MaterialDebugViewTelemetry.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RenderGraph.hpp>
#include <Kite/RenderPass.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDescriptorRing.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHITexture.hpp>
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

namespace Kite {
    class CustomProgramCache;
}

namespace Kite::Passes {

    struct MaterialDebugViewBinding {
        bool Enabled = false;
        MaterialDebugViewMode Mode = MaterialDebugViewMode::Lit;
        uint32_t Width = 0u;
        uint32_t Height = 0u;
        glm::mat4 ViewProjectionZO{ 1.0f };
        glm::vec3 SunDirection{ 0.3f, 0.8f, 0.5f };
        const RenderWorld* World = nullptr;
        const PerspectiveCamera* Camera = nullptr;
        const CustomProgramCache* ProgramCache = nullptr;
        RHI::RHITexture* HDRSceneTex = nullptr;
        RHI::RHITexture* SceneDepthTex = nullptr;
        RHI::RHITexture* CustomDepthTex = nullptr;
        RHI::RHITexture* CustomStencilTex = nullptr;

        RenderGraph::Resource HDRSceneRes = UINT32_MAX;
        RenderGraph::Resource SceneDepthRes = UINT32_MAX;
        RenderGraph::Resource CustomDepthRes = UINT32_MAX;
        RenderGraph::Resource CustomStencilRes = UINT32_MAX;
        RenderGraph::Resource DebugOutRes = UINT32_MAX;
        uint32_t* DispatchCount = nullptr;
    };

    class MaterialDebugViewPass final : public IRenderPass {
    public:
        MaterialDebugViewPass() = default;
        ~MaterialDebugViewPass() override { Shutdown(); }

        bool Init(const RHI::RHIDevice& device);
        void Shutdown();
        bool IsInitialized() const { return m_Initialized; }

        void SetFrameInputs(const MaterialDebugViewBinding& binding);
        RHI::RHITexture* EnsureDebugTarget(uint32_t width, uint32_t height);
        RHI::RHITexture* GetDebugTexture() const { return m_DebugOutTexture.IsValid() ? &m_DebugOutTexture : nullptr; }
        const MaterialDebugViewTelemetry& GetLatestTelemetry() const { return m_LatestTelemetry; }

        const char* GetName() const override { return "MaterialDebugView"; }
        RenderPassResult Configure(const RenderPassContext& context) override;
        void Declare(RenderGraph& graph) override;
        RenderPassResult Prepare(const RenderPassContext& context) override;
        RenderPassResult Record(const RenderPassContext& context) override;
        void Finalize(const RenderPassContext& context, const RenderPassResult& result) override;

        void StampCompletion(RHI::RHICompletionToken token);

    private:
        bool EnsureWorkTargets(uint32_t width, uint32_t height);
        bool EnsureObjectCBs(size_t count);
        void DestroyWorkTargets();

        bool m_Initialized = false;
        bool m_ZeroTexUInitialized = false;
        bool m_RunZeroInitThisFrame = false;
        uint32_t m_RootSignatureDwords = 0u;
        MaterialDebugViewBinding m_Frame{};
        MaterialDebugViewTelemetry m_LatestTelemetry{};

        mutable RHI::RHITexture m_DebugOutTexture;
        RHI::RHITexture m_GBuffer0;
        RHI::RHITexture m_GBuffer1;
        RHI::RHITexture m_GBuffer2;
        RHI::RHITexture m_MaterialMeta;
        RHI::RHITexture m_WorkDepth;
        RHI::RHITexture m_QuadOverdraw;
        RHI::RHITexture m_ZeroTexU;
        RHI::RHIBuffer m_ResolveCB;

        RHI::RHIShaderBytecode m_GeomVS;
        RHI::RHIShaderBytecode m_GeomPS;
        RHI::RHIShaderBytecode m_QuadOverdrawPS;
        RHI::RHIShaderBytecode m_ClearQuadCS;
        RHI::RHIShaderBytecode m_ResolveCS;

        RHI::RHIPipelineLayout m_GeomLayout;
        RHI::RHIPipelineLayout m_QuadOverdrawLayout;
        RHI::RHIPipelineLayout m_ClearQuadLayout;
        RHI::RHIPipelineLayout m_ResolveLayout;

        nri::Pipeline* m_GeomPipeline = nullptr;
        nri::Pipeline* m_QuadOverdrawPipeline = nullptr;
        nri::Pipeline* m_ClearQuadPipeline = nullptr;
        nri::Pipeline* m_ResolvePipeline = nullptr;

        RHI::RHIDescriptorRing m_QuadDescRing;
        RHI::RHIDescriptorRing m_ClearQuadDescRing;
        RHI::RHIDescriptorRing m_ResolveDescRing;

        std::vector<RHI::RHIBuffer> m_ObjectCBs;
        struct PreparedDraw {
            std::shared_ptr<const RHI::RHIMeshView> MeshView;
            uint32_t ObjectCBIndex = 0u;
        };
        std::vector<PreparedDraw> m_PreparedDraws;
        PassRecorder m_Recorder;
    };

} // namespace Kite::Passes
