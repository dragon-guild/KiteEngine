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

#include "PostProcessPassInternal.hpp"

namespace Kite::Passes {
    using namespace RHI;

    bool PostProcessPass::InitSeparateTranslucencyComposite(const RHIDevice& device) {
        std::filesystem::path shaderPath;
        std::string shaderSource;
        if (!LoadSceneShaderSource("SeparateTranslucencyComposite.hlsl", shaderPath, shaderSource,
                                   "PostProcessPass::SeparateTranslucencyComposite")) {
            return false;
        }
        if (!CompileSceneShaderEntry(device, shaderSource, shaderPath, "VSMain", RHIShaderStage::Vertex,
                m_SepTransVertexShader, "PostProcessPass SepTrans VS") ||
            !CompileSceneShaderEntry(device, shaderSource, shaderPath, "PSMain", RHIShaderStage::Fragment,
                m_SepTransPixelShader, "PostProcessPass SepTrans PS")) {
            return false;
        }

        nri::DescriptorRangeDesc ranges[2]{};
        ranges[0].baseRegisterIndex = 0;
        ranges[0].descriptorNum = 1; // t0: SeparateTranslucency
        ranges[0].descriptorType = nri::DescriptorType::TEXTURE;
        ranges[0].shaderStages = nri::StageBits::FRAGMENT_SHADER;
        ranges[0].flags = nri::DescriptorRangeBits::PARTIALLY_BOUND | nri::DescriptorRangeBits::ALLOW_UPDATE_AFTER_SET;
        ranges[1].baseRegisterIndex = 0;
        ranges[1].descriptorNum = 1; // s0: LinearClamp
        ranges[1].descriptorType = nri::DescriptorType::SAMPLER;
        ranges[1].shaderStages = nri::StageBits::FRAGMENT_SHADER;
        ranges[1].flags = nri::DescriptorRangeBits::PARTIALLY_BOUND;

        nri::DescriptorSetDesc descSet{};
        descSet.registerSpace = 1;
        descSet.ranges = ranges;
        descSet.rangeNum = 2;
        descSet.flags = nri::DescriptorSetBits::ALLOW_UPDATE_AFTER_SET;

        nri::PipelineLayoutDesc layoutDesc{};
        layoutDesc.rootRegisterSpace = 0;
        layoutDesc.descriptorSets = &descSet;
        layoutDesc.descriptorSetNum = 1;
        layoutDesc.shaderStages = nri::StageBits::VERTEX_SHADER | nri::StageBits::FRAGMENT_SHADER;
        if (!m_SepTransPipelineLayout.Init(layoutDesc)) {
            return false;
        }

        m_SepTransPipelineSDR = GetOrCreateSeparateTranslucencyCompositePipeline(nri::Format::RGBA8_UNORM);
        m_SepTransPipelineHDR = GetOrCreateSeparateTranslucencyCompositePipeline(nri::Format::RGBA16_SFLOAT);
        if (!m_SepTransPipelineSDR || !m_SepTransPipelineHDR) {
            return false;
        }

        if (!m_SepTransLinearSampler.Init(RHISamplerDesc::Bilinear(RHIAddressMode::ClampToEdge))) {
            KITE_CORE_WARN("PostProcessPass: Failed to initialize SeparateTranslucency linear sampler.");
            return false;
        }

        RHIDescriptorRingDesc ringDesc{};
        ringDesc.PoolDesc = RHIDescriptorPoolDesc::Tier2Bindless(64, 16);
        ringDesc.PoolDesc.Flags = nri::DescriptorPoolBits::ALLOW_UPDATE_AFTER_SET;
        ringDesc.MinSlots = 3;
        ringDesc.MaxSlots = 8;
        ringDesc.DebugName = "SepTransCompositeDescriptorRing";
        return m_SepTransDescriptorRing.Init(ringDesc, [this](RHIDescriptorPool& pool, std::vector<nri::DescriptorSet*>& sets) {
            auto* set = pool.AllocateDescriptorSet(m_SepTransPipelineLayout, 0);
            if (!set || !pool.UpdateSampler(set, 1, 0, m_SepTransLinearSampler.GetNative())) {
                return false;
            }
            sets.push_back(set);
            return true;
        });
    }

    void PostProcessPass::ShutdownSeparateTranslucencyComposite() {
        m_SepTransPipelineSDR = nullptr;
        m_SepTransPipelineHDR = nullptr;
        m_SepTransPipelineLayout.Shutdown();
        m_SepTransDescriptorRing.Shutdown();
        m_SepTransLinearSampler.Shutdown();
        m_FallbackSepTransTarget.Shutdown();
        m_SepTransVertexShader = {};
        m_SepTransPixelShader = {};
    }

    nri::Pipeline* PostProcessPass::GetOrCreateSeparateTranslucencyCompositePipeline(nri::Format colorFormat) {
        if (colorFormat == nri::Format::RGBA8_UNORM && m_SepTransPipelineSDR) return m_SepTransPipelineSDR;
        if (colorFormat == nri::Format::RGBA16_SFLOAT && m_SepTransPipelineHDR) return m_SepTransPipelineHDR;
        if (!m_SepTransPipelineLayout.IsValid() || !m_SepTransVertexShader.IsValid() || !m_SepTransPixelShader.IsValid()) {
            return nullptr;
        }
        auto gfxDesc = BuildFullscreenGraphicsPipelineDesc(
            &m_SepTransPipelineLayout, m_SepTransVertexShader, m_SepTransPixelShader, colorFormat,
            RHIBlendAttachmentDesc::SeparateTranslucencyComposite());
        return RHIPipelineCache::Get().GetOrCreateGraphicsPipeline(gfxDesc);
    }

    RHITexture* PostProcessPass::EnsureFallbackSeparateTranslucencyTarget(uint32_t width, uint32_t height) {
        const uint32_t safeW = (std::max)(1u, width);
        const uint32_t safeH = (std::max)(1u, height);
        const uint64_t epoch = RHIDevice::Get().GetEpoch();
        if (!m_FallbackSepTransTarget.IsValid() ||
            m_FallbackSepTransTarget.GetWidth() != safeW ||
            m_FallbackSepTransTarget.GetHeight() != safeH ||
            m_FallbackSepTransTarget.GetHandle().Epoch != epoch) {
            m_FallbackSepTransTarget.Shutdown();
            auto desc = RHITextureDesc::RenderTarget2D(
                safeW, safeH, RHITextureFormat::RGBA16_FLOAT, "PostProcess_FallbackSeparateTranslucency");
            if (!m_FallbackSepTransTarget.Init(desc)) {
                return nullptr;
            }
        }
        return &m_FallbackSepTransTarget;
    }

    bool PostProcessPass::RecordSeparateTranslucencyComposite(
        RHICommandBuffer& commands,
        RHITexture* separateTex,
        RHITexture* dofOutputTarget,
        const std::function<bool(std::string_view)>& beginPass,
        const std::function<void(const nri::RenderingDesc&)>& beginRendering,
        const std::function<void()>& endRendering,
        const std::function<bool(uint32_t, nri::DescriptorSet*)>& bindDescriptorSet) {
        if (!IsSeparateTranslucencyReady() || !separateTex || !separateTex->GetSRV() ||
            !dofOutputTarget || !dofOutputTarget->GetRTV() ||
            !m_SepTransDescriptorRing.EnsureIdleSlot(false)) {
            return false;
        }
        if (!beginPass("SeparateTranslucencyComposite")) {
            return false;
        }
        auto* pool = m_SepTransDescriptorRing.GetActivePool();
        auto* set = m_SepTransDescriptorRing.GetActiveSet(0);
        if (!pool || !pool->IsValid() || !set ||
            !pool->UpdateTexture(set, 0, 0, separateTex->GetSRV()) ||
            !pool->UpdateSampler(set, 1, 0, m_SepTransLinearSampler.GetNative())) {
            return false;
        }
        nri::Pipeline* pipe = GetOrCreateSeparateTranslucencyCompositePipeline(
            ToNRIFormat(dofOutputTarget->GetFormat()));
        if (!pipe) {
            return false;
        }
        const uint32_t outW = (std::max)(1u, dofOutputTarget->GetWidth());
        const uint32_t outH = (std::max)(1u, dofOutputTarget->GetHeight());
        nri::AttachmentDesc attach{};
        attach.descriptor = dofOutputTarget->GetRTV();
        attach.loadOp = nri::LoadOp::LOAD;
        attach.storeOp = nri::StoreOp::STORE;
        nri::RenderingDesc renderDesc{};
        renderDesc.colors = &attach;
        renderDesc.colorNum = 1;
        beginRendering(renderDesc);
        commands.SetViewport({0.0f, 0.0f, static_cast<float>(outW), static_cast<float>(outH), 0.0f, 1.0f});
        commands.SetScissor({0, 0, static_cast<nri::Dim_t>(outW), static_cast<nri::Dim_t>(outH)});
        commands.SetPipeline(pipe);
        commands.SetPipelineLayout(nri::BindPoint::GRAPHICS, m_SepTransPipelineLayout);
        pool->Bind(commands.GetNative());
        if (!bindDescriptorSet(0u, set)) {
            endRendering();
            return false;
        }
        commands.Draw(3, 1, 0, 0);
        endRendering();
        return true;
    }
}
