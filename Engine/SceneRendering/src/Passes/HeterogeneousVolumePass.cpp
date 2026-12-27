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

#include "HeterogeneousVolumePass.hpp"
#include "PassShaderUtils.hpp"
#include <Kite/RHI/RHIBarrier.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <algorithm>
#include <cstring>
#include <vector>

namespace Kite::Passes {
namespace {

    uint16_t FloatToHalf(float value) {
        uint32_t f = 0u;
        std::memcpy(&f, &value, sizeof(float));
        const uint32_t sign = (f >> 16u) & 0x8000u;
        int32_t exp = static_cast<int32_t>((f >> 23u) & 0xFFu) - 127 + 15;
        uint32_t mant = f & 0x7FFFFFu;
        if (exp <= 0) {
            if (exp < -10) return static_cast<uint16_t>(sign);
            mant = (mant | 0x800000u) >> (1 - exp);
            return static_cast<uint16_t>(sign | (mant >> 13u));
        }
        if (exp >= 31) {
            return static_cast<uint16_t>(sign | 0x7BFFu);
        }
        return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exp) << 10u) | (mant >> 13u));
    }

} // namespace

using namespace Kite::RHI;

bool HeterogeneousVolumePass::Init(RHIDevice& device) {
    if (m_Initialized) return true;
    m_Device = &device;

    std::filesystem::path shaderPath;
    std::string shaderSource;
    if (!LoadSceneShaderSource("HeterogeneousVolumeRaymarch.hlsl", shaderPath, shaderSource, "HeterogeneousVolumePass")) {
        Shutdown();
        return false;
    }

    if (!CompileSceneShaderEntry(device, shaderSource, shaderPath, "CSVolumeRaymarch",
                                 RHIShaderStage::Compute, m_RaymarchCS, "HeterogeneousVolumePass") ||
        !CompileSceneShaderEntry(device, shaderSource, shaderPath, "CSVolumeComposite",
                                 RHIShaderStage::Compute, m_CompositeCS, "HeterogeneousVolumePass")) {
        Shutdown();
        return false;
    }

    // Root layout: 1 root CBV (b0, space0) + 1 descriptor set (space1: t0, t1, u2, s0)
    // Individual single-slot ranges avoid HLSL/SPIR-V binding aliasing & array mismatches.
    // Total = 2 + 1 = 3 DWORDs (<< 64 DWORD budget)
    nri::RootDescriptorDesc cbvRoot{};
    cbvRoot.registerIndex = 0u;
    cbvRoot.descriptorType = nri::DescriptorType::CONSTANT_BUFFER;
    cbvRoot.shaderStages = nri::StageBits::COMPUTE_SHADER;

    nri::DescriptorRangeDesc ranges[4]{};
    ranges[0].baseRegisterIndex = 0u;
    ranges[0].descriptorNum = 1u;
    ranges[0].descriptorType = nri::DescriptorType::TEXTURE;
    ranges[0].shaderStages = nri::StageBits::COMPUTE_SHADER;

    ranges[1].baseRegisterIndex = 1u;
    ranges[1].descriptorNum = 1u;
    ranges[1].descriptorType = nri::DescriptorType::TEXTURE;
    ranges[1].shaderStages = nri::StageBits::COMPUTE_SHADER;

    ranges[2].baseRegisterIndex = 2u;
    ranges[2].descriptorNum = 1u;
    ranges[2].descriptorType = nri::DescriptorType::STORAGE_TEXTURE;
    ranges[2].shaderStages = nri::StageBits::COMPUTE_SHADER;

    ranges[3].baseRegisterIndex = 0u;
    ranges[3].descriptorNum = 1u;
    ranges[3].descriptorType = nri::DescriptorType::SAMPLER;
    ranges[3].shaderStages = nri::StageBits::COMPUTE_SHADER;

    nri::DescriptorSetDesc setDesc{};
    setDesc.registerSpace = 1u;
    setDesc.ranges = ranges;
    setDesc.rangeNum = 4u;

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

    RHIComputePipelineDesc pd{};
    pd.Layout = &m_Layout;
    pd.ComputeShader = m_RaymarchCS;
    m_RaymarchPipe = RHIPipelineCache::Get().GetOrCreateComputePipeline(pd);
    pd.ComputeShader = m_CompositeCS;
    m_CompositePipe = RHIPipelineCache::Get().GetOrCreateComputePipeline(pd);
    if (!m_RaymarchPipe || !m_CompositePipe) {
        Shutdown();
        return false;
    }

    if (!m_ConstantsCB.Init(RHIBufferDesc::Constant(sizeof(VolumeCB), RHIMemoryLocation::HostUpload, "HeterogeneousVolume_CB"))) {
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
    poolDesc.MaxDescriptorSets = 4u;
    poolDesc.MaxTextures = 16u;
    poolDesc.MaxStorageTextures = 8u;
    poolDesc.MaxSamplers = 8u;
    if (!m_DescPool.Init(poolDesc)) {
        Shutdown();
        return false;
    }
    m_Set = m_DescPool.AllocateDescriptorSet(m_Layout, 0u);
    if (!m_Set) {
        Shutdown();
        return false;
    }

    // Lazy allocation: 0 VRAM until UploadVolumeFrame / RecordRaymarch is called!
    m_Initialized = true;
    return true;
}

void HeterogeneousVolumePass::ReleaseTargets() {
    m_VolumeTex.Shutdown();
    m_OutTex.Shutdown();
    m_FallbackDepth.Shutdown();
    m_VolumeVramBytes = 0ull;
    m_OutputVramBytes = 0ull;
    m_FallbackDepthVramBytes = 0ull;
    m_AllocatedVramBytes = 0ull;
    m_OutWidth = 0u;
    m_OutHeight = 0u;
    m_VolX = m_VolY = m_VolZ = 0u;
    m_FallbackDepthUploaded = false;
}

void HeterogeneousVolumePass::Shutdown() {
    ReleaseTargets();
    m_DescPool.Shutdown();
    m_Set = nullptr;
    m_LinearClamp.Shutdown();
    m_ConstantsCB.Shutdown();
    m_Layout.Shutdown();
    m_RaymarchPipe = nullptr;
    m_CompositePipe = nullptr;
    m_Initialized = false;
    m_Device = nullptr;
}

bool HeterogeneousVolumePass::EnsureOutputTargets(uint32_t width, uint32_t height) {
    const uint32_t w = std::max(1u, width);
    const uint32_t h = std::max(1u, height);
    if (m_OutTex.IsValid() && m_OutWidth == w && m_OutHeight == h) return true;
    m_OutTex.Shutdown();
    RHITextureDesc desc = RHITextureDesc::StorageTexture2D(w, h, RHITextureFormat::RGBA16_FLOAT, "HeterogeneousVolume_HalfOut");
    desc.Usage = desc.Usage | RHITextureUsage::ShaderResource | RHITextureUsage::Storage;
    if (!m_OutTex.Init(desc)) return false;
    m_OutWidth = w;
    m_OutHeight = h;
    m_OutputVramBytes = static_cast<uint64_t>(w) * h * 8ull;
    m_AllocatedVramBytes = m_VolumeVramBytes + m_OutputVramBytes + m_FallbackDepthVramBytes;
    return true;
}

bool HeterogeneousVolumePass::EnsureFallbackDepth() {
    if (m_FallbackDepth.IsValid() && m_FallbackDepthUploaded) return true;
    if (!m_FallbackDepth.IsValid()) {
        RHITextureDesc desc{};
        desc.Width = 1u;
        desc.Height = 1u;
        desc.Depth = 1u;
        desc.MipLevels = 1u;
        desc.ArrayLayers = 1u;
        desc.Format = RHITextureFormat::R32_FLOAT;
        desc.Usage = RHITextureUsage::ShaderResource | RHITextureUsage::CopyDest;
        desc.DebugName = "HeterogeneousVolume_FallbackDepth";
        if (!m_FallbackDepth.Init(desc)) return false;
        m_FallbackDepthVramBytes = 4ull;
        m_AllocatedVramBytes = m_VolumeVramBytes + m_OutputVramBytes + m_FallbackDepthVramBytes;
    }
    const float zero = 0.0f;
    if (!m_FallbackDepth.UploadRegion2D(0u, 0u, 0u, 1u, 1u, &zero, sizeof(float), sizeof(float))) {
        return false;
    }
    m_FallbackDepthUploaded = true;
    return true;
}

bool HeterogeneousVolumePass::UploadVolumeFrame(const VFXVolumeSequence& sequence, uint32_t frameIdx) {
    if (!m_Initialized || !sequence.IsValid()) return false;
    const uint32_t clampedFrame = frameIdx % static_cast<uint32_t>(sequence.Frames.size());
    const uint32_t gx = sequence.GridDimX;
    const uint32_t gy = sequence.GridDimY;
    const uint32_t gz = sequence.GridDimZ;

    if (!m_VolumeTex.IsValid() || m_VolX != gx || m_VolY != gy || m_VolZ != gz) {
        m_VolumeTex.Shutdown();
        RHITextureDesc desc = RHITextureDesc::Volume3D(gx, gy, gz, RHITextureFormat::RG16_FLOAT, "HeterogeneousVolume_Grid");
        if (!m_VolumeTex.Init(desc)) return false;
        m_VolX = gx; m_VolY = gy; m_VolZ = gz;
        m_VolumeVramBytes = static_cast<uint64_t>(gx) * gy * gz * 4ull;
        m_AllocatedVramBytes = m_VolumeVramBytes + m_OutputVramBytes + m_FallbackDepthVramBytes;
    }

    std::vector<float> denseRG;
    sequence.BuildDenseFrameRG(clampedFrame, denseRG);
    std::vector<uint16_t> halfRG(denseRG.size(), 0u);
    for (size_t i = 0; i < denseRG.size(); ++i) {
        halfRG[i] = FloatToHalf(denseRG[i]);
    }
    return m_VolumeTex.UploadVolume3D(halfRG.data(), halfRG.size() * sizeof(uint16_t), nri::StageBits::COMPUTE_SHADER);
}

bool HeterogeneousVolumePass::RecordRaymarch(RHICommandBuffer& cmd, const HeterogeneousVolumeParams& params) {
    if (!m_Initialized || !params.Enabled || !m_VolumeTex.IsValid()) return false;
    if (!EnsureOutputTargets(params.OutputWidth, params.OutputHeight)) return false;
    if (!params.OpaqueDepth && !EnsureFallbackDepth()) return false;

    const bool useDepth = (params.OpaqueDepth != nullptr);
    const RHITexture* depthTex = useDepth ? params.OpaqueDepth : &m_FallbackDepth;

    VolumeCB cb{};
    cb.InvViewProj = params.InvViewProj;
    cb.CameraPosAndTime = {params.CameraPos, params.TimeSeconds};
    cb.BoundsMinAndDensity = {params.BoundsMin, params.DensityScale};
    cb.BoundsMaxAndStep = {params.BoundsMax, static_cast<float>(std::clamp(params.RaymarchSteps, 8u, 64u))};
    cb.SunDirAndShadow = {params.SunDirection, params.ShadowStrength};
    cb.SunColorAndTempScale = {params.SunColor, params.BlackbodyTemperatureScale};
    cb.FogColorAndIntensity = {params.FogColor, params.BlackbodyIntensity};
    cb.ViewportAndFlags = {static_cast<float>(m_OutWidth), static_cast<float>(m_OutHeight), useDepth ? 1.0f : 0.0f, params.FogBlend};
    if (!m_ConstantsCB.UpdateData(&cb, sizeof(cb))) return false;

    if (!m_DescPool.UpdateTexture(m_Set, 0u, 0u, m_VolumeTex.GetSRV()) ||
        !m_DescPool.UpdateTexture(m_Set, 1u, 0u, depthTex->GetSRV()) ||
        !m_DescPool.UpdateStorageTexture(m_Set, 2u, 0u, m_OutTex.GetUAV()) ||
        !m_DescPool.UpdateSampler(m_Set, 3u, 0u, m_LinearClamp.GetNative())) {
        return false;
    }

    RHIBarrierGroup bIn;
    bIn.AddTexture(m_OutTex.GetNative(), RHIResourceLayout::Undefined, RHIResourceLayout::ShaderResourceStorage);
    cmd.PipelineBarrier(bIn);

    m_DescPool.Bind(cmd.GetNative());
    cmd.SetPipelineLayout(nri::BindPoint::COMPUTE, m_Layout);
    cmd.SetRootDescriptor(0u, m_ConstantsCB.GetCBV(), 0u, nri::BindPoint::COMPUTE);
    cmd.SetPipeline(m_RaymarchPipe);
    cmd.SetDescriptorSet(nri::BindPoint::COMPUTE, 0u, m_Set);
    cmd.Dispatch((m_OutWidth + 7u) / 8u, (m_OutHeight + 7u) / 8u, 1u);

    RHIBarrierGroup bOut;
    bOut.AddTexture(m_OutTex.GetNative(), RHIResourceLayout::ShaderResourceStorage, RHIResourceLayout::ShaderResource);
    cmd.PipelineBarrier(bOut);
    return true;
}

} // namespace Kite::Passes
