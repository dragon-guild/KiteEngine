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

#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIFaultInjection.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/Log.hpp>

#include <algorithm>
#include <cstring>

namespace Kite::RHI {

    RHIBindlessRegistry& RHIBindlessRegistry::Get() {
        static RHIBindlessRegistry s_Instance;
        return s_Instance;
    }

    RHIBindlessRegistry::~RHIBindlessRegistry() {
        Shutdown();
    }

    BindlessTierBudget RHIBindlessRegistry::EvaluateTierBudget(const RHIDeviceCapabilities& caps,
                                                                   uint32_t requestedTex2D,
                                                                   uint32_t requestedCube,
                                                                   uint32_t requestedMaterials,
                                                                   bool forceDowngradeToTier1,
                                                                   uint32_t requestedTex2DArray,
                                                                   uint32_t requestedTex3D) {
        BindlessTierBudget out{};
        if (!caps.IsBindlessSupported || caps.BindlessTier == 0u) {
            out.Tier = 0u;
            out.Supported = false;
            out.Diagnostic = "BINDLESS_UNSUPPORTED: adapter lacks descriptor indexing; fixed-slot space1 fallback active.";
            return out;
        }
        const uint32_t effectiveTier = forceDowngradeToTier1 ? 1u : caps.BindlessTier;
        out.Tier = effectiveTier;
        out.Supported = true;
        if (effectiveTier <= 1u) {
            out.MaxTextures2D = std::clamp(requestedTex2D, 256u, 512u);
            out.MaxTexturesCube = std::clamp(requestedCube, 8u, kBindlessMaxTexturesCube);
            out.MaxTextures2DArray = std::clamp(requestedTex2DArray, 16u, 64u);
            out.MaxTextures3D = std::clamp(requestedTex3D, 8u, 32u);
            // g_BindlessMaterials binds via a single t0, space9 StructuredBuffer descriptor;
            // allow >= 8192 material records across both Tier 1 and Tier 2 (`M26-A0.1`).
            out.MaxMaterials = std::clamp(requestedMaterials, 64u, kBindlessMaxMaterials);
            out.MaxSamplers = kBindlessMaxSamplers;
            out.Diagnostic = forceDowngradeToTier1
                ? "BINDLESS_TIER1_DOWNGRADE: forced Tier-1 descriptor budget active."
                : "BINDLESS_TIER1_BUDGET: capped dynamic resource heap for Tier-1 adapter.";
        } else {
            out.MaxTextures2D = std::clamp(requestedTex2D, 256u, kBindlessMaxTextures2D);
            out.MaxTexturesCube = std::clamp(requestedCube, 8u, kBindlessMaxTexturesCube);
            out.MaxTextures2DArray = std::clamp(requestedTex2DArray, 16u, kBindlessMaxTextures2DArray);
            out.MaxTextures3D = std::clamp(requestedTex3D, 8u, kBindlessMaxTextures3D);
            out.MaxMaterials = std::clamp(requestedMaterials, 64u, kBindlessMaxMaterials);
            out.MaxSamplers = kBindlessMaxSamplers;
            out.Diagnostic = "BINDLESS_TIER2_READY: full space9 typed bindless tables active.";
        }
        return out;
    }

    void RHIBindlessRegistry::FillSpace9DescriptorRanges(const BindlessTierBudget& budget,
                                                         std::array<nri::DescriptorRangeDesc, kBindlessSpace9RangeCount>& outRanges,
                                                         nri::StageBits stageBits) {
        const uint32_t tex2DNum = std::max(16u, budget.MaxTextures2D);
        const uint32_t cubeNum = std::max(4u, budget.MaxTexturesCube);
        const uint32_t tex2DArrayNum = std::max(4u, budget.MaxTextures2DArray);
        const uint32_t tex3DNum = std::max(4u, budget.MaxTextures3D);
        const uint32_t sampNum = std::max(8u, budget.MaxSamplers);

        outRanges[0] = {};
        outRanges[0].baseRegisterIndex = kBindlessSpace9Tex2DBaseReg;
        outRanges[0].descriptorNum = tex2DNum;
        outRanges[0].descriptorType = nri::DescriptorType::TEXTURE;
        outRanges[0].shaderStages = stageBits;
        outRanges[0].flags = nri::DescriptorRangeBits::PARTIALLY_BOUND | nri::DescriptorRangeBits::ARRAY;

        outRanges[1] = {};
        outRanges[1].baseRegisterIndex = kBindlessSpace9TexCubeBaseReg;
        outRanges[1].descriptorNum = cubeNum;
        outRanges[1].descriptorType = nri::DescriptorType::TEXTURE;
        outRanges[1].shaderStages = stageBits;
        outRanges[1].flags = nri::DescriptorRangeBits::PARTIALLY_BOUND | nri::DescriptorRangeBits::ARRAY;

        outRanges[2] = {};
        outRanges[2].baseRegisterIndex = kBindlessSpace9MatHeapBaseReg;
        outRanges[2].descriptorNum = 3u;
        outRanges[2].descriptorType = nri::DescriptorType::STRUCTURED_BUFFER;
        outRanges[2].shaderStages = stageBits;
        outRanges[2].flags = nri::DescriptorRangeBits::NONE;

        outRanges[3] = {};
        outRanges[3].baseRegisterIndex = kBindlessSpace9SamplerBaseReg;
        outRanges[3].descriptorNum = sampNum;
        outRanges[3].descriptorType = nri::DescriptorType::SAMPLER;
        outRanges[3].shaderStages = stageBits;
        outRanges[3].flags = nri::DescriptorRangeBits::PARTIALLY_BOUND | nri::DescriptorRangeBits::ARRAY;

        outRanges[4] = {};
        outRanges[4].baseRegisterIndex = kBindlessSpace9Tex2DArrayBaseReg;
        outRanges[4].descriptorNum = tex2DArrayNum;
        outRanges[4].descriptorType = nri::DescriptorType::TEXTURE;
        outRanges[4].shaderStages = stageBits;
        outRanges[4].flags = nri::DescriptorRangeBits::PARTIALLY_BOUND | nri::DescriptorRangeBits::ARRAY;

        outRanges[5] = {};
        outRanges[5].baseRegisterIndex = kBindlessSpace9Tex3DBaseReg;
        outRanges[5].descriptorNum = tex3DNum;
        outRanges[5].descriptorType = nri::DescriptorType::TEXTURE;
        outRanges[5].shaderStages = stageBits;
        outRanges[5].flags = nri::DescriptorRangeBits::PARTIALLY_BOUND | nri::DescriptorRangeBits::ARRAY;
    }

    bool RHIBindlessRegistry::Init(uint32_t maxTextures) {
        RHIBindlessDesc desc{};
        desc.MaxTextures2D = std::max(256u, maxTextures);
        return InitWithDesc(desc);
    }

    bool RHIBindlessRegistry::InitWithDesc(const RHIBindlessDesc& desc) {
        if (IsInitialized()) return true;
        Shutdown();

        auto& rhiDevice = RHIDevice::Get();
        if (!rhiDevice.CanCreateResources()) {
            KITE_CORE_ERROR("RHIBindlessRegistry::Init failed: RHIDevice is not initialized!");
            return false;
        }

        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Desc = desc;
        m_Budget = EvaluateTierBudget(
            rhiDevice.GetCapabilities(),
            desc.MaxTextures2D,
            desc.MaxTexturesCube,
            desc.MaxMaterials,
            desc.ForceTier1Downgrade,
            desc.MaxTextures2DArray,
            desc.MaxTextures3D);
        if (!m_Budget.Supported) {
            m_Budget.MaxTextures2D = std::clamp(desc.MaxTextures2D, 256u, kBindlessMaxTextures2D);
            m_Budget.MaxTexturesCube = std::clamp(desc.MaxTexturesCube, 8u, kBindlessMaxTexturesCube);
            m_Budget.MaxTextures2DArray = std::clamp(desc.MaxTextures2DArray, 16u, kBindlessMaxTextures2DArray);
            m_Budget.MaxTextures3D = std::clamp(desc.MaxTextures3D, 8u, kBindlessMaxTextures3D);
            m_Budget.MaxSamplers = kBindlessMaxSamplers;
            m_Budget.MaxMaterials = std::clamp(desc.MaxMaterials, 64u, kBindlessMaxMaterials);
        }
        m_Capacity = m_Budget.MaxTextures2D;

        auto fail = [this] { ReleaseResources(); return false; };

        // 1. Samplers for s2600[0..7]
        if (!m_AnisoSampler.Init(RHISamplerDesc::Anisotropic16x()) ||
            !m_LinearClampSampler.Init(RHISamplerDesc::Bilinear(RHIAddressMode::ClampToEdge)) ||
            !m_TrilinearRepeatSampler.Init(RHISamplerDesc::Trilinear()) ||
            !m_LinearRepeatSampler.Init(RHISamplerDesc::Bilinear(RHIAddressMode::Repeat)) ||
            !m_PointClampSampler.Init(RHISamplerDesc::Point(RHIAddressMode::ClampToEdge)) ||
            !m_PointRepeatSampler.Init(RHISamplerDesc::Point(RHIAddressMode::Repeat)) ||
            !m_LinearMirrorSampler.Init(RHISamplerDesc::Bilinear(RHIAddressMode::MirroredRepeat)) ||
            !m_PointMirrorSampler.Init(RHISamplerDesc::Point(RHIAddressMode::MirroredRepeat))) {
            KITE_CORE_ERROR("RHIBindlessRegistry: Failed to create space9 samplers!");
            return fail();
        }

        // 2. Build space9 Pipeline Layout
        nri::RootConstantDesc rootConst{};
        rootConst.registerIndex = 0u;
        rootConst.size = 128u;
        rootConst.shaderStages = nri::StageBits::COMPUTE_SHADER | nri::StageBits::FRAGMENT_SHADER;

        std::array<nri::DescriptorRangeDesc, kBindlessSpace9RangeCount> ranges{};
        FillSpace9DescriptorRanges(
            m_Budget,
            ranges,
            nri::StageBits::COMPUTE_SHADER | nri::StageBits::FRAGMENT_SHADER);

        nri::DescriptorSetDesc setDesc{};
        setDesc.registerSpace = 9u;
        setDesc.ranges = ranges.data();
        setDesc.rangeNum = static_cast<uint32_t>(ranges.size());

        nri::PipelineLayoutDesc layoutDesc{};
        layoutDesc.rootRegisterSpace = 0u;
        layoutDesc.rootConstants = &rootConst;
        layoutDesc.rootConstantNum = 1u;
        layoutDesc.descriptorSets = &setDesc;
        layoutDesc.descriptorSetNum = 1u;
        layoutDesc.shaderStages = nri::StageBits::COMPUTE_SHADER | nri::StageBits::FRAGMENT_SHADER;

        if (!m_Layout.Init(layoutDesc)) {
            KITE_CORE_ERROR("RHIBindlessRegistry: Failed to initialize space9 pipeline layout!");
            return fail();
        }

        // 3. Descriptor Pool matching Tier budget
        RHIDescriptorPoolDesc poolDesc = RHIDescriptorPoolDesc::Tier2Bindless(
            ComputeSpace9TextureDescriptorCount(m_Budget) + 16u, 16u);
        poolDesc.MaxStructuredBuffers = 16u;
        poolDesc.MaxSamplers = std::max(64u, m_Budget.MaxSamplers + 16u);
        poolDesc.DebugName = "DescriptorPool_Space9Bindless";
        if (!m_Pool.Init(poolDesc)) {
            KITE_CORE_ERROR("RHIBindlessRegistry: Failed to initialize descriptor pool!");
            return fail();
        }

        // 4. Allocate Master space9 Descriptor Set
        m_DescriptorSet = m_Pool.AllocateDescriptorSet(m_Layout, 0u);
        if (!m_DescriptorSet) {
            KITE_CORE_ERROR("RHIBindlessRegistry: Failed to allocate master bindless descriptor set!");
            return fail();
        }

        // 5. Populate Samplers s2600[0..MaxSamplers-1] (Range 3)
        std::vector<nri::Descriptor*> samplerPtrs(m_Budget.MaxSamplers, m_AnisoSampler.GetNative());
        samplerPtrs[SamplerAniso16xIndex] = m_AnisoSampler.GetNative();
        samplerPtrs[SamplerLinearClampIndex] = m_LinearClampSampler.GetNative();
        samplerPtrs[SamplerLinearRepeatIndex] = m_LinearRepeatSampler.GetNative();
        samplerPtrs[SamplerPointClampIndex] = m_PointClampSampler.GetNative();
        samplerPtrs[SamplerTrilinearRepeatIndex] = m_TrilinearRepeatSampler.GetNative();
        samplerPtrs[SamplerPointRepeatIndex] = m_PointRepeatSampler.GetNative();
        if (samplerPtrs.size() > SamplerLinearMirrorIndex) {
            samplerPtrs[SamplerLinearMirrorIndex] = m_LinearMirrorSampler.GetNative();
        }
        if (samplerPtrs.size() > SamplerPointMirrorIndex) {
            samplerPtrs[SamplerPointMirrorIndex] = m_PointMirrorSampler.GetNative();
        }
        if (!m_Pool.UpdateSamplerRange(m_DescriptorSet, 3u, 0u, samplerPtrs)) {
            return fail();
        }

        // 6. Initialize Device-local StructuredBuffer Material Heap (`t0, space9`), Param Heap (`t1, space9`) & Relief Heap (`t2, space9`)
        m_MaterialHeapShadow.assign(m_Budget.MaxMaterials, GPUBindlessMaterialRecord{});
        m_MaterialHeapShadow[0].TextureIndices1AndMeta.w = 1u;
        if (!m_MaterialHeapBuffer.Init(RHIBufferDesc::Structured(
                m_Budget.MaxMaterials,
                sizeof(GPUBindlessMaterialRecord),
                false,
                RHIMemoryLocation::Device,
                "BindlessMaterialHeap"),
                m_MaterialHeapShadow.data())) {
            KITE_CORE_ERROR("RHIBindlessRegistry: Failed to create material heap buffer!");
            return fail();
        }
        m_MaterialReliefShadow.assign(m_Budget.MaxMaterials, GPUMaterialReliefRecord{});
        if (!m_MaterialReliefHeapBuffer.Init(RHIBufferDesc::Structured(
                m_Budget.MaxMaterials,
                sizeof(GPUMaterialReliefRecord),
                false,
                RHIMemoryLocation::Device,
                "BindlessMaterialReliefHeap"),
                m_MaterialReliefShadow.data())) {
            KITE_CORE_ERROR("RHIBindlessRegistry: Failed to create material relief heap buffer!");
            return fail();
        }
        const uint32_t paramHeapBytes = std::max(8192u, (desc.ParamHeapBytes + 255u) & ~255u);
        m_ParamHeapShadow.assign(paramHeapBytes, 0u);
        m_ParamHeapCursor = kMaterialCollectionHeaderBytes;
        m_ParamHeapDirty = false;
        m_ParamBlockRanges.clear();
        m_ParamBlockByOffset.clear();
        {
            RHIBufferDesc paramDesc{};
            paramDesc.Size = paramHeapBytes;
            paramDesc.StructureStride = 0u;
            paramDesc.ByteAddress = true;
            paramDesc.Usage = RHIBufferUsage::ShaderResource;
            paramDesc.MemoryLocation = RHIMemoryLocation::Device;
            paramDesc.DebugName = "BindlessMaterialGraphParamHeap";
            if (!m_MaterialGraphParamHeapBuffer.Init(paramDesc, m_ParamHeapShadow.data())) {
                KITE_CORE_ERROR("RHIBindlessRegistry: Failed to create MaterialGraph param heap buffer!");
                return fail();
            }
        }
        m_DirtyMaterialRanges.clear();
        m_DirtyMaterialRanges.reserve(256u);
        m_DirtyReliefRanges.clear();
        m_DirtyReliefRanges.reserve(256u);
        m_DirtyParamRanges.clear();
        m_DirtyParamRanges.reserve(256u);

        m_HeapStagingSize = 4u * 1024u * 1024u;
        {
            RHIBufferDesc stagingDesc{};
            stagingDesc.Size = m_HeapStagingSize;
            stagingDesc.Usage = RHIBufferUsage::None;
            stagingDesc.MemoryLocation = RHIMemoryLocation::HostUpload;
            stagingDesc.DebugName = "BindlessHeapStagingRing";
            if (!m_HeapStagingBuffer.Init(stagingDesc)) {
                KITE_CORE_ERROR("RHIBindlessRegistry: Failed to create bindless staging ring!");
                return fail();
            }
            m_HeapStagingMapped = static_cast<uint8_t*>(m_HeapStagingBuffer.Map(0u, m_HeapStagingSize));
            if (!m_HeapStagingMapped) {
                KITE_CORE_ERROR("RHIBindlessRegistry: Failed to map bindless staging ring!");
                return fail();
            }
        }
        m_StagingHead = 0u;
        m_StagingTail = 0u;
        m_StagingInFlightHead = 0u;
        m_StagingInFlightCount = 0u;
        for (auto& slice : m_StagingInFlight) {
            slice = {};
        }
        for (auto& slot : m_FlushCmdSlots) {
            slot.Cmd = std::make_unique<RHICommandBuffer>();
            slot.Token = {};
        }
        m_FlushCmdCursor = 0u;
        std::vector<nri::Descriptor*> space9HeapSRVs = {
            m_MaterialHeapBuffer.GetSRV(),
            m_MaterialGraphParamHeapBuffer.GetSRV(),
            m_MaterialReliefHeapBuffer.GetSRV()
        };
        if (!m_Pool.UpdateBufferRange(m_DescriptorSet, 2u, 0u, space9HeapSRVs)) {
            return fail();
        }

        // 7. Pre-populate Fallback Texture2D Slots 0..3 & Cubemap Fallback 0
        auto whiteTex = RHIMaterial::GetDefaultWhiteTexture();
        auto normalTex = RHIMaterial::GetDefaultFlatNormalTexture();
        auto roughTex = RHIMaterial::GetDefaultRoughnessTexture();
        auto blackTex = RHIMaterial::GetDefaultBlackTexture();
        auto cubeFallback = RHIMaterial::GetDefaultPrefilterCubemap();

        m_Tex2DSlots.assign(m_Budget.MaxTextures2D, {});
        m_Tex2DFreeList.clear();
        for (uint32_t i = m_Budget.MaxTextures2D - 1u; i >= 4u; --i) {
            m_Tex2DFreeList.push_back(i);
        }

        const std::shared_ptr<RHITexture> defaults2D[] = { whiteTex, normalTex, roughTex, blackTex };
        for (uint32_t i = 0u; i < 4u; ++i) {
            if (!defaults2D[i] || !defaults2D[i]->IsValid() ||
                !m_Pool.UpdateTexture(m_DescriptorSet, 0u, i, defaults2D[i]->GetSRV())) {
                return fail();
            }
            m_Tex2DSlots[i].SRV = defaults2D[i]->GetSRV();
            m_Tex2DSlots[i].Lease = defaults2D[i]->AcquireLease();
            m_Tex2DSlots[i].Generation = 1u;
            m_Tex2DSlots[i].RefCount = 1u;
            m_Tex2DSlots[i].Occupied = true;
        }

        m_CubeSlots.assign(m_Budget.MaxTexturesCube, {});
        m_CubeFreeList.clear();
        for (uint32_t i = m_Budget.MaxTexturesCube - 1u; i >= 1u; --i) {
            m_CubeFreeList.push_back(i);
        }
        if (!cubeFallback || !cubeFallback->IsValid() ||
            !m_Pool.UpdateTexture(m_DescriptorSet, 1u, 0u, cubeFallback->GetSRV())) {
            return fail();
        }
        m_CubeSlots[0].SRV = cubeFallback->GetSRV();
        m_CubeSlots[0].Lease = cubeFallback->AcquireLease();
        m_CubeSlots[0].Generation = 1u;
        m_CubeSlots[0].RefCount = 1u;
        m_CubeSlots[0].Occupied = true;

        auto whiteArrayFallback = RHIMaterial::GetDefaultWhiteTexture2DArray();
        auto flatNormalArrayFallback = RHIMaterial::GetDefaultFlatNormalTexture2DArray();
        m_Tex2DArraySlots.assign(m_Budget.MaxTextures2DArray, {});
        m_Tex2DArrayFreeList.clear();
        for (uint32_t i = m_Budget.MaxTextures2DArray - 1u; i >= 2u; --i) {
            m_Tex2DArrayFreeList.push_back(i);
        }
        const std::shared_ptr<RHITexture> defaults2DArray[] = { whiteArrayFallback, flatNormalArrayFallback };
        for (uint32_t i = 0u; i < 2u; ++i) {
            if (!defaults2DArray[i] || !defaults2DArray[i]->IsValid() ||
                !m_Pool.UpdateTexture(m_DescriptorSet, 4u, i, defaults2DArray[i]->GetSRV())) {
                return fail();
            }
            m_Tex2DArraySlots[i].SRV = defaults2DArray[i]->GetSRV();
            m_Tex2DArraySlots[i].Lease = defaults2DArray[i]->AcquireLease();
            m_Tex2DArraySlots[i].Generation = 1u;
            m_Tex2DArraySlots[i].RefCount = 1u;
            m_Tex2DArraySlots[i].Occupied = true;
        }

        auto white3DFallback = RHIMaterial::GetDefaultWhiteTexture3D();
        m_Tex3DSlots.assign(m_Budget.MaxTextures3D, {});
        m_Tex3DFreeList.clear();
        for (uint32_t i = m_Budget.MaxTextures3D - 1u; i >= 1u; --i) {
            m_Tex3DFreeList.push_back(i);
        }
        if (!white3DFallback || !white3DFallback->IsValid() ||
            !m_Pool.UpdateTexture(m_DescriptorSet, 5u, FallbackWhite3DIndex, white3DFallback->GetSRV())) {
            return fail();
        }
        m_Tex3DSlots[0].SRV = white3DFallback->GetSRV();
        m_Tex3DSlots[0].Lease = white3DFallback->AcquireLease();
        m_Tex3DSlots[0].Generation = 1u;
        m_Tex3DSlots[0].RefCount = 1u;
        m_Tex3DSlots[0].Occupied = true;

        m_MaterialSlots.assign(m_Budget.MaxMaterials, {});
        m_MaterialSlots[0].Record = m_MaterialHeapShadow[0];
        m_MaterialSlots[0].ReliefRecord = m_MaterialReliefShadow[0];
        m_MaterialSlots[0].Generation = 1u;
        m_MaterialSlots[0].Occupied = true;
        m_MaterialFreeList.clear();
        for (uint32_t i = m_Budget.MaxMaterials - 1u; i >= 1u; --i) {
            m_MaterialFreeList.push_back(i);
        }

        m_Diagnostics = {};
        m_Diagnostics.ActiveTextures2D = 4u;
        m_Diagnostics.ActiveTexturesCube = 1u;
        m_Diagnostics.ActiveTextures2DArray = 2u;
        m_Diagnostics.ActiveTextures3D = 1u;
        m_Diagnostics.ActiveMaterials = 1u;
        m_Diagnostics.HeapsDeviceLocal = true;
        m_MaterialHeapDirty = false;
        m_PopulatedSpace9Sets.clear();
        m_Initialized = true;
        ++m_InitGeneration;
        ++m_ResourceGeneration;
        KITE_CORE_INFO("RHIBindlessRegistry: Initialized space9 typed bindless tables (2D: {0}, Cube: {1}, 2DArray: {2}, Samplers: {3}, Materials: {4})",
                       m_Budget.MaxTextures2D, m_Budget.MaxTexturesCube, m_Budget.MaxTextures2DArray, m_Budget.MaxSamplers, m_Budget.MaxMaterials);
        return true;
    }

    void RHIBindlessRegistry::ReleaseResources() {
        m_PendingRetirements.clear();
        m_PopulatedSpace9Sets.clear();
        m_Tex2DSlots.clear();
        m_Tex2DFreeList.clear();
        m_CubeSlots.clear();
        m_CubeFreeList.clear();
        m_Tex2DArraySlots.clear();
        m_Tex2DArrayFreeList.clear();
        m_Tex3DSlots.clear();
        m_Tex3DFreeList.clear();
        m_MaterialSlots.clear();
        m_MaterialFreeList.clear();
        m_MaterialHeapShadow.clear();
        m_MaterialReliefShadow.clear();
        m_DirtyMaterialRanges.clear();
        m_DirtyReliefRanges.clear();
        m_DirtyParamRanges.clear();
        if (m_HeapStagingMapped && m_HeapStagingBuffer.IsValid()) {
            m_HeapStagingBuffer.Unmap();
        }
        m_HeapStagingMapped = nullptr;
        m_HeapStagingSize = 0u;
        m_StagingHead = 0u;
        m_StagingTail = 0u;
        m_StagingInFlightHead = 0u;
        m_StagingInFlightCount = 0u;
        for (auto& slice : m_StagingInFlight) {
            slice = {};
        }
        for (auto& slot : m_FlushCmdSlots) {
            if (slot.Cmd) {
                slot.Cmd->Shutdown();
                slot.Cmd.reset();
            }
            slot.Token = {};
        }
        m_FlushCmdCursor = 0u;
        m_HeapStagingBuffer.Shutdown();
        m_MaterialHeapBuffer.Shutdown();
        m_MaterialReliefHeapBuffer.Shutdown();
        m_MaterialGraphParamHeapBuffer.Shutdown();
        m_ParamHeapShadow.clear();
        m_ParamHeapCursor = kMaterialCollectionHeaderBytes;
        m_ParamHeapDirty = false;
        m_ParamBlockRanges.clear();
        m_ParamBlockByOffset.clear();
        m_Pool.Shutdown();
        m_Layout.Shutdown();
        m_AnisoSampler.Shutdown();
        m_LinearClampSampler.Shutdown();
        m_LinearRepeatSampler.Shutdown();
        m_TrilinearRepeatSampler.Shutdown();
        m_PointClampSampler.Shutdown();
        m_PointRepeatSampler.Shutdown();
        m_LinearMirrorSampler.Shutdown();
        m_PointMirrorSampler.Shutdown();
        m_DescriptorSet = nullptr;
        m_MaterialHeapDirty = false;
        m_Diagnostics = {};
        m_Initialized = false;
    }

    void RHIBindlessRegistry::Shutdown() {
        std::lock_guard<std::mutex> lock(m_Mutex);
        ReleaseResources();
    }

    uint32_t RHIBindlessRegistry::GetRegisteredCount() const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        uint32_t count = 4u;
        for (size_t i = 4u; i < m_Tex2DSlots.size(); ++i) {
            if (m_Tex2DSlots[i].Occupied && !m_Tex2DSlots[i].PendingRetire && m_Tex2DSlots[i].SRV != nullptr) {
                ++count;
            }
        }
        return count;
    }

    BindlessRegistryDiagnostics RHIBindlessRegistry::GetDiagnostics() const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        BindlessRegistryDiagnostics snap = m_Diagnostics;
        snap.DeferredPendingRetirements = static_cast<uint32_t>(m_PendingRetirements.size());
        return snap;
    }

    BindlessResourceHandle RHIBindlessRegistry::RegisterTextureHandle(nri::Descriptor* srv) {
        if (!IsInitialized() || !srv) {
            return { FallbackWhiteIndex, 1u, BindlessResourceDomain::Texture2D };
        }
        std::lock_guard<std::mutex> lock(m_Mutex);
        ReclaimRetiredSlotsLocked();

        for (uint32_t i = 0u; i < static_cast<uint32_t>(m_Tex2DSlots.size()); ++i) {
            if (m_Tex2DSlots[i].Occupied && !m_Tex2DSlots[i].PendingRetire && m_Tex2DSlots[i].SRV == srv) {
                if (i >= 4u) {
                    ++m_Tex2DSlots[i].RefCount;
                }
                return { i, m_Tex2DSlots[i].Generation, BindlessResourceDomain::Texture2D };
            }
        }

        if (m_Tex2DFreeList.empty()) {
            ++m_Diagnostics.CapacityExhaustions;
            KITE_CORE_WARN("RHIBindlessRegistry: 2D texture capacity full ({0}), falling back to slot 0", m_Capacity);
            return { FallbackWhiteIndex, 1u, BindlessResourceDomain::Texture2D };
        }

        const uint32_t index = m_Tex2DFreeList.back();
        if (!m_Pool.UpdateTexture(m_DescriptorSet, 0u, index, srv)) {
            return { FallbackWhiteIndex, 1u, BindlessResourceDomain::Texture2D };
        }
        m_Tex2DFreeList.pop_back();
        auto& slot = m_Tex2DSlots[index];
        slot.SRV = srv;
        slot.Lease = RHIDevice::Get().GetResources().AcquireNative(srv);
        slot.RefCount = 1u;
        slot.Occupied = true;
        slot.PendingRetire = false;
        ++m_Diagnostics.ActiveTextures2D;
        ++m_ResourceGeneration;
        return { index, slot.Generation, BindlessResourceDomain::Texture2D };
    }

    BindlessResourceHandle RHIBindlessRegistry::RegisterTextureHandle(const RHITexture& texture) {
        if (!texture.IsValid()) {
            return { FallbackWhiteIndex, 1u, BindlessResourceDomain::Texture2D };
        }
        return RegisterTextureHandle(texture.GetSRV());
    }

    uint32_t RHIBindlessRegistry::RegisterTexture(nri::Descriptor* srv) {
        return RegisterTextureHandle(srv).Index;
    }

    uint32_t RHIBindlessRegistry::RegisterTexture(const RHITexture& texture) {
        if (!texture.IsValid()) return FallbackWhiteIndex;
        return RegisterTexture(texture.GetSRV());
    }

    bool RHIBindlessRegistry::UpdateTextureSRV(BindlessResourceHandle handle, nri::Descriptor* newSRV, RHICompletionToken previousUseToken) {
        if (!IsInitialized() || !newSRV || handle.Domain != BindlessResourceDomain::Texture2D ||
            handle.Index < 4u || handle.Index >= m_Tex2DSlots.size()) {
            return false;
        }
        std::lock_guard<std::mutex> lock(m_Mutex);
        ReclaimRetiredSlotsLocked();
        TextureSlot& slot = m_Tex2DSlots[handle.Index];
        if (!slot.Occupied || slot.PendingRetire || slot.Generation != handle.Generation) {
            ++m_Diagnostics.StaleHandleLookups;
            return false;
        }
        if (slot.SRV == newSRV) {
            return true;
        }
        if (!m_Pool.UpdateTexture(m_DescriptorSet, 0u, handle.Index, newSRV)) {
            return false;
        }
        if (slot.Lease.IsLive()) {
            m_PendingRetirements.push_back({ BindlessResourceDomain::Texture2D, handle.Index, previousUseToken, std::move(slot.Lease), true });
        }
        slot.SRV = newSRV;
        slot.Lease = RHIDevice::Get().GetResources().AcquireNative(newSRV);
        ++m_ResourceGeneration;
        return true;
    }

    uint32_t RHIBindlessRegistry::ResolveTexture2DIndex(BindlessResourceHandle handle) {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_Initialized || handle.Domain != BindlessResourceDomain::Texture2D || handle.Generation == 0u) {
            ++m_Diagnostics.MissingHandleLookups;
            return FallbackWhiteIndex;
        }
        if (handle.Index >= m_Tex2DSlots.size()) {
            ++m_Diagnostics.StaleHandleLookups;
            return FallbackWhiteIndex;
        }
        const TextureSlot& slot = m_Tex2DSlots[handle.Index];
        if (!slot.Occupied || slot.PendingRetire || slot.Generation != handle.Generation || !slot.SRV) {
            ++m_Diagnostics.StaleHandleLookups;
            return FallbackWhiteIndex;
        }
        return handle.Index;
    }

    bool RHIBindlessRegistry::UnregisterTexture(uint32_t index) {
        if (!IsInitialized() || index < 4u || index >= m_Tex2DSlots.size()) return false;
        std::lock_guard<std::mutex> lock(m_Mutex);
        TextureSlot& slot = m_Tex2DSlots[index];
        if (!slot.Occupied || !slot.SRV) return true;
        if (slot.RefCount > 1u) {
            --slot.RefCount;
            return true;
        }
        auto black = RHIMaterial::GetDefaultBlackTexture();
        if (!black || !m_Pool.UpdateTexture(m_DescriptorSet, 0u, index, black->GetSRV())) {
            return false;
        }
        slot.SRV = nullptr;
        slot.Lease.Reset();
        slot.RefCount = 0u;
        slot.Occupied = false;
        slot.PendingRetire = false;
        ++slot.Generation;
        if (m_Diagnostics.ActiveTextures2D > 4u) --m_Diagnostics.ActiveTextures2D;
        m_Tex2DFreeList.push_back(index);
        ++m_ResourceGeneration;
        return true;
    }

    bool RHIBindlessRegistry::UnregisterTextureDeferred(BindlessResourceHandle handle, RHICompletionToken inFlightToken) {
        if (handle.Domain == BindlessResourceDomain::TextureCube) {
            return UnregisterCubeTextureDeferred(handle, inFlightToken);
        }
        if (handle.Domain == BindlessResourceDomain::Texture2DArray) {
            return UnregisterTexture2DArrayDeferred(handle, inFlightToken);
        }
        if (handle.Domain == BindlessResourceDomain::Texture3D) {
            return UnregisterTexture3DDeferred(handle, inFlightToken);
        }
        if (!IsInitialized() || handle.Domain != BindlessResourceDomain::Texture2D ||
            handle.Index < 4u || handle.Index >= m_Tex2DSlots.size()) {
            return false;
        }
        std::lock_guard<std::mutex> lock(m_Mutex);
        TextureSlot& slot = m_Tex2DSlots[handle.Index];
        if (!slot.Occupied || slot.Generation != handle.Generation || slot.PendingRetire) {
            ++m_Diagnostics.StaleHandleLookups;
            KITE_CORE_WARN("RHIBindlessRegistry: stale UnregisterTextureDeferred index={0} gen={1}", handle.Index, handle.Generation);
            return false;
        }
        if (slot.RefCount > 1u) {
            --slot.RefCount;
            return true;
        }
        auto& device = RHIDevice::Get();
        const bool tokenDone = !inFlightToken || device.IsCompleted(inFlightToken);
        if (tokenDone && !m_Pool.IsInUse()) {
            auto black = RHIMaterial::GetDefaultBlackTexture();
            if (black && m_Pool.UpdateTexture(m_DescriptorSet, 0u, handle.Index, black->GetSRV())) {
                slot.SRV = nullptr;
                slot.Lease.Reset();
                slot.RefCount = 0u;
                slot.Occupied = false;
                ++slot.Generation;
                if (m_Diagnostics.ActiveTextures2D > 4u) --m_Diagnostics.ActiveTextures2D;
                m_Tex2DFreeList.push_back(handle.Index);
                ++m_Diagnostics.ReclaimedRetirements;
                ++m_ResourceGeneration;
                return true;
            }
        }
        slot.RefCount = 0u;
        slot.PendingRetire = true;
        m_PendingRetirements.push_back({ BindlessResourceDomain::Texture2D, handle.Index, inFlightToken, std::move(slot.Lease) });
        ++m_ResourceGeneration;
        return true;
    }

    BindlessResourceHandle RHIBindlessRegistry::RegisterCubeTexture(nri::Descriptor* srv) {
        if (!IsInitialized() || !srv) {
            return { 0u, 1u, BindlessResourceDomain::TextureCube };
        }
        std::lock_guard<std::mutex> lock(m_Mutex);
        ReclaimRetiredSlotsLocked();
        for (uint32_t i = 0u; i < static_cast<uint32_t>(m_CubeSlots.size()); ++i) {
            if (m_CubeSlots[i].Occupied && !m_CubeSlots[i].PendingRetire && m_CubeSlots[i].SRV == srv) {
                if (i >= 1u) {
                    ++m_CubeSlots[i].RefCount;
                }
                return { i, m_CubeSlots[i].Generation, BindlessResourceDomain::TextureCube };
            }
        }
        if (m_CubeFreeList.empty()) {
            ++m_Diagnostics.CapacityExhaustions;
            return { 0u, 1u, BindlessResourceDomain::TextureCube };
        }
        const uint32_t idx = m_CubeFreeList.back();
        if (!m_Pool.UpdateTexture(m_DescriptorSet, 1u, idx, srv)) {
            return { 0u, 1u, BindlessResourceDomain::TextureCube };
        }
        m_CubeFreeList.pop_back();
        auto& slot = m_CubeSlots[idx];
        slot.SRV = srv;
        slot.Lease = RHIDevice::Get().GetResources().AcquireNative(srv);
        slot.RefCount = 1u;
        slot.Occupied = true;
        slot.PendingRetire = false;
        ++m_Diagnostics.ActiveTexturesCube;
        ++m_ResourceGeneration;
        return { idx, slot.Generation, BindlessResourceDomain::TextureCube };
    }

    BindlessResourceHandle RHIBindlessRegistry::RegisterCubeTexture(const RHITexture& texture) {
        if (!texture.IsValid()) return { 0u, 1u, BindlessResourceDomain::TextureCube };
        return RegisterCubeTexture(texture.GetSRV());
    }

    uint32_t RHIBindlessRegistry::ResolveCubeTextureIndex(BindlessResourceHandle handle) {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_Initialized || handle.Domain != BindlessResourceDomain::TextureCube || handle.Generation == 0u) {
            ++m_Diagnostics.MissingHandleLookups;
            return 0u;
        }
        if (handle.Index >= m_CubeSlots.size() || !m_CubeSlots[handle.Index].Occupied ||
            m_CubeSlots[handle.Index].PendingRetire || m_CubeSlots[handle.Index].Generation != handle.Generation) {
            ++m_Diagnostics.StaleHandleLookups;
            return 0u;
        }
        return handle.Index;
    }

    bool RHIBindlessRegistry::UnregisterCubeTextureDeferred(BindlessResourceHandle handle, RHICompletionToken inFlightToken) {
        if (!IsInitialized() || handle.Domain != BindlessResourceDomain::TextureCube ||
            handle.Index < 1u || handle.Index >= m_CubeSlots.size()) {
            return false;
        }
        std::lock_guard<std::mutex> lock(m_Mutex);
        TextureSlot& slot = m_CubeSlots[handle.Index];
        if (!slot.Occupied || slot.Generation != handle.Generation || slot.PendingRetire) {
            ++m_Diagnostics.StaleHandleLookups;
            KITE_CORE_WARN("RHIBindlessRegistry: stale UnregisterCubeTextureDeferred index={0} gen={1}", handle.Index, handle.Generation);
            return false;
        }
        if (slot.RefCount > 1u) {
            --slot.RefCount;
            return true;
        }
        slot.RefCount = 0u;
        slot.PendingRetire = true;
        m_PendingRetirements.push_back({ BindlessResourceDomain::TextureCube, handle.Index, inFlightToken, std::move(slot.Lease) });
        ++m_ResourceGeneration;
        ReclaimRetiredSlotsLocked();
        return true;
    }

    BindlessResourceHandle RHIBindlessRegistry::RegisterTexture2DArray(nri::Descriptor* srv) {
        if (!IsInitialized() || !srv) {
            return { FallbackWhite2DArrayIndex, 1u, BindlessResourceDomain::Texture2DArray };
        }
        std::lock_guard<std::mutex> lock(m_Mutex);
        ReclaimRetiredSlotsLocked();
        for (uint32_t i = 0u; i < static_cast<uint32_t>(m_Tex2DArraySlots.size()); ++i) {
            if (m_Tex2DArraySlots[i].Occupied && !m_Tex2DArraySlots[i].PendingRetire && m_Tex2DArraySlots[i].SRV == srv) {
                if (i >= 2u) {
                    ++m_Tex2DArraySlots[i].RefCount;
                }
                return { i, m_Tex2DArraySlots[i].Generation, BindlessResourceDomain::Texture2DArray };
            }
        }
        if (m_Tex2DArrayFreeList.empty()) {
            ++m_Diagnostics.CapacityExhaustions;
            return { FallbackWhite2DArrayIndex, 1u, BindlessResourceDomain::Texture2DArray };
        }
        const uint32_t idx = m_Tex2DArrayFreeList.back();
        if (!m_Pool.UpdateTexture(m_DescriptorSet, 4u, idx, srv)) {
            return { FallbackWhite2DArrayIndex, 1u, BindlessResourceDomain::Texture2DArray };
        }
        m_Tex2DArrayFreeList.pop_back();
        auto& slot = m_Tex2DArraySlots[idx];
        slot.SRV = srv;
        slot.Lease = RHIDevice::Get().GetResources().AcquireNative(srv);
        slot.RefCount = 1u;
        slot.Occupied = true;
        slot.PendingRetire = false;
        ++m_Diagnostics.ActiveTextures2DArray;
        ++m_ResourceGeneration;
        return { idx, slot.Generation, BindlessResourceDomain::Texture2DArray };
    }

    BindlessResourceHandle RHIBindlessRegistry::RegisterTexture2DArray(const RHITexture& texture) {
        if (!texture.IsValid()) {
            return { FallbackWhite2DArrayIndex, 1u, BindlessResourceDomain::Texture2DArray };
        }
        return RegisterTexture2DArray(texture.GetSRV());
    }

    uint32_t RHIBindlessRegistry::ResolveTexture2DArrayIndex(BindlessResourceHandle handle) {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_Initialized || handle.Domain != BindlessResourceDomain::Texture2DArray || handle.Generation == 0u) {
            ++m_Diagnostics.MissingHandleLookups;
            return FallbackWhite2DArrayIndex;
        }
        if (handle.Index >= m_Tex2DArraySlots.size() || !m_Tex2DArraySlots[handle.Index].Occupied ||
            m_Tex2DArraySlots[handle.Index].PendingRetire ||
            m_Tex2DArraySlots[handle.Index].Generation != handle.Generation ||
            !m_Tex2DArraySlots[handle.Index].SRV) {
            ++m_Diagnostics.StaleHandleLookups;
            return FallbackWhite2DArrayIndex;
        }
        return handle.Index;
    }

    bool RHIBindlessRegistry::UnregisterTexture2DArrayDeferred(BindlessResourceHandle handle, RHICompletionToken inFlightToken) {
        if (!IsInitialized() || handle.Domain != BindlessResourceDomain::Texture2DArray ||
            handle.Index < 2u || handle.Index >= m_Tex2DArraySlots.size()) {
            return false;
        }
        std::lock_guard<std::mutex> lock(m_Mutex);
        TextureSlot& slot = m_Tex2DArraySlots[handle.Index];
        if (!slot.Occupied || slot.Generation != handle.Generation || slot.PendingRetire) {
            ++m_Diagnostics.StaleHandleLookups;
            KITE_CORE_WARN("RHIBindlessRegistry: stale UnregisterTexture2DArrayDeferred index={0} gen={1}",
                           handle.Index, handle.Generation);
            return false;
        }
        if (slot.RefCount > 1u) {
            --slot.RefCount;
            return true;
        }
        slot.RefCount = 0u;
        slot.PendingRetire = true;
        m_PendingRetirements.push_back({ BindlessResourceDomain::Texture2DArray, handle.Index, inFlightToken, std::move(slot.Lease) });
        ++m_ResourceGeneration;
        ReclaimRetiredSlotsLocked();
        return true;
    }

    BindlessResourceHandle RHIBindlessRegistry::RegisterTexture3D(nri::Descriptor* srv) {
        if (!IsInitialized() || !srv) {
            return { FallbackWhite3DIndex, 1u, BindlessResourceDomain::Texture3D };
        }
        std::lock_guard<std::mutex> lock(m_Mutex);
        ReclaimRetiredSlotsLocked();
        for (uint32_t i = 0u; i < static_cast<uint32_t>(m_Tex3DSlots.size()); ++i) {
            if (m_Tex3DSlots[i].Occupied && !m_Tex3DSlots[i].PendingRetire && m_Tex3DSlots[i].SRV == srv) {
                if (i >= 1u) {
                    ++m_Tex3DSlots[i].RefCount;
                }
                return { i, m_Tex3DSlots[i].Generation, BindlessResourceDomain::Texture3D };
            }
        }
        if (m_Tex3DFreeList.empty()) {
            ++m_Diagnostics.CapacityExhaustions;
            return { FallbackWhite3DIndex, 1u, BindlessResourceDomain::Texture3D };
        }
        const uint32_t idx = m_Tex3DFreeList.back();
        if (!m_Pool.UpdateTexture(m_DescriptorSet, 5u, idx, srv)) {
            return { FallbackWhite3DIndex, 1u, BindlessResourceDomain::Texture3D };
        }
        m_Tex3DFreeList.pop_back();
        auto& slot = m_Tex3DSlots[idx];
        slot.SRV = srv;
        slot.Lease = RHIDevice::Get().GetResources().AcquireNative(srv);
        slot.RefCount = 1u;
        slot.Occupied = true;
        slot.PendingRetire = false;
        ++m_Diagnostics.ActiveTextures3D;
        ++m_ResourceGeneration;
        return { idx, slot.Generation, BindlessResourceDomain::Texture3D };
    }

    BindlessResourceHandle RHIBindlessRegistry::RegisterTexture3D(const RHITexture& texture) {
        if (!texture.IsValid()) {
            return { FallbackWhite3DIndex, 1u, BindlessResourceDomain::Texture3D };
        }
        return RegisterTexture3D(texture.GetSRV());
    }

    uint32_t RHIBindlessRegistry::ResolveTexture3DIndex(BindlessResourceHandle handle) {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_Initialized || handle.Domain != BindlessResourceDomain::Texture3D || handle.Generation == 0u) {
            ++m_Diagnostics.MissingHandleLookups;
            return FallbackWhite3DIndex;
        }
        if (handle.Index >= m_Tex3DSlots.size() || !m_Tex3DSlots[handle.Index].Occupied ||
            m_Tex3DSlots[handle.Index].PendingRetire ||
            m_Tex3DSlots[handle.Index].Generation != handle.Generation ||
            !m_Tex3DSlots[handle.Index].SRV) {
            ++m_Diagnostics.StaleHandleLookups;
            return FallbackWhite3DIndex;
        }
        return handle.Index;
    }

    bool RHIBindlessRegistry::UnregisterTexture3DDeferred(BindlessResourceHandle handle, RHICompletionToken inFlightToken) {
        if (!IsInitialized() || handle.Domain != BindlessResourceDomain::Texture3D ||
            handle.Index < 1u || handle.Index >= m_Tex3DSlots.size()) {
            return false;
        }
        std::lock_guard<std::mutex> lock(m_Mutex);
        TextureSlot& slot = m_Tex3DSlots[handle.Index];
        if (!slot.Occupied || slot.Generation != handle.Generation || slot.PendingRetire) {
            ++m_Diagnostics.StaleHandleLookups;
            KITE_CORE_WARN("RHIBindlessRegistry: stale UnregisterTexture3DDeferred index={0} gen={1}",
                           handle.Index, handle.Generation);
            return false;
        }
        if (slot.RefCount > 1u) {
            --slot.RefCount;
            return true;
        }
        slot.RefCount = 0u;
        slot.PendingRetire = true;
        m_PendingRetirements.push_back({ BindlessResourceDomain::Texture3D, handle.Index, inFlightToken, std::move(slot.Lease) });
        ++m_ResourceGeneration;
        ReclaimRetiredSlotsLocked();
        return true;
    }

    BindlessResourceHandle RHIBindlessRegistry::RegisterTextureAuto(const RHITexture& texture, bool isArrayHint) {
        if (!texture.IsValid()) {
            return {};
        }
        const auto& desc = texture.GetDesc();
        if (desc.IsCubeMap) {
            return RegisterCubeTexture(texture);
        }
        if (desc.Is3D()) {
            return RegisterTexture3D(texture);
        }
        if (isArrayHint || desc.IsArray2D()) {
            return RegisterTexture2DArray(texture);
        }
        return RegisterTextureHandle(texture);
    }

    uint32_t RHIBindlessRegistry::ResolveTextureDomainIndex(BindlessResourceHandle handle) {
        switch (handle.Domain) {
            case BindlessResourceDomain::Texture2D:      return ResolveTexture2DIndex(handle);
            case BindlessResourceDomain::TextureCube:    return ResolveCubeTextureIndex(handle);
            case BindlessResourceDomain::Texture2DArray: return ResolveTexture2DArrayIndex(handle);
            case BindlessResourceDomain::Texture3D:      return ResolveTexture3DIndex(handle);
            default:                                     return 0u;
        }
    }

    bool RHIBindlessRegistry::IsNonFallbackTextureHandle(BindlessResourceHandle handle) noexcept {
        if (!handle.IsValid()) {
            return false;
        }
        switch (handle.Domain) {
            case BindlessResourceDomain::Texture2D:      return handle.Index >= 4u;
            case BindlessResourceDomain::Texture2DArray: return handle.Index >= (FallbackWhite2DArrayIndex + 2u);
            case BindlessResourceDomain::TextureCube:    return handle.Index >= 1u;
            case BindlessResourceDomain::Texture3D:      return handle.Index >= 1u;
            default:                                     return false;
        }
    }

    bool RHIBindlessRegistry::PopulateSpace9DescriptorSet(RHIDescriptorPool& targetPool,
                                                          nri::DescriptorSet* targetSet,
                                                          uint32_t rangeCount) {
        if (!IsInitialized() || !targetPool.IsValid() || !targetSet || rangeCount < 4u) {
            KITE_CORE_ERROR("PopulateSpace9DescriptorSet: invalid args init={} pool={} set={} ranges={}",
                IsInitialized(), targetPool.IsValid(), targetSet != nullptr, rangeCount);
            return false;
        }
        const uint32_t clampedRangeCount = std::min(rangeCount, kBindlessSpace9RangeCount);
        std::lock_guard<std::mutex> lock(m_Mutex);
        // PopulateSpace9DescriptorSet is called during pass Record() while an open frame
        // command buffer may already hold pending buffer states on BindlessMaterialHeap.
        // Do not reclaim retired slots here, as zeroing retired material records dirties
        // the heap and triggers an out-of-band standalone FlushMaterialHeapLocked() submit.
        // Retired slots are reclaimed before Record() via ReclaimRetiredSlots(),
        // FlushMaterialHeap(), and registration APIs.
        if (!FlushMaterialHeapLocked()) {
            KITE_CORE_ERROR("PopulateSpace9DescriptorSet: FlushMaterialHeapLocked failed");
            return false;
        }

        const auto setLease = RHIDevice::Get().GetResources().AcquireNative(targetSet);
        if (!setLease.IsLive()) {
            KITE_CORE_ERROR("PopulateSpace9DescriptorSet: targetSet lease not live");
            return false;
        }
        const auto h = setLease.GetHandle();
        const uint64_t setKey = (static_cast<uint64_t>(h.Slot) << 32) | h.Generation;
        const RHIResourceHandle matHeapHandle = m_MaterialHeapBuffer.GetHandle();
        const RHIResourceHandle paramHeapHandle = m_MaterialGraphParamHeapBuffer.GetHandle();
        const RHIResourceHandle reliefHeapHandle = m_MaterialReliefHeapBuffer.GetHandle();
        if (!ScopedRHIFault::CurrentHook() && IsRHIOperationAllowed("UpdateDescriptorRanges")) {
            if (const auto it = m_PopulatedSpace9Sets.find(setKey);
                it != m_PopulatedSpace9Sets.end() &&
                it->second.Epoch == h.Epoch &&
                it->second.ResourceGeneration == m_ResourceGeneration &&
                it->second.MaterialHeapHandle == matHeapHandle &&
                it->second.ParamHeapHandle == paramHeapHandle &&
                it->second.MaterialReliefHeapHandle == reliefHeapHandle &&
                it->second.RangeCount >= clampedRangeCount) {
                return true;
            }
        }

        auto black = RHIMaterial::GetDefaultBlackTexture();
        auto cubeFallback = RHIMaterial::GetDefaultPrefilterCubemap();
        auto whiteArrayFallback = RHIMaterial::GetDefaultWhiteTexture2DArray();
        auto white3DFallback = RHIMaterial::GetDefaultWhiteTexture3D();
        if (!black || !black->IsValid() || !cubeFallback || !cubeFallback->IsValid() ||
            !whiteArrayFallback || !whiteArrayFallback->IsValid() ||
            !white3DFallback || !white3DFallback->IsValid()) {
            return false;
        }

        const uint32_t tex2DCount = static_cast<uint32_t>(m_Tex2DSlots.size());
        std::vector<nri::Descriptor*> tex2Ds(tex2DCount, black->GetSRV());
        for (uint32_t i = 0u; i < tex2DCount; ++i) {
            if (m_Tex2DSlots[i].Occupied && !m_Tex2DSlots[i].PendingRetire && m_Tex2DSlots[i].SRV != nullptr) {
                tex2Ds[i] = m_Tex2DSlots[i].SRV;
            }
        }
        if (!targetPool.UpdateTextureRange(targetSet, 0u, 0u, tex2Ds)) {
            KITE_CORE_ERROR("PopulateSpace9DescriptorSet: UpdateTextureRange(tex2D, count={}) failed (inUse={})",
                tex2DCount, RHIDevice::Get().GetResources().IsInUse(setLease));
            return false;
        }

        const uint32_t cubeCount = static_cast<uint32_t>(m_CubeSlots.size());
        std::vector<nri::Descriptor*> cubes(cubeCount, cubeFallback->GetSRV());
        for (uint32_t i = 0u; i < cubeCount; ++i) {
            if (m_CubeSlots[i].Occupied && !m_CubeSlots[i].PendingRetire && m_CubeSlots[i].SRV != nullptr) {
                cubes[i] = m_CubeSlots[i].SRV;
            }
        }
        if (!targetPool.UpdateTextureRange(targetSet, 1u, 0u, cubes)) {
            KITE_CORE_ERROR("PopulateSpace9DescriptorSet: UpdateTextureRange(cube) failed");
            return false;
        }

        std::vector<nri::Descriptor*> space9HeapSRVs = {
            m_MaterialHeapBuffer.GetSRV(),
            m_MaterialGraphParamHeapBuffer.GetSRV(),
            m_MaterialReliefHeapBuffer.GetSRV()
        };
        if (!targetPool.UpdateBufferRange(targetSet, 2u, 0u, space9HeapSRVs)) {
            KITE_CORE_ERROR("PopulateSpace9DescriptorSet: UpdateBufferRange(heaps) failed");
            return false;
        }

        const uint32_t sampCount = std::max(8u, m_Budget.MaxSamplers);
        std::vector<nri::Descriptor*> samplers(sampCount, m_AnisoSampler.GetNative());
        samplers[SamplerAniso16xIndex] = m_AnisoSampler.GetNative();
        samplers[SamplerLinearClampIndex] = m_LinearClampSampler.GetNative();
        samplers[SamplerLinearRepeatIndex] = m_LinearRepeatSampler.GetNative();
        samplers[SamplerPointClampIndex] = m_PointClampSampler.GetNative();
        samplers[SamplerTrilinearRepeatIndex] = m_TrilinearRepeatSampler.GetNative();
        samplers[SamplerPointRepeatIndex] = m_PointRepeatSampler.GetNative();
        samplers[SamplerLinearMirrorIndex] = m_LinearMirrorSampler.GetNative();
        samplers[SamplerPointMirrorIndex] = m_PointMirrorSampler.GetNative();
        if (!targetPool.UpdateSamplerRange(targetSet, 3u, 0u, samplers)) {
            return false;
        }

        if (clampedRangeCount >= 5u) {
            const uint32_t tex2DArrayCount = static_cast<uint32_t>(m_Tex2DArraySlots.size());
            std::vector<nri::Descriptor*> tex2DArrays(tex2DArrayCount, whiteArrayFallback->GetSRV());
            for (uint32_t i = 0u; i < tex2DArrayCount; ++i) {
                if (m_Tex2DArraySlots[i].Occupied && !m_Tex2DArraySlots[i].PendingRetire && m_Tex2DArraySlots[i].SRV != nullptr) {
                    tex2DArrays[i] = m_Tex2DArraySlots[i].SRV;
                }
            }
            if (!targetPool.UpdateTextureRange(targetSet, 4u, 0u, tex2DArrays)) {
                return false;
            }
        }

        if (clampedRangeCount >= 6u) {
            const uint32_t tex3DCount = static_cast<uint32_t>(m_Tex3DSlots.size());
            std::vector<nri::Descriptor*> tex3Ds(tex3DCount, white3DFallback->GetSRV());
            for (uint32_t i = 0u; i < tex3DCount; ++i) {
                if (m_Tex3DSlots[i].Occupied && !m_Tex3DSlots[i].PendingRetire && m_Tex3DSlots[i].SRV != nullptr) {
                    tex3Ds[i] = m_Tex3DSlots[i].SRV;
                }
            }
            if (!targetPool.UpdateTextureRange(targetSet, 5u, 0u, tex3Ds)) {
                return false;
            }
        }

        m_PopulatedSpace9Sets[setKey] = { h.Epoch, m_ResourceGeneration, matHeapHandle, paramHeapHandle, reliefHeapHandle, clampedRangeCount };
        return true;
    }

    std::vector<nri::Descriptor*> RHIBindlessRegistry::CollectActiveTextureSRVs() const {
        std::vector<nri::Descriptor*> srvs;
        if (!IsInitialized()) return srvs;
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto black = RHIMaterial::GetDefaultBlackTexture();
        auto cubeFallback = RHIMaterial::GetDefaultPrefilterCubemap();
        auto whiteArrayFallback = RHIMaterial::GetDefaultWhiteTexture2DArray();
        auto white3DFallback = RHIMaterial::GetDefaultWhiteTexture3D();
        if (black && black->IsValid() && black->GetSRV()) srvs.push_back(black->GetSRV());
        if (cubeFallback && cubeFallback->IsValid() && cubeFallback->GetSRV()) srvs.push_back(cubeFallback->GetSRV());
        if (whiteArrayFallback && whiteArrayFallback->IsValid() && whiteArrayFallback->GetSRV()) srvs.push_back(whiteArrayFallback->GetSRV());
        if (white3DFallback && white3DFallback->IsValid() && white3DFallback->GetSRV()) srvs.push_back(white3DFallback->GetSRV());
        for (const auto& slot : m_Tex2DSlots) {
            if (slot.Occupied && !slot.PendingRetire && slot.SRV != nullptr) {
                srvs.push_back(slot.SRV);
            }
        }
        for (const auto& slot : m_CubeSlots) {
            if (slot.Occupied && !slot.PendingRetire && slot.SRV != nullptr) {
                srvs.push_back(slot.SRV);
            }
        }
        for (const auto& slot : m_Tex2DArraySlots) {
            if (slot.Occupied && !slot.PendingRetire && slot.SRV != nullptr) {
                srvs.push_back(slot.SRV);
            }
        }
        for (const auto& slot : m_Tex3DSlots) {
            if (slot.Occupied && !slot.PendingRetire && slot.SRV != nullptr) {
                srvs.push_back(slot.SRV);
            }
        }
        return srvs;
    }

    void RHIBindlessRegistry::ReclaimRetiredSlots() {
        std::lock_guard<std::mutex> lock(m_Mutex);
        ReclaimRetiredSlotsLocked();
    }

    void RHIBindlessRegistry::ReclaimRetiredSlotsLocked() {
        if (!m_Initialized || m_PendingRetirements.empty()) return;
        auto& device = RHIDevice::Get();
        device.PollCompletedSubmissions();
        const bool poolInUse = m_Pool.IsInUse();
        auto black = RHIMaterial::GetDefaultBlackTexture();
        auto cubeFallback = RHIMaterial::GetDefaultPrefilterCubemap();
        auto whiteArrayFallback = RHIMaterial::GetDefaultWhiteTexture2DArray();
        auto white3DFallback = RHIMaterial::GetDefaultWhiteTexture3D();

        size_t remaining = m_PendingRetirements.size();
        while (remaining-- > 0u) {
            DeferredRetirement item = std::move(m_PendingRetirements.front());
            m_PendingRetirements.pop_front();

            const bool tokenReady = !item.Token || device.IsCompleted(item.Token);
            if (!tokenReady || (item.Domain != BindlessResourceDomain::MaterialRecord &&
                                item.Domain != BindlessResourceDomain::MaterialGraphParamBlock && poolInUse)) {
                m_PendingRetirements.push_back(std::move(item));
                continue;
            }
            if (item.ReleaseLeaseOnly) {
                ++m_Diagnostics.ReclaimedRetirements;
                continue;
            }

            if (item.Domain == BindlessResourceDomain::Texture2D && item.Index >= 4u && item.Index < m_Tex2DSlots.size()) {
                if (black && m_Pool.UpdateTexture(m_DescriptorSet, 0u, item.Index, black->GetSRV())) {
                    TextureSlot& slot = m_Tex2DSlots[item.Index];
                    slot.SRV = nullptr;
                    slot.Lease.Reset();
                    slot.RefCount = 0u;
                    slot.Occupied = false;
                    slot.PendingRetire = false;
                    ++slot.Generation;
                    if (m_Diagnostics.ActiveTextures2D > 4u) --m_Diagnostics.ActiveTextures2D;
                    m_Tex2DFreeList.push_back(item.Index);
                    ++m_Diagnostics.ReclaimedRetirements;
                    ++m_ResourceGeneration;
                } else {
                    m_PendingRetirements.push_back(std::move(item));
                }
            } else if (item.Domain == BindlessResourceDomain::TextureCube && item.Index >= 1u && item.Index < m_CubeSlots.size()) {
                if (cubeFallback && m_Pool.UpdateTexture(m_DescriptorSet, 1u, item.Index, cubeFallback->GetSRV())) {
                    TextureSlot& slot = m_CubeSlots[item.Index];
                    slot.SRV = nullptr;
                    slot.Lease.Reset();
                    slot.RefCount = 0u;
                    slot.Occupied = false;
                    slot.PendingRetire = false;
                    ++slot.Generation;
                    if (m_Diagnostics.ActiveTexturesCube > 1u) --m_Diagnostics.ActiveTexturesCube;
                    m_CubeFreeList.push_back(item.Index);
                    ++m_Diagnostics.ReclaimedRetirements;
                    ++m_ResourceGeneration;
                } else {
                    m_PendingRetirements.push_back(std::move(item));
                }
            } else if (item.Domain == BindlessResourceDomain::Texture2DArray &&
                       item.Index >= 2u && item.Index < m_Tex2DArraySlots.size()) {
                if (whiteArrayFallback && m_Pool.UpdateTexture(m_DescriptorSet, 4u, item.Index, whiteArrayFallback->GetSRV())) {
                    TextureSlot& slot = m_Tex2DArraySlots[item.Index];
                    slot.SRV = nullptr;
                    slot.Lease.Reset();
                    slot.RefCount = 0u;
                    slot.Occupied = false;
                    slot.PendingRetire = false;
                    ++slot.Generation;
                    if (m_Diagnostics.ActiveTextures2DArray > 2u) --m_Diagnostics.ActiveTextures2DArray;
                    m_Tex2DArrayFreeList.push_back(item.Index);
                    ++m_Diagnostics.ReclaimedRetirements;
                    ++m_ResourceGeneration;
                } else {
                    m_PendingRetirements.push_back(std::move(item));
                }
            } else if (item.Domain == BindlessResourceDomain::Texture3D &&
                       item.Index >= 1u && item.Index < m_Tex3DSlots.size()) {
                if (white3DFallback && m_Pool.UpdateTexture(m_DescriptorSet, 5u, item.Index, white3DFallback->GetSRV())) {
                    TextureSlot& slot = m_Tex3DSlots[item.Index];
                    slot.SRV = nullptr;
                    slot.Lease.Reset();
                    slot.RefCount = 0u;
                    slot.Occupied = false;
                    slot.PendingRetire = false;
                    ++slot.Generation;
                    if (m_Diagnostics.ActiveTextures3D > 1u) --m_Diagnostics.ActiveTextures3D;
                    m_Tex3DFreeList.push_back(item.Index);
                    ++m_Diagnostics.ReclaimedRetirements;
                    ++m_ResourceGeneration;
                } else {
                    m_PendingRetirements.push_back(std::move(item));
                }
            } else if (item.Domain == BindlessResourceDomain::MaterialRecord && item.Index >= 1u && item.Index < m_MaterialSlots.size()) {
                MaterialSlot& slot = m_MaterialSlots[item.Index];
                slot.Record = {};
                slot.ReliefRecord = {};
                slot.Occupied = false;
                slot.PendingRetire = false;
                ++slot.Generation;
                if (m_Diagnostics.ActiveMaterials > 1u) --m_Diagnostics.ActiveMaterials;
                m_MaterialFreeList.push_back(item.Index);
                m_MaterialHeapShadow[item.Index] = {};
                m_MaterialReliefShadow[item.Index] = {};
                MarkMaterialSlotDirtyLocked(item.Index);
                ++m_Diagnostics.ReclaimedRetirements;
            } else if (item.Domain == BindlessResourceDomain::MaterialGraphParamBlock && item.Index < m_ParamBlockRanges.size()) {
                ParamBlockRange& range = m_ParamBlockRanges[item.Index];
                std::fill(m_ParamHeapShadow.begin() + range.Offset,
                          m_ParamHeapShadow.begin() + range.Offset + range.Size,
                          0u);
                range.Occupied = false;
                range.PendingRetire = false;
                ++range.Generation;
                if (range.Generation == 0u) range.Generation = 1u;
                if (m_Diagnostics.ActiveParamBlocks > 0u) --m_Diagnostics.ActiveParamBlocks;
                MarkParamRangeDirtyLocked(range.Offset, range.Size);
                ++m_Diagnostics.ReclaimedRetirements;
            }
        }
    }

    void RHIBindlessRegistry::Bind(nri::CommandBuffer* cmdBuffer, uint32_t setIndex) {
        if (!IsInitialized() || !cmdBuffer || !m_DescriptorSet) return;
        m_Pool.Bind(cmdBuffer);
        RHIDescriptorPool::BindDescriptorSet(cmdBuffer, setIndex, m_DescriptorSet, nri::BindPoint::GRAPHICS);
    }

    void RHIBindlessRegistry::BindCompute(nri::CommandBuffer* cmdBuffer, uint32_t setIndex) {
        if (!IsInitialized() || !cmdBuffer || !m_DescriptorSet) return;
        m_Pool.Bind(cmdBuffer);
        RHIDescriptorPool::BindDescriptorSet(cmdBuffer, setIndex, m_DescriptorSet, nri::BindPoint::COMPUTE);
    }

} // namespace Kite::RHI
