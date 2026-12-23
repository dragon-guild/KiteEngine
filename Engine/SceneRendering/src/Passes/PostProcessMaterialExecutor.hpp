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

#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/MaterialPostProcessDomain.hpp>
#include <Kite/RenderContracts.hpp>
#include <Kite/RenderGraph.hpp>
#include <Kite/RenderPass.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDescriptorPool.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHISampler.hpp>
#include <Kite/RHI/RHITexture.hpp>
#include "PassShaderUtils.hpp"

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Kite::Passes {

    enum class PostProcessInjectionLocation : uint8_t {
        BeforeTranslucency = 0,
        BeforeBloom = 1,
        ReplacingTonemapper = 2,
        AfterTonemapping = 3
    };

    struct PostProcessResolvedPass {
        std::string PassName;
        std::string MaterialPath;
        PostProcessInjectionLocation Location = PostProcessInjectionLocation::BeforeBloom;
        int32_t VolumePriority = 0;
        int32_t MaterialPriority = 0;
        float EffectiveWeight = 1.0f;
        uint32_t SceneTextureMask = 0u;
        uint32_t RuntimeAvailableMask = 0u;
        std::shared_ptr<const CompiledMaterialGraphProgram> Program;
    };

    struct PostProcessMaterialPlan {
        std::vector<PostProcessResolvedPass> BeforeTranslucency;
        std::vector<PostProcessResolvedPass> BeforeBloom;
        std::vector<PostProcessResolvedPass> ReplacingTonemapper;
        std::vector<PostProcessResolvedPass> AfterTonemapping;

        uint32_t ActiveVolumeCount = 0u;
        uint32_t ActiveBlendableCount = 0u;
        uint32_t SceneTextureMaskUsed = 0u;
        bool NeedsGBuffer = false;
        bool NeedsScreenNormal = false;
        bool NeedsCustomDepth = false;
        bool NeedsSceneDepth = false;
        bool NeedsInternalPing = false;
        bool NeedsOutputPing0 = false;
        bool NeedsOutputPing1 = false;
        bool ReplacingTonemapperActive = false;
        bool GBufferLifetimeExtended = false;
        bool ScreenNormalLifetimeExtended = false;
        bool CustomDepthLifetimeExtended = false;

        bool HasAny() const noexcept { return ActiveBlendableCount > 0u; }
        void Clear() {
            BeforeTranslucency.clear();
            BeforeBloom.clear();
            ReplacingTonemapper.clear();
            AfterTonemapping.clear();
            ActiveVolumeCount = 0u;
            ActiveBlendableCount = 0u;
            SceneTextureMaskUsed = 0u;
            NeedsGBuffer = false;
            NeedsScreenNormal = false;
            NeedsCustomDepth = false;
            NeedsSceneDepth = false;
            NeedsInternalPing = false;
            NeedsOutputPing0 = false;
            NeedsOutputPing1 = false;
            ReplacingTonemapperActive = false;
            GBufferLifetimeExtended = false;
            ScreenNormalLifetimeExtended = false;
            CustomDepthLifetimeExtended = false;
        }
    };

    struct PostProcessMaterialSceneContext {
        RHI::RHITexture* SceneColorTex = nullptr;
        RenderGraph::Resource SceneColorRes = UINT32_MAX;
        RHI::RHITexture* SceneDepthTex = nullptr;
        RenderGraph::Resource SceneDepthRes = UINT32_MAX;
        RHI::RHITexture* WorldNormalTex = nullptr;
        RenderGraph::Resource WorldNormalRes = UINT32_MAX;
        std::array<const RHI::RHITexture*, 3> GBufferTex{};
        std::array<RenderGraph::Resource, 3> GBufferRes{ UINT32_MAX, UINT32_MAX, UINT32_MAX };
        RHI::RHITexture* VelocityTex = nullptr;
        RenderGraph::Resource VelocityRes = UINT32_MAX;
        RHI::RHITexture* CustomDepthTex = nullptr;
        RenderGraph::Resource CustomDepthRes = UINT32_MAX;
        RHI::RHITexture* CustomStencilTex = nullptr;
        RenderGraph::Resource CustomStencilRes = UINT32_MAX;

        glm::mat4 InvViewProjectionZO{ 1.0f };
        glm::vec3 CameraPos{ 0.0f };
        glm::vec3 CameraForward{ 0.0f, 0.0f, -1.0f };
        glm::vec3 SunDir{ 0.45f, 0.85f, 0.25f };
        float TimeSeconds = 0.0f;
        float NearPlane = 0.1f;
        float FarPlane = 1000.0f;
        bool IsVisBufferActive = false;
        uint32_t InternalWidth = 1u;
        uint32_t InternalHeight = 1u;
        uint32_t OutputWidth = 1u;
        uint32_t OutputHeight = 1u;
    };

    struct PostProcessLocationTargets {
        // Mode A (InPlace): reads/writes MainTex (with PingTex as scratch), ending in MainTex.
        // Mode B (Output): reads SourceTex, writes OutNative/OutRTV/OutRes (using PingTex/Ping2Tex if >= 2 passes).
        bool InPlaceMode = true;
        RHI::RHITexture* MainTex = nullptr;
        RenderGraph::Resource MainRes = UINT32_MAX;
        nri::Texture* MainNative = nullptr;
        nri::Descriptor* MainRTV = nullptr;
        nri::Format TargetFormat = nri::Format::RGBA16_SFLOAT;
        uint32_t Width = 1u;
        uint32_t Height = 1u;

        RHI::RHITexture* SourceTex = nullptr;
        RenderGraph::Resource SourceRes = UINT32_MAX;

        RHI::RHITexture* PingTex = nullptr;
        RenderGraph::Resource PingRes = UINT32_MAX;
        RHI::RHITexture* Ping2Tex = nullptr;
        RenderGraph::Resource Ping2Res = UINT32_MAX;
    };

    class PostProcessMaterialExecutor final {
    public:
        PostProcessMaterialExecutor() = default;
        ~PostProcessMaterialExecutor() { Shutdown(); }

        PostProcessMaterialExecutor(const PostProcessMaterialExecutor&) = delete;
        PostProcessMaterialExecutor& operator=(const PostProcessMaterialExecutor&) = delete;

        bool Init(RHI::RHIDevice& device);
        void Shutdown();
        bool IsInitialized() const noexcept { return m_Initialized; }

        void RegisterMaterialGraph(const std::string& virtualPath, const MaterialGraphDocument& document);
        void UnregisterMaterialGraph(const std::string& virtualPath);
        void ClearMaterialGraphs();

        void BuildFramePlan(const RenderWorld& world,
                            bool isVisibilityRoute,
                            bool hasScreenNormal,
                            bool hasVelocity,
                            bool hasCustomDepth,
                            PostProcessMaterialPlan& outPlan);

        void BeginFrame();

        void DeclareLocation(RenderGraph& graph,
                             PostProcessInjectionLocation location,
                             const std::vector<PostProcessResolvedPass>& passes,
                             const PostProcessLocationTargets& targets,
                             const PostProcessMaterialSceneContext& sceneCtx);

        bool PrepareLocation(const RenderPassContext& context,
                             PassRecorder& recorder,
                             PostProcessInjectionLocation location,
                             const std::vector<PostProcessResolvedPass>& passes,
                             const PostProcessLocationTargets& targets,
                             const PostProcessMaterialSceneContext& sceneCtx);

        bool RecordLocation(RHI::RHICommandBuffer& commands,
                            PassRecorder& recorder,
                            PostProcessInjectionLocation location,
                            const std::vector<PostProcessResolvedPass>& passes,
                            const PostProcessLocationTargets& targets,
                            const PostProcessMaterialSceneContext& sceneCtx,
                            uint32_t& drawCallCount);

        RHI::RHITexture* EnsureFallbackInternalPing(uint32_t width, uint32_t height, RHI::RHITextureFormat format);
        RHI::RHITexture* EnsureFallbackOutputPing0(uint32_t width, uint32_t height, RHI::RHITextureFormat format);
        RHI::RHITexture* EnsureFallbackOutputPing1(uint32_t width, uint32_t height, RHI::RHITextureFormat format);

    private:
        struct alignas(16) PushConstantsGPU {
            uint32_t BlendWeightBits = 0u;
            uint32_t LocationIndex = 0u;
            uint32_t Flags = 0u;
            uint32_t Reserved = 0u;
        };

        struct alignas(16) FrameConstantsGPU {
            glm::vec4 InternalSizeAndInvSize{ 1.0f };
            glm::vec4 OutputSizeAndInvSize{ 1.0f };
            glm::vec4 TargetSizeAndInvSize{ 1.0f };
            glm::vec4 CameraPosAndTime{ 0.0f };
            glm::vec4 CameraForwardAndNear{ 0.0f };
            glm::vec4 SunDirAndFar{ 0.0f };
            glm::vec4 ProjParams{ 0.1f, 1000.0f, 1.0f, 0.0f };
            glm::mat4 InvViewProjection{ 1.0f };
            glm::uvec4 AvailableMaskAndMeta{ 0u };
        };

        struct CachedProgram {
            uint64_t Epoch = 0ull;
            std::shared_ptr<const CompiledMaterialGraphProgram> Program;
            RHI::RHIAutoPipelineLayout AutoLayout;
            RHI::RHIPipelineLayout PipelineLayout;
            std::unordered_map<uint32_t, RHI::RHIResourceRef<nri::Pipeline>> PipelinesByFormat;
        };

        struct PreparedDrawData {
            std::string PassName;
            nri::Pipeline* Pipeline = nullptr;
            const RHI::RHIPipelineLayout* Layout = nullptr;
            RHI::RHIDescriptorPool* Pool = nullptr;
            nri::DescriptorSet* Set0 = nullptr;
            nri::DescriptorSet* Set1 = nullptr;
            uint32_t Set0Index = 0u;
            uint32_t Set1Index = 1u;
            RHI::RHITexture* Input0Tex = nullptr;
            nri::Texture* DstNative = nullptr;
            nri::Descriptor* DstRTV = nullptr;
            bool IsCopyPass = false;
            nri::Texture* CopySrcNative = nullptr;
            nri::Texture* CopyDstNative = nullptr;
            uint32_t Width = 1u;
            uint32_t Height = 1u;
            PushConstantsGPU Push{};
            FrameConstantsGPU FrameCB{};
        };

        CachedProgram* ResolveOrCompileProgram(const std::string& path);
        nri::Pipeline* GetOrCreatePipeline(CachedProgram& cached, nri::Format format);
        bool PopulateParameterBuffer(const CompiledMaterialGraphProgram& program, RHI::RHIBuffer& buffer);
        void ResetFramePoolsIfIdle();

        RHI::RHIDevice* m_Device = nullptr;
        bool m_Initialized = false;
        uint64_t m_DeviceEpoch = 0ull;

        std::mutex m_RegistryMutex;
        std::unordered_map<std::string, MaterialGraphDocument> m_InlineGraphs;
        std::unordered_map<std::string, std::unique_ptr<CachedProgram>> m_ProgramCache;

        RHI::RHISampler m_LinearClampSampler;
        RHI::RHISampler m_PointClampSampler;
        RHI::RHITexture m_FallbackRGBA16F;
        RHI::RHITexture m_FallbackR32F;
        RHI::RHITexture m_FallbackRG16F;
        RHI::RHITexture m_FallbackR8UInt;
        RHI::RHITexture m_FallbackWhiteRGBA8;

        RHI::RHITexture m_FallbackInternalPing;
        RHI::RHITexture m_FallbackOutputPing0;
        RHI::RHITexture m_FallbackOutputPing1;

        static constexpr uint32_t kPoolSlots = 3u;
        std::array<RHI::RHIDescriptorPool, kPoolSlots> m_DescriptorPools;
        uint32_t m_CurrentPoolSlot = 0u;

        std::unordered_map<std::string, PreparedDrawData> m_PreparedDraws;
        std::unordered_map<std::string, std::string> m_PreparedCopyPassNames;
    };

    struct PostProcessBeforeTranslucencyBinding {
        PostProcessMaterialExecutor* Executor = nullptr;
        const PostProcessMaterialPlan* Plan = nullptr;
        PostProcessLocationTargets Targets{};
        PostProcessMaterialSceneContext SceneContext{};
        uint32_t* DrawCallCount = nullptr;
    };

    class PostProcessBeforeTranslucencyPass final : public IRenderPass {
    public:
        PostProcessBeforeTranslucencyPass() = default;
        ~PostProcessBeforeTranslucencyPass() override = default;

        void SetFrameInputs(const PostProcessBeforeTranslucencyBinding& binding) { m_Frame = binding; }
        void ClearFrameInputs() { m_Frame.reset(); }

        const char* GetName() const override { return "PostProcessBeforeTranslucencyPass"; }
        RenderPassResult Configure(const RenderPassContext& context) override;
        void Declare(RenderGraph& graph) override;
        RenderPassResult Prepare(const RenderPassContext& context) override;
        RenderPassResult Record(const RenderPassContext& context) override;
        void Finalize(const RenderPassContext& context, const RenderPassResult& result) override;

    private:
        std::optional<PostProcessBeforeTranslucencyBinding> m_Frame;
        PassRecorder m_Recorder;
    };

} // namespace Kite::Passes
