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
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RenderFrameBlackboard.hpp>
#include <Kite/RenderGraph.hpp>
#include <Kite/RenderPass.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/SceneLighting.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/RHI/RHIBufferRing.hpp>
#include <Kite/RHI/RHIDescriptorRing.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHISampler.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHITexture.hpp>
#include <array>
#include <cstdint>
#include <glm/glm.hpp>
#include <optional>
#include <unordered_map>

namespace Kite::Passes {

    // 512-byte CBV aligned constants matching VolumetricClouds.hlsl
    struct alignas(256) RHIVolumetricCloudConstants {
        glm::mat4 InvViewProjection{ 1.0f };
        glm::mat4 PrevViewProjection{ 1.0f };
        glm::vec4 CameraPosAndTime{ 0.0f, 0.0f, 0.0f, 0.0f };
        glm::vec4 SunDirAndIntensity{ 0.45f, 0.85f, 0.25f, 1.0f };
        glm::vec4 SunColorAndDay{ 1.0f, 0.98f, 0.92f, 1.0f };
        glm::vec4 CloudAlbedoAndCoverage{ 1.0f, 1.0f, 1.0f, 0.52f };
        glm::vec4 CloudShapeParams{ 1.5f, 5.0f, 0.045f, 0.35f };
        glm::vec4 CloudOpticalParams{ 0.8f, 0.6f, 0.5f, 1.0f };
        glm::vec4 CloudShadowParams{ -4000.0f, -4000.0f, 1.0f / 8000.0f, 0.85f };
        glm::vec4 ScreenAndTemporal{ 1280.0f, 720.0f, 0.88f, 48.0f };
        glm::vec4 PlanetAndFlags{ 6360.0f, 0.0f, 0.0f, 0.0f };
    };
    static_assert(sizeof(RHIVolumetricCloudConstants) == 512,
                  "RHIVolumetricCloudConstants must be 512 bytes aligned");

    struct VolumetricCloudFrameBinding {
        bool Enabled = false;
        bool RunShadowMap = false;
        bool NeedsDepthCopy = false;
        uint64_t ViewKey = 0ull;
        uint32_t Width = 1u;
        uint32_t Height = 1u;
        nri::Format SceneTargetFormat = nri::Format::RGBA8_UNORM;
        RenderGraph::Resource CloudShadowMapRes = UINT32_MAX;
        RenderGraph::Resource SceneColorRes = UINT32_MAX;
        RenderGraph::Resource SceneDepthRes = UINT32_MAX;
        RenderGraph::Resource RawSceneDepthRes = UINT32_MAX;
        RenderGraph::Resource CloudCurrRes = UINT32_MAX;
        RenderGraph::Resource CloudPrevRes = UINT32_MAX;
        RenderGraph::Resource SkyViewRes = UINT32_MAX;
        RenderGraph::Resource TransmittanceRes = UINT32_MAX;
        nri::Descriptor* SceneColorRTV = nullptr;
        RHI::RHITexture* SceneDepthTex = nullptr;
        nri::Texture* RawSceneDepthNative = nullptr;
        RHI::RHITexture* SkyViewLUT = nullptr;
        RHI::RHITexture* TransmittanceLUT = nullptr;
        const RenderWorld* World = nullptr;
        const PerspectiveCamera* Camera = nullptr;
        const SceneRenderSettings* Settings = nullptr;
        SceneLighting Lighting{};
        glm::mat4 UnjitteredViewProjZO{ 1.0f };
        uint32_t* DispatchCount = nullptr;
        bool CameraCut = false;
    };

    class VolumetricCloudPass {
    public:
        static constexpr uint32_t kCloudShadowMapResolution = 512u;

        class CloudShadowStagePass final : public IRenderPass {
        public:
            explicit CloudShadowStagePass(VolumetricCloudPass& owner) : m_Owner(&owner) {}
            const char* GetName() const override { return "CloudShadowMap"; }
            RenderPassResult Configure(const RenderPassContext& context) override;
            void Declare(RenderGraph& graph) override;
            RenderPassResult Prepare(const RenderPassContext& context) override;
            RenderPassResult Record(const RenderPassContext& context) override;
            void Finalize(const RenderPassContext& context, const RenderPassResult& result) override;

        private:
            VolumetricCloudPass* m_Owner = nullptr;
            PassRecorder m_Recorder;
        };

        class CloudRenderStagePass final : public IRenderPass {
        public:
            explicit CloudRenderStagePass(VolumetricCloudPass& owner) : m_Owner(&owner) {}
            const char* GetName() const override { return "VolumetricClouds"; }
            RenderPassResult Configure(const RenderPassContext& context) override;
            void Declare(RenderGraph& graph) override;
            RenderPassResult Prepare(const RenderPassContext& context) override;
            RenderPassResult Record(const RenderPassContext& context) override;
            void Finalize(const RenderPassContext& context, const RenderPassResult& result) override;

        private:
            VolumetricCloudPass* m_Owner = nullptr;
            PassRecorder m_Recorder;
        };

        VolumetricCloudPass() = default;
        ~VolumetricCloudPass() { Shutdown(); }

        VolumetricCloudPass(const VolumetricCloudPass&) = delete;
        VolumetricCloudPass& operator=(const VolumetricCloudPass&) = delete;

        bool Init(const RHI::RHIDevice& device);
        void Shutdown();
        bool ReloadShaders(const RHI::RHIDevice& device);

        bool IsInitialized() const {
            return m_Initialized &&
                   m_ShadowPipeline != nullptr &&
                   m_RaymarchPipeline != nullptr &&
                   m_CompositePipelineSDR != nullptr &&
                   m_CompositePipelineHDR != nullptr &&
                   m_CloudShadowMap.IsValid() &&
                   m_FallbackWhiteShadow.IsValid();
        }

        void PrepareViewHistory(uint64_t viewKey, uint32_t width, uint32_t height, uint64_t deviceEpoch,
                                bool enabled, const glm::vec3& cameraPos, const RenderVolumetricClouds& vc,
                                glm::vec4& outShadowParams,
                                RHI::RHITexture*& outCurrTex, RHI::RHITexture*& outPrevTex, bool& outHasHistory);
        void SetFrameInputs(const VolumetricCloudFrameBinding& binding);
        void ClearFrameInputs() { m_Frame.reset(); m_WindUploadedThisFrame = false; }
        void StampCompletion(RHI::RHICompletionToken token);

        CloudShadowStagePass& CloudShadowStage() { return m_ShadowStage; }
        CloudRenderStagePass& CloudRenderStage() { return m_RenderStage; }

        RHI::RHITexture* GetCloudShadowMap() { return &m_CloudShadowMap; }
        const RHI::RHITexture* GetCloudShadowMap() const { return &m_CloudShadowMap; }
        const RHI::RHITexture& GetFallbackWhiteShadow() const { return m_FallbackWhiteShadow; }

        uint32_t GetMaxRootSignatureDwords() const { return m_RootSignatureDwords; }

    private:
        struct CloudHistoryState {
            std::array<RHI::RHITexture, 2> Color;
            uint32_t HalfWidth = 0u;
            uint32_t HalfHeight = 0u;
            uint64_t DeviceEpoch = 0ull;
            uint32_t CurrSlot = 0u;
            uint32_t FrameIndex = 0u;
            bool HasHistory = false;
            glm::mat4 PrevViewProjZO{ 1.0f };
        };

        struct CloudShadowCacheKey {
            bool Valid = false;
            uint64_t ViewKey = 0ull;
            uint32_t LastRenderFrame = 0u;
            glm::vec3 SunDir{ 0.0f };
            glm::vec2 OriginXZ{ 0.0f };
            float Extent = 0.0f;
            float Coverage = 0.0f;
            float Density = 0.0f;
            float Altitude = 0.0f;
            float Thickness = 0.0f;
            float DetailScale = 0.0f;
            float ShadowIntensity = 0.0f;
            float WindSpeed = 0.0f;
        };

        bool CompileShaders(const RHI::RHIDevice& device);
        bool CreatePipelineLayouts();
        bool CreatePipelines();
        bool CreatePersistentTextures();
        bool EnsureDescriptorSets();
        nri::Pipeline* GetOrCreateCompositePipeline(nri::Format colorFormat);
        bool ShouldRenderCloudShadow(const VolumetricCloudFrameBinding& b, CloudShadowCacheKey& outKey) const;
        RHIVolumetricCloudConstants BuildConstants(const VolumetricCloudFrameBinding& b) const;

        RHI::RHIPipelineLayout m_ShadowLayout;
        RHI::RHIPipelineLayout m_RaymarchLayout;
        RHI::RHIPipelineLayout m_CompositeLayout;
        uint32_t m_RootSignatureDwords = 0u;

        RHI::RHIResourceRef<nri::Pipeline> m_ShadowPipeline;
        RHI::RHIResourceRef<nri::Pipeline> m_RaymarchPipeline;
        RHI::RHIResourceRef<nri::Pipeline> m_CompositePipelineSDR;
        RHI::RHIResourceRef<nri::Pipeline> m_CompositePipelineHDR;

        RHI::RHIShaderBytecode m_ShadowVS;
        RHI::RHIShaderBytecode m_ShadowPS;
        RHI::RHIShaderBytecode m_RaymarchCS;
        RHI::RHIShaderBytecode m_CompositeVS;
        RHI::RHIShaderBytecode m_CompositePS;

        RHI::RHISampler m_LinearClampSampler;
        RHI::RHIDescriptorRing m_DescriptorRing;
        RHI::RHIBufferRing m_WindConstantRing;

        RHI::RHITexture m_CloudShadowMap;
        RHI::RHITexture m_FallbackWhiteShadow;
        RHI::RHITexture m_FallbackWhite2D;
        RHI::RHITexture m_FallbackDepth2D;

        std::unordered_map<uint64_t, CloudHistoryState> m_ViewHistories;
        CloudHistoryState* m_ActiveHistory = nullptr;
        uint32_t m_ActiveWriteSlot = 0u;
        bool m_ActiveHasHistory = false;
        glm::mat4 m_ActivePrevViewProj{ 1.0f };
        uint32_t m_ActiveFrameIndex = 0u;

        CloudShadowCacheKey m_CloudShadowCache{};
        bool m_RenderCloudShadowThisFrame = true;
        bool m_WindUploadedThisFrame = false;

        std::optional<VolumetricCloudFrameBinding> m_Frame;
        bool m_Initialized = false;

        CloudShadowStagePass m_ShadowStage{ *this };
        CloudRenderStagePass m_RenderStage{ *this };
    };

} // namespace Kite::Passes
