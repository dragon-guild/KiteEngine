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

#include "VFXFluid2DPass.hpp"
#include "PassShaderUtils.hpp"
#include <Kite/RHI/RHIBarrier.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <algorithm>
#include <array>

namespace Kite::Passes {
    using namespace Kite::RHI;

    bool VFXFluid2DPass::Init(RHIDevice& device) {
        if (m_Initialized) return true;
        m_Device = &device;

        std::filesystem::path shaderPath;
        std::string shaderSource;
        if (!LoadSceneShaderSource("VFXFluid2DCS.hlsl", shaderPath, shaderSource, "VFXFluid2DPass")) {
            Shutdown();
            return false;
        }

        auto compileEntry = [&](const char* entry, RHIShaderBytecode& out) -> bool {
            return CompileSceneShaderEntry(device, shaderSource, shaderPath, entry,
                                           RHIShaderStage::Compute, out, "VFXFluid2DPass");
        };
        if (!compileEntry("CSFluidSplat", m_SplatCS) ||
            !compileEntry("CSFluidVorticity", m_VorticityCS) ||
            !compileEntry("CSFluidDivergence", m_DivergenceCS) ||
            !compileEntry("CSFluidJacobiPressure", m_JacobiCS) ||
            !compileEntry("CSFluidSubtractGradient", m_SubGradCS) ||
            !compileEntry("CSFluidAdvect", m_AdvectCS)) {
            Shutdown();
            return false;
        }

        // Root layout: 1 root CBV (b0, space0) + 1 descriptor set (space1: t0..t3, u4..u6, s0)
        // Individual single-slot ranges avoid HLSL/SPIR-V binding aliasing & array mismatches.
        // Total = 2 + 1 = 3 DWORDs (<< 64 DWORD budget)
        nri::RootDescriptorDesc cbvRoot{};
        cbvRoot.registerIndex = 0u;
        cbvRoot.descriptorType = nri::DescriptorType::CONSTANT_BUFFER;
        cbvRoot.shaderStages = nri::StageBits::COMPUTE_SHADER;

        nri::DescriptorRangeDesc ranges[8]{};
        for (uint32_t i = 0; i < 4u; ++i) {
            ranges[i].baseRegisterIndex = i;
            ranges[i].descriptorNum = 1u;
            ranges[i].descriptorType = nri::DescriptorType::TEXTURE;
            ranges[i].shaderStages = nri::StageBits::COMPUTE_SHADER;
        }
        for (uint32_t i = 0; i < 3u; ++i) {
            ranges[4u + i].baseRegisterIndex = 4u + i;
            ranges[4u + i].descriptorNum = 1u;
            ranges[4u + i].descriptorType = nri::DescriptorType::STORAGE_TEXTURE;
            ranges[4u + i].shaderStages = nri::StageBits::COMPUTE_SHADER;
        }
        ranges[7].baseRegisterIndex = 0u;
        ranges[7].descriptorNum = 1u;
        ranges[7].descriptorType = nri::DescriptorType::SAMPLER;
        ranges[7].shaderStages = nri::StageBits::COMPUTE_SHADER;

        nri::DescriptorSetDesc setDesc{};
        setDesc.registerSpace = 1u;
        setDesc.ranges = ranges;
        setDesc.rangeNum = 8u;

        nri::PipelineLayoutDesc layoutDesc{};
        layoutDesc.rootRegisterSpace = 0u;
        layoutDesc.rootDescriptors = &cbvRoot;
        layoutDesc.rootDescriptorNum = 1u;
        layoutDesc.descriptorSets = &setDesc;
        layoutDesc.descriptorSetNum = 1u;
        layoutDesc.shaderStages = nri::StageBits::COMPUTE_SHADER;
        m_RootDwords = 3u;

        if (!m_Layout.Init(layoutDesc)) {
            Shutdown();
            return false;
        }

        auto makePipe = [&](const RHIShaderBytecode& bc) -> nri::Pipeline* {
            RHIComputePipelineDesc pd{};
            pd.Layout = &m_Layout;
            pd.ComputeShader = bc;
            return RHIPipelineCache::Get().GetOrCreateComputePipeline(pd);
        };
        m_SplatPipe = makePipe(m_SplatCS);
        m_VorticityPipe = makePipe(m_VorticityCS);
        m_DivergencePipe = makePipe(m_DivergenceCS);
        m_JacobiPipe = makePipe(m_JacobiCS);
        m_SubGradPipe = makePipe(m_SubGradCS);
        m_AdvectPipe = makePipe(m_AdvectCS);
        if (!m_SplatPipe || !m_VorticityPipe || !m_DivergencePipe ||
            !m_JacobiPipe || !m_SubGradPipe || !m_AdvectPipe) {
            Shutdown();
            return false;
        }

        if (!m_ConstantsCB.Init(RHIBufferDesc::Constant(sizeof(FluidCB), RHIMemoryLocation::HostUpload, "VFXFluid2D_CB"))) {
            Shutdown();
            return false;
        }
        RHISamplerDesc sDesc{};
        sDesc.MinFilter = RHIFilter::Linear;
        sDesc.MagFilter = RHIFilter::Linear;
        sDesc.AddressU = RHIAddressMode::ClampToEdge;
        sDesc.AddressV = RHIAddressMode::ClampToEdge;
        sDesc.AddressW = RHIAddressMode::ClampToEdge;
        if (!m_LinearClamp.Init(sDesc)) {
            Shutdown();
            return false;
        }

        RHIDescriptorPoolDesc poolDesc{};
        poolDesc.MaxDescriptorSets = 32u;
        poolDesc.MaxTextures = 128u;
        poolDesc.MaxStorageTextures = 96u;
        poolDesc.MaxSamplers = 32u;
        if (!m_DescPool.Init(poolDesc)) {
            Shutdown();
            return false;
        }
        for (uint32_t i = 0; i < 16u; ++i) {
            m_Sets[i] = m_DescPool.AllocateDescriptorSet(m_Layout, 0u);
            if (!m_Sets[i]) {
                Shutdown();
                return false;
            }
        }

        // Lazy allocation: ZERO VRAM until RecordStep() is invoked with Enabled == true!
        m_Initialized = true;
        return true;
    }

    void VFXFluid2DPass::ReleaseTargets() {
        for (int i = 0; i < 2; ++i) {
            m_VelTex[i].Shutdown();
            m_DensityTex[i].Shutdown();
            m_PressureTex[i].Shutdown();
        }
        m_DivergenceTex.Shutdown();
        m_CurlTex.Shutdown();
        m_AllocatedResolution = 0u;
        m_AllocatedVramBytes = 0ull;
        m_VelParity = 0u;
    }

    void VFXFluid2DPass::Shutdown() {
        ReleaseTargets();
        m_DescPool.Shutdown();
        for (auto& s : m_Sets) s = nullptr;
        m_LinearClamp.Shutdown();
        m_ConstantsCB.Shutdown();
        m_Layout.Shutdown();
        m_SplatPipe = nullptr;
        m_VorticityPipe = nullptr;
        m_DivergencePipe = nullptr;
        m_JacobiPipe = nullptr;
        m_SubGradPipe = nullptr;
        m_AdvectPipe = nullptr;
        m_Initialized = false;
        m_Device = nullptr;
    }

    bool VFXFluid2DPass::EnsureTargets(uint32_t resolution) {
        const uint32_t clamped = (resolution >= 256u) ? 256u : 128u;
        if (m_AllocatedResolution == clamped) return true;
        ReleaseTargets();

        auto makeTex = [&](RHITexture& tex, RHITextureFormat fmt, const char* name, uint32_t bpp) -> bool {
            RHITextureDesc desc = RHITextureDesc::StorageTexture2D(clamped, clamped, fmt, name);
            desc.Usage = desc.Usage | RHITextureUsage::ShaderResource | RHITextureUsage::Storage;
            if (!tex.Init(desc)) return false;
            m_AllocatedVramBytes += static_cast<uint64_t>(clamped) * clamped * bpp;
            return true;
        };

        if (!makeTex(m_VelTex[0], RHITextureFormat::RGBA16_FLOAT, "VFXFluid2D_VelA", 8u) ||
            !makeTex(m_VelTex[1], RHITextureFormat::RGBA16_FLOAT, "VFXFluid2D_VelB", 8u) ||
            !makeTex(m_DensityTex[0], RHITextureFormat::RGBA16_FLOAT, "VFXFluid2D_DensA", 8u) ||
            !makeTex(m_DensityTex[1], RHITextureFormat::RGBA16_FLOAT, "VFXFluid2D_DensB", 8u) ||
            !makeTex(m_PressureTex[0], RHITextureFormat::R32_FLOAT, "VFXFluid2D_PressA", 4u) ||
            !makeTex(m_PressureTex[1], RHITextureFormat::R32_FLOAT, "VFXFluid2D_PressB", 4u) ||
            !makeTex(m_DivergenceTex, RHITextureFormat::R32_FLOAT, "VFXFluid2D_Div", 4u) ||
            !makeTex(m_CurlTex, RHITextureFormat::R32_FLOAT, "VFXFluid2D_Curl", 4u)) {
            ReleaseTargets();
            return false;
        }
        m_AllocatedResolution = clamped;
        return true;
    }

    bool VFXFluid2DPass::BindAndDispatch(RHICommandBuffer& cmd,
                                         nri::Pipeline* pipeline,
                                         nri::Descriptor* srcVel,
                                         nri::Descriptor* srcDens,
                                         nri::Descriptor* srcScA,
                                         nri::Descriptor* srcScB,
                                         nri::Descriptor* dstVel,
                                         nri::Descriptor* dstDens,
                                         nri::Descriptor* dstSc,
                                         nri::DescriptorSet* set,
                                         uint32_t groupsX,
                                         uint32_t groupsY) {
        if (!set || !pipeline) return false;
        if (!m_DescPool.UpdateTexture(set, 0u, 0u, srcVel) ||
            !m_DescPool.UpdateTexture(set, 1u, 0u, srcDens) ||
            !m_DescPool.UpdateTexture(set, 2u, 0u, srcScA) ||
            !m_DescPool.UpdateTexture(set, 3u, 0u, srcScB) ||
            !m_DescPool.UpdateStorageTexture(set, 4u, 0u, dstVel) ||
            !m_DescPool.UpdateStorageTexture(set, 5u, 0u, dstDens) ||
            !m_DescPool.UpdateStorageTexture(set, 6u, 0u, dstSc) ||
            !m_DescPool.UpdateSampler(set, 7u, 0u, m_LinearClamp.GetNative())) {
            return false;
        }
        cmd.SetPipeline(pipeline);
        cmd.SetDescriptorSet(nri::BindPoint::COMPUTE, 0u, set);
        cmd.Dispatch(groupsX, groupsY, 1u);
        return true;
    }

    bool VFXFluid2DPass::RecordStep(RHICommandBuffer& cmd, const VFXFluid2DStepParams& params) {
        if (!m_Initialized || !params.Enabled) return false;
        if (!EnsureTargets(params.Resolution)) return false;

        const uint32_t res = m_AllocatedResolution;
        const uint32_t gx = (res + 7u) / 8u;
        const uint32_t gy = (res + 7u) / 8u;

        FluidCB cb{};
        cb.GridAndDt = {static_cast<float>(res), static_cast<float>(res), 1.0f / static_cast<float>(res), 1.0f / static_cast<float>(res)};
        cb.SimParams = {std::clamp(params.DeltaTime, 1e-4f, 0.05f), std::clamp(params.Dissipation, 0.5f, 1.0f), params.Vorticity, 0.99f};
        cb.SplatPosAndRad = {params.SplatUV.x, params.SplatUV.y, params.SplatRadius, params.HasSplat ? 1.0f : 0.0f};
        cb.SplatForceCol = {params.SplatForce.x, params.SplatForce.y, params.SplatDensity, 0.0f};
        if (!m_ConstantsCB.UpdateData(&cb, sizeof(cb))) return false;

        m_DescPool.Bind(cmd.GetNative());
        cmd.SetPipelineLayout(nri::BindPoint::COMPUTE, m_Layout);
        cmd.SetRootDescriptor(0u, m_ConstantsCB.GetCBV(), 0u, nri::BindPoint::COMPUTE);

        uint32_t setIdx = 0u;
        uint32_t vSrc = m_VelParity;
        uint32_t vDst = 1u - vSrc;

        auto barrierCompute = [&]() {
            RHIBarrierGroup bg;
            bg.AddGlobal(RHIAccess::ShaderResourceStorage, RHIAccess::ShaderResourceStorage | RHIAccess::ShaderResourceRead,
                         RHIPipelineStage::ComputeShader, RHIPipelineStage::ComputeShader);
            cmd.PipelineBarrier(bg);
        };

        // Transition working textures into known layouts (SRV read / UAV write) without SRV/UAV aliasing
        {
            RHIBarrierGroup bInit;
            auto toUav = [&](RHITexture& t) {
                bInit.AddTexture(t.GetNative(), RHIResourceLayout::Undefined, RHIResourceLayout::ShaderResourceStorage);
            };
            auto toSrv = [&](RHITexture& t) {
                bInit.AddTexture(t.GetNative(), RHIResourceLayout::Undefined, RHIResourceLayout::ShaderResource);
            };
            toSrv(m_VelTex[vSrc]);
            toSrv(m_DensityTex[vSrc]);
            toUav(m_VelTex[vDst]);
            toUav(m_DensityTex[vDst]);
            toSrv(m_PressureTex[0]);
            toUav(m_PressureTex[1]);
            toSrv(m_DivergenceTex);
            toUav(m_CurlTex);
            cmd.PipelineBarrier(bInit);
        }

        auto transitionPair = [&](RHITexture& toSrvTex, RHITexture& toUavTex) {
            RHIBarrierGroup bg;
            bg.AddTexture(toSrvTex.GetNative(), RHIResourceLayout::ShaderResourceStorage, RHIResourceLayout::ShaderResource);
            bg.AddTexture(toUavTex.GetNative(), RHIResourceLayout::ShaderResource, RHIResourceLayout::ShaderResourceStorage);
            cmd.PipelineBarrier(bg);
        };

        // 1. Splat
        if (!BindAndDispatch(cmd, m_SplatPipe,
                m_VelTex[vSrc].GetSRV(), m_DensityTex[vSrc].GetSRV(), m_PressureTex[0].GetSRV(), m_DivergenceTex.GetSRV(),
                m_VelTex[vDst].GetUAV(), m_DensityTex[vDst].GetUAV(), m_CurlTex.GetUAV(), m_Sets[setIdx++], gx, gy)) {
            return false;
        }
        std::swap(vSrc, vDst);
        {
            RHIBarrierGroup bg;
            bg.AddTexture(m_VelTex[vSrc].GetNative(), RHIResourceLayout::ShaderResourceStorage, RHIResourceLayout::ShaderResource);
            bg.AddTexture(m_VelTex[vDst].GetNative(), RHIResourceLayout::ShaderResource, RHIResourceLayout::ShaderResourceStorage);
            bg.AddTexture(m_DensityTex[vSrc].GetNative(), RHIResourceLayout::ShaderResourceStorage, RHIResourceLayout::ShaderResource);
            bg.AddTexture(m_DensityTex[vDst].GetNative(), RHIResourceLayout::ShaderResource, RHIResourceLayout::ShaderResourceStorage);
            bg.AddTexture(m_CurlTex.GetNative(), RHIResourceLayout::ShaderResourceStorage, RHIResourceLayout::ShaderResource);
            cmd.PipelineBarrier(bg);
        }

        // 2. Vorticity confinement (reads Curl SRV, writes Pressure[1] UAV)
        if (!BindAndDispatch(cmd, m_VorticityPipe,
                m_VelTex[vSrc].GetSRV(), m_DensityTex[vSrc].GetSRV(), m_CurlTex.GetSRV(), m_DivergenceTex.GetSRV(),
                m_VelTex[vDst].GetUAV(), m_DensityTex[vDst].GetUAV(), m_PressureTex[1].GetUAV(), m_Sets[setIdx++], gx, gy)) {
            return false;
        }
        std::swap(vSrc, vDst);
        {
            RHIBarrierGroup bg;
            bg.AddTexture(m_VelTex[vSrc].GetNative(), RHIResourceLayout::ShaderResourceStorage, RHIResourceLayout::ShaderResource);
            bg.AddTexture(m_VelTex[vDst].GetNative(), RHIResourceLayout::ShaderResource, RHIResourceLayout::ShaderResourceStorage);
            bg.AddTexture(m_DensityTex[vSrc].GetNative(), RHIResourceLayout::ShaderResourceStorage, RHIResourceLayout::ShaderResource);
            bg.AddTexture(m_DensityTex[vDst].GetNative(), RHIResourceLayout::ShaderResource, RHIResourceLayout::ShaderResourceStorage);
            bg.AddTexture(m_DivergenceTex.GetNative(), RHIResourceLayout::ShaderResource, RHIResourceLayout::ShaderResourceStorage);
            cmd.PipelineBarrier(bg);
        }

        // 3. Divergence
        if (!BindAndDispatch(cmd, m_DivergencePipe,
                m_VelTex[vSrc].GetSRV(), m_DensityTex[vSrc].GetSRV(), m_PressureTex[0].GetSRV(), m_CurlTex.GetSRV(),
                m_VelTex[vDst].GetUAV(), m_DensityTex[vDst].GetUAV(), m_DivergenceTex.GetUAV(), m_Sets[setIdx++], gx, gy)) {
            return false;
        }
        transitionPair(m_DivergenceTex, m_PressureTex[1]);

        // 4. Jacobi pressure projection (8 iterations)
        uint32_t pSrc = 0u, pDst = 1u;
        for (int iter = 0; iter < 8; ++iter) {
            if (!BindAndDispatch(cmd, m_JacobiPipe,
                    m_VelTex[vSrc].GetSRV(), m_DensityTex[vSrc].GetSRV(), m_PressureTex[pSrc].GetSRV(), m_DivergenceTex.GetSRV(),
                    m_VelTex[vDst].GetUAV(), m_DensityTex[vDst].GetUAV(), m_PressureTex[pDst].GetUAV(), m_Sets[setIdx++], gx, gy)) {
                return false;
            }
            std::swap(pSrc, pDst);
            transitionPair(m_PressureTex[pSrc], m_PressureTex[pDst]);
        }

        // 5. Subtract pressure gradient
        if (!BindAndDispatch(cmd, m_SubGradPipe,
                m_VelTex[vSrc].GetSRV(), m_DensityTex[vSrc].GetSRV(), m_PressureTex[pSrc].GetSRV(), m_DivergenceTex.GetSRV(),
                m_VelTex[vDst].GetUAV(), m_DensityTex[vDst].GetUAV(), m_PressureTex[pDst].GetUAV(), m_Sets[setIdx++], gx, gy)) {
            return false;
        }
        std::swap(vSrc, vDst);
        {
            RHIBarrierGroup bg;
            bg.AddTexture(m_VelTex[vSrc].GetNative(), RHIResourceLayout::ShaderResourceStorage, RHIResourceLayout::ShaderResource);
            bg.AddTexture(m_VelTex[vDst].GetNative(), RHIResourceLayout::ShaderResource, RHIResourceLayout::ShaderResourceStorage);
            bg.AddTexture(m_DensityTex[vSrc].GetNative(), RHIResourceLayout::ShaderResourceStorage, RHIResourceLayout::ShaderResource);
            bg.AddTexture(m_DensityTex[vDst].GetNative(), RHIResourceLayout::ShaderResource, RHIResourceLayout::ShaderResourceStorage);
            cmd.PipelineBarrier(bg);
        }

        // 6. Semi-Lagrangian advection (reads Pressure[pSrc], Div; writes Pressure[pDst] scratch)
        if (!BindAndDispatch(cmd, m_AdvectPipe,
                m_VelTex[vSrc].GetSRV(), m_DensityTex[vSrc].GetSRV(), m_PressureTex[pSrc].GetSRV(), m_DivergenceTex.GetSRV(),
                m_VelTex[vDst].GetUAV(), m_DensityTex[vDst].GetUAV(), m_PressureTex[pDst].GetUAV(), m_Sets[setIdx++], gx, gy)) {
            return false;
        }
        std::swap(vSrc, vDst);

        // Transition outputs to SRV for downstream VFX simulation sampling
        {
            RHIBarrierGroup bOut;
            bOut.AddTexture(m_VelTex[vSrc].GetNative(), RHIResourceLayout::ShaderResourceStorage, RHIResourceLayout::ShaderResource);
            bOut.AddTexture(m_DensityTex[vSrc].GetNative(), RHIResourceLayout::ShaderResourceStorage, RHIResourceLayout::ShaderResource);
            bOut.AddTexture(m_DivergenceTex.GetNative(), RHIResourceLayout::ShaderResource, RHIResourceLayout::ShaderResource);
            cmd.PipelineBarrier(bOut);
        }
        (void)barrierCompute;

        m_VelParity = vSrc;
        return true;
    }

} // namespace Kite::Passes
