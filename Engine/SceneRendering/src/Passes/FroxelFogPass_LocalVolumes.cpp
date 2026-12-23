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

#include "FroxelFogPass_LocalVolumes.hpp"

#include <Kite/CustomMaterialProgram.hpp>
#include <Kite/MaterialTextureCache.hpp>
#include <Kite/RenderDiagnostics.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/MaterialInstance.hpp>
#include <Kite/MaterialVolumeDomain.hpp>
#include <Kite/Path.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>

namespace Kite::Passes {
namespace {

    struct alignas(16) LocalFogVolumeEvalCB {
        glm::mat4 WorldToLocal{ 1.0f };
        glm::vec4 ColorAndIntensity{ 1.0f };
        glm::vec4 ShapeParams{ 0.0f, 0.5f, 0.25f, 0.2f };
        glm::vec4 GridMinAndParamBase{ 0.0f };
        glm::vec4 GridMaxAndTime{ 0.0f };
        glm::vec4 EmissiveScaleAndFlags{ 1.0f, 4.0f, 0.0f, 0.0f };
        glm::vec4 Padding[7]{};
    };
    static_assert(sizeof(LocalFogVolumeEvalCB) == 256u, "LocalFogVolumeEvalCB must be 256 bytes");

    struct alignas(16) LocalFogClearCB {
        glm::uvec4 GridDims{ 0u };
        glm::uvec4 Padding[15]{};
    };
    static_assert(sizeof(LocalFogClearCB) == 256u, "LocalFogClearCB must be 256 bytes");

    RHI::RHIBufferDesc MakeReadbackBufferDesc(uint64_t size, const std::string& name) {
        RHI::RHIBufferDesc desc{};
        desc.Size = size;
        desc.Usage = RHI::RHIBufferUsage::None;
        desc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
        desc.DebugName = name;
        return desc;
    }

} // namespace

    bool LocalFogVolumeExecutor::Init(RHI::RHIDevice& device) {
        Shutdown();
        m_Device = &device;
        m_CachedDeviceEpoch = device.GetEpoch();
        m_Space9Budget = RHI::RHIBindlessRegistry::EvaluateTierBudget(device.GetCapabilities());

        if (!CompileClearShader() || !CreatePipelineLayoutsAndClearPSO() || !EnsurePoolInitialized()) {
            Shutdown();
            return false;
        }

        const auto telemDesc = RHI::RHIBufferDesc::Structured(
            4u, sizeof(uint32_t), true, RHI::RHIMemoryLocation::Device, "LocalFogTelemetryBuffer");
        if (!m_TelemetryBuffer.Init(telemDesc)) {
            KITE_CORE_ERROR("LocalFogVolumeExecutor: failed creating telemetry buffer");
            Shutdown();
            return false;
        }
        m_TelemetryBufferInitialized = false;

        for (uint32_t i = 0u; i < kFrameSlotCount; ++i) {
            if (!m_FrameClearCBs[i].Init(RHI::RHIBufferDesc::Constant(
                    sizeof(LocalFogClearCB), RHI::RHIMemoryLocation::HostUpload,
                    "LocalFogClearCB_" + std::to_string(i)))) {
                Shutdown();
                return false;
            }
            auto& slot = m_TelemetrySlots[i];
            if (!slot.Readback.Init(MakeReadbackBufferDesc(16u, "LocalFogTelemetryRB_" + std::to_string(i))) ||
                !slot.TimestampReadback.Init(MakeReadbackBufferDesc(16u, "LocalFogTimestampRB_" + std::to_string(i)))) {
                Shutdown();
                return false;
            }
            if (device.GetNRICore().CreateQueryPool) {
                nri::QueryPoolDesc qpDesc{};
                qpDesc.queryType = nri::QueryType::TIMESTAMP;
                qpDesc.capacity = 2u;
                nri::QueryPool* qp = nullptr;
                if (device.GetNRICore().CreateQueryPool(*device.GetNRIDevice(), qpDesc, qp) == nri::Result::SUCCESS) {
                    slot.QueryPool = qp;
                }
            }
        }

        m_Initialized = true;
        return true;
    }

    void LocalFogVolumeExecutor::Shutdown() {
        RetireAllResources({});
        m_RetiredLeases.clear();
        m_ReportedDiagnostics.clear();
        m_PreparedVolumes.clear();

        const bool deviceAlive = m_Device && m_Device->IsInitialized() && m_Device->GetEpoch() == m_CachedDeviceEpoch;
        for (uint32_t i = 0u; i < kFrameSlotCount; ++i) {
            auto& slot = m_TelemetrySlots[i];
            if (slot.QueryPool && deviceAlive && m_Device->GetNRICore().DestroyQueryPool) {
                m_Device->GetNRICore().DestroyQueryPool(slot.QueryPool);
            }
            slot.QueryPool = nullptr;
            slot.Readback.Shutdown();
            slot.TimestampReadback.Shutdown();
            slot.Token = {};
            slot.Pending = false;
            m_FrameClearCBs[i].Shutdown();
            for (auto& b : m_FrameEvalCBs[i]) b.Shutdown();
            m_FrameEvalCBs[i].clear();
        }
        m_TelemetryBuffer.Shutdown();
        m_TelemetryBufferInitialized = false;
        m_VolumeCountTex.reset();
        m_VolumeCountInitialized = false;

        m_Pool.Shutdown();
        m_ClearPSO = nullptr;
        m_ClearLayout.Shutdown();
        m_EvalLayout.Shutdown();
        m_ClearShader = {};
        m_FrameClearSets.fill(nullptr);
        m_FrameSpace2Sets.fill(nullptr);
        m_FrameSpace9Sets.fill(nullptr);
        m_FrameSlotTokens.fill({});
        m_Device = nullptr;
        m_HasPendingRecord = false;
        m_LatestTelemetry = {};
        m_Initialized = false;
    }

    bool LocalFogVolumeExecutor::CompileClearShader() {
        RHI::LoadedShaderSource loaded;
        std::string loadErr;
        if (!RHI::RHIShaderLibrary::Get().LoadShader("LocalFogClearCounters.hlsl", loaded, &loadErr)) {
            KITE_CORE_ERROR("LocalFogVolumeExecutor: LocalFogClearCounters.hlsl load failed: {}", loadErr);
            return false;
        }
        RHI::RHIShaderCompileDesc desc{};
        desc.Source = loaded.Source;
        desc.SourcePath = loaded.VirtualPath;
        desc.IncludeDirs = loaded.IncludeDirs;
        desc.EntryPoint = "CSClear";
        desc.Stage = RHI::RHIShaderStage::Compute;
        desc.ShaderModel = "6_0";
        desc.HLSLVersion = "2021";
        desc.Format = (m_Device->GetCapabilities().ActiveBackend == RHI::RHIType::Vulkan)
            ? RHI::RHIShaderFormat::SPIRV
            : RHI::RHIShaderFormat::DXIL;
        const auto res = RHI::RHIShaderCompiler::Get().Compile(desc);
        if (!res.Success || !res.Bytecode.IsValid()) {
            KITE_CORE_ERROR("LocalFogVolumeExecutor: clear shader compile failed: {}", res.ErrorMessage);
            return false;
        }
        m_ClearShader = res.Bytecode;
        return true;
    }

    bool LocalFogVolumeExecutor::CreatePipelineLayoutsAndClearPSO() {
        const nri::StageBits cs = nri::StageBits::COMPUTE_SHADER;

        // Clear layout: b0,space0 CB + space2 (u0=RWTexture3D<uint>, u1=RWStructuredBuffer<uint>)
        {
            nri::RootDescriptorDesc clearCB{ 0u, nri::DescriptorType::CONSTANT_BUFFER, cs };
            nri::DescriptorRangeDesc ranges[2]{};
            ranges[0] = { 0u, 1u, nri::DescriptorType::STORAGE_TEXTURE, cs, nri::DescriptorRangeBits::ALLOW_UPDATE_AFTER_SET };
            ranges[1] = { 1u, 1u, nri::DescriptorType::STORAGE_STRUCTURED_BUFFER, cs, nri::DescriptorRangeBits::ALLOW_UPDATE_AFTER_SET };
            nri::DescriptorSetDesc s2{ 2u, ranges, 2u, nri::DescriptorSetBits::ALLOW_UPDATE_AFTER_SET };

            nri::PipelineLayoutDesc pl{};
            pl.rootRegisterSpace = 0u;
            pl.rootDescriptors = &clearCB;
            pl.rootDescriptorNum = 1u;
            pl.descriptorSets = &s2;
            pl.descriptorSetNum = 1u;
            pl.shaderStages = cs;
            if (!m_ClearLayout.Init(pl)) {
                return false;
            }
            RHI::RHIComputePipelineDesc pdesc{};
            pdesc.Layout = &m_ClearLayout;
            pdesc.ComputeShader = m_ClearShader;
            m_ClearPSO = RHI::RHIPipelineCache::Get().GetOrCreateComputePipeline(pdesc);
            if (!m_ClearPSO) {
                return false;
            }
        }

        // Eval layout: b0/b2/b3 space0 + space2 (u0..u1 StorageTex, u2 StorageStructuredBuf) + space9 bindless
        {
            nri::RootDescriptorDesc roots[3]{
                { 0u, nri::DescriptorType::CONSTANT_BUFFER, cs },
                { 2u, nri::DescriptorType::CONSTANT_BUFFER, cs },
                { 3u, nri::DescriptorType::CONSTANT_BUFFER, cs }
            };
            nri::DescriptorRangeDesc s2Ranges[2]{};
            s2Ranges[0] = { 0u, 2u, nri::DescriptorType::STORAGE_TEXTURE, cs, nri::DescriptorRangeBits::ALLOW_UPDATE_AFTER_SET };
            s2Ranges[1] = { 2u, 1u, nri::DescriptorType::STORAGE_STRUCTURED_BUFFER, cs, nri::DescriptorRangeBits::ALLOW_UPDATE_AFTER_SET };

            std::array<nri::DescriptorRangeDesc, RHI::kBindlessSpace9RangeCount> s9Ranges{};
            RHI::RHIBindlessRegistry::FillSpace9DescriptorRanges(m_Space9Budget, s9Ranges, cs);

            nri::DescriptorSetDesc sets[2]{};
            sets[0] = { 2u, s2Ranges, 2u, nri::DescriptorSetBits::ALLOW_UPDATE_AFTER_SET };
            sets[1] = { 9u, s9Ranges.data(), static_cast<uint32_t>(s9Ranges.size()) };

            nri::PipelineLayoutDesc pl{};
            pl.rootRegisterSpace = 0u;
            pl.rootDescriptors = roots;
            pl.rootDescriptorNum = 3u;
            pl.descriptorSets = sets;
            pl.descriptorSetNum = 2u;
            pl.shaderStages = cs;
            if (!m_EvalLayout.Init(pl)) {
                return false;
            }
        }
        return true;
    }

    bool LocalFogVolumeExecutor::EnsurePoolInitialized() {
        if (m_Pool.IsValid()) return true;
        RHI::RHIDescriptorPoolDesc poolDesc = RHI::RHIDescriptorPoolDesc::Tier2Bindless(
            RHI::ComputeSpace9TextureDescriptorCount(m_Space9Budget) * kFrameSlotCount + 64u,
            kFrameSlotCount * 3u + 8u);
        poolDesc.MaxStorageTextures = kFrameSlotCount * 4u + 16u;
        poolDesc.MaxStorageStructuredBuffers = kFrameSlotCount * 4u + 16u;
        poolDesc.MaxStructuredBuffers = 16u * kFrameSlotCount;
        poolDesc.MaxSamplers = std::max(64u, (m_Space9Budget.MaxSamplers + 16u) * kFrameSlotCount);
        poolDesc.Flags = nri::DescriptorPoolBits::ALLOW_UPDATE_AFTER_SET;
        poolDesc.DebugName = "LocalFogVolumeDescPool";
        if (!m_Pool.Init(poolDesc)) {
            return false;
        }
        for (uint32_t i = 0u; i < kFrameSlotCount; ++i) {
            m_FrameClearSets[i] = m_Pool.AllocateDescriptorSet(m_ClearLayout, 0u);
            m_FrameSpace2Sets[i] = m_Pool.AllocateDescriptorSet(m_EvalLayout, 0u);
            m_FrameSpace9Sets[i] = m_Pool.AllocateDescriptorSet(m_EvalLayout, 1u);
            if (!m_FrameClearSets[i] || !m_FrameSpace2Sets[i] || !m_FrameSpace9Sets[i]) {
                return false;
            }
        }
        return true;
    }

    bool LocalFogVolumeExecutor::EnsureVolumeCountTexture(uint32_t w, uint32_t h, uint32_t d) {
        if (m_VolumeCountTex && m_VolumeCountTex->IsValid() &&
            m_VolumeCountTex->GetWidth() == w &&
            m_VolumeCountTex->GetHeight() == h &&
            m_VolumeCountTex->GetDepth() == d) {
            return true;
        }
        if (m_VolumeCountTex && m_LastSubmittedToken) {
            m_RetiredLeases.push_back({ m_LastSubmittedToken, { std::move(m_VolumeCountTex) } });
        }
        m_VolumeCountTex = std::make_shared<RHI::RHITexture>();
        auto desc = RHI::RHITextureDesc::StorageTexture3D(
            w, h, d, RHI::RHITextureFormat::R32_UINT, "LocalFogVolumeCount3D");
        desc.Usage = RHI::RHITextureUsage::Storage | RHI::RHITextureUsage::ShaderResource;
        if (!m_VolumeCountTex->Init(desc)) {
            m_VolumeCountTex.reset();
            return false;
        }
        m_VolumeCountInitialized = false;
        return true;
    }

    void LocalFogVolumeExecutor::PreResolveFrameVolumes(const RenderWorld& world,
                                                        MaterialTextureCache* materialTextures,
                                                        const CustomProgramCache* programCache,
                                                        float sceneTime,
                                                        RenderDiagnostics* diag) {
        PollRetiredLeases();
        PollCompletedTelemetry();
        m_PreparedVolumes.clear();
        m_SceneTime = sceneTime;
        m_LastActiveVolumeCount = 0u;
        m_LastDispatchedVolumeCount = 0u;
        m_LastFallbackCount = 0u;

        if (!m_Initialized) return;

        for (const auto& vol : world.LocalFogVolumes) {
            if (!vol.Enabled) continue;
            ++m_LastActiveVolumeCount;
            if (m_PreparedVolumes.size() >= kMaxLocalFogVolumesPerFrame) {
                continue;
            }
            const CachedVolumeMaterial* entry = nullptr;
            std::string errorMsg;
            if (!ResolveVolumeMaterial(vol, materialTextures, programCache, entry, errorMsg)) {
                ++m_LastFallbackCount;
                if (!errorMsg.empty() && m_ReportedDiagnostics.insert(errorMsg).second) {
                    KITE_CORE_WARN("LocalFogVolumeExecutor: {}", errorMsg);
                    if (diag) {
                        diag->AddFallback(errorMsg);
                    }
                }
                continue;
            }
            PreparedVolume pv{};
            pv.Volume = vol;
            pv.ComputePSO = entry->ComputePSO;
            pv.ParamByteOffset = entry->GraphParamByteOffset;
            for (const auto& tex : entry->TextureLeases) {
                if (tex && tex->IsValid()) {
                    pv.RequiredTextures.push_back(tex.get());
                }
            }
            m_PreparedVolumes.push_back(std::move(pv));
        }

        if (!m_PreparedVolumes.empty()) {
            RHI::RHIBindlessRegistry::Get().FlushMaterialHeap();
        }
    }

    RHI::RHITexture* LocalFogVolumeExecutor::EnsureVolumeCountTextureForDeclare(uint32_t w, uint32_t h, uint32_t d) {
        if (!m_Initialized || w == 0u || h == 0u || d == 0u) return nullptr;
        return EnsureVolumeCountTexture(w, h, d) ? m_VolumeCountTex.get() : nullptr;
    }

    bool LocalFogVolumeExecutor::Prepare(RenderGraph& graph,
                                         const char* passName,
                                         const RHI::RHITexture* scatteringTex) {
        if (!m_Initialized || m_PreparedVolumes.empty() || !scatteringTex || !scatteringTex->IsValid()) {
            return true;
        }
        if (!EnsurePoolInitialized() ||
            !EnsureVolumeCountTexture(scatteringTex->GetWidth(), scatteringTex->GetHeight(), scatteringTex->GetDepth())) {
            return false;
        }

        m_PreparedSlotIdx = m_FrameCursor % kFrameSlotCount;
        auto& bindless = RHI::RHIBindlessRegistry::Get();
        if (!bindless.IsInitialized()) return false;

        if (bindless.GetMaterialHeapBuffer().IsValid() &&
            !graph.DeclareBuffer(passName, bindless.GetMaterialHeapBuffer().AcquireLease(), RHI::RHIAccess::ShaderResourceRead)) {
            return false;
        }
        if (bindless.GetMaterialGraphParamHeapBuffer().IsValid() &&
            !graph.DeclareBuffer(passName, bindless.GetMaterialGraphParamHeapBuffer().AcquireLease(), RHI::RHIAccess::ShaderResourceRead)) {
            return false;
        }
        if (bindless.GetMaterialReliefHeapBuffer().IsValid() &&
            !graph.DeclareBuffer(passName, bindless.GetMaterialReliefHeapBuffer().AcquireLease(), RHI::RHIAccess::ShaderResourceRead)) {
            return false;
        }

        nri::Descriptor* scatteringSRV = scatteringTex->GetSRV();
        for (nri::Descriptor* srv : bindless.CollectActiveTextureSRVs()) {
            if (srv && srv != scatteringSRV) {
                if (!graph.DeclareRead(passName, srv)) {
                    return false;
                }
            }
        }

        if (!bindless.PopulateSpace9DescriptorSet(m_Pool, m_FrameSpace9Sets[m_PreparedSlotIdx])) {
            return false;
        }
        nri::Descriptor* clearStorageTex = m_VolumeCountTex->GetUAV();
        nri::Descriptor* telemUAV = m_TelemetryBuffer.GetUAV();
        nri::Descriptor* scatUAV = scatteringTex->GetUAV();
        if (!clearStorageTex || !telemUAV || !scatUAV) return false;

        if (!m_Pool.UpdateStorageTexture(m_FrameClearSets[m_PreparedSlotIdx], 0u, 0u, clearStorageTex) ||
            !m_Pool.UpdateStructuredBuffer(m_FrameClearSets[m_PreparedSlotIdx], 1u, 0u, telemUAV)) {
            return false;
        }
        nri::Descriptor* evalTexUAVs[2]{ scatUAV, clearStorageTex };
        if (!m_Pool.UpdateTextureRange(m_FrameSpace2Sets[m_PreparedSlotIdx], 0u, 0u, evalTexUAVs) ||
            !m_Pool.UpdateStructuredBuffer(m_FrameSpace2Sets[m_PreparedSlotIdx], 1u, 0u, telemUAV)) {
            return false;
        }

        auto& evalCBs = m_FrameEvalCBs[m_PreparedSlotIdx];
        while (evalCBs.size() < m_PreparedVolumes.size()) {
            RHI::RHIBuffer cb;
            if (!cb.Init(RHI::RHIBufferDesc::Constant(
                    sizeof(LocalFogVolumeEvalCB), RHI::RHIMemoryLocation::HostUpload,
                    "LocalFogEvalCB_" + std::to_string(m_PreparedSlotIdx) + "_" + std::to_string(evalCBs.size())))) {
                return false;
            }
            evalCBs.push_back(std::move(cb));
        }

        auto& tSlot = m_TelemetrySlots[m_PreparedSlotIdx];
        if (!graph.DeclareBuffer(passName, m_TelemetryBuffer.AcquireLease(),
                                 RHI::RHIAccess::ShaderResourceStorage | RHI::RHIAccess::CopySource,
                                 RenderGraph::Access::Write, m_TelemetryBufferInitialized, "LocalFogTelemetryBuffer") ||
            !graph.DeclareBuffer(passName, m_FrameClearCBs[m_PreparedSlotIdx].AcquireLease(),
                                 RHI::RHIAccess::ConstantBuffer, RenderGraph::Access::Read, true, "LocalFogClearCB") ||
            !graph.DeclareBuffer(passName, tSlot.Readback.AcquireLease(),
                                 RHI::RHIAccess::CopyDest, RenderGraph::Access::Write, true, "LocalFogTelemetryRB") ||
            !graph.DeclareBuffer(passName, tSlot.TimestampReadback.AcquireLease(),
                                 RHI::RHIAccess::CopyDest, RenderGraph::Access::Write, true, "LocalFogTimestampRB")) {
            return false;
        }
        for (size_t i = 0u; i < m_PreparedVolumes.size(); ++i) {
            if (!graph.DeclareBuffer(passName, evalCBs[i].AcquireLease(), RHI::RHIAccess::ConstantBuffer)) {
                return false;
            }
        }

        return true;
    }

    bool LocalFogVolumeExecutor::ComputeTightFroxelAABB(const RenderLocalFogVolume& vol,
                                                        const FroxelFogContract::FroxelShaderConstants& constants,
                                                        uint32_t gridW, uint32_t gridH, uint32_t gridD,
                                                        glm::uvec3& outMin, glm::uvec3& outMax) {
        const float nearZ = constants.FroxelDepthParams.y;
        const float farZ = constants.FroxelDepthParams.z;
        const float logRatio = constants.FroxelDepthParams.x;
        if (nearZ <= 0.0f || farZ <= nearZ || logRatio <= 0.0f || gridW == 0u || gridH == 0u || gridD == 0u) {
            return false;
        }

        const glm::vec3 halfExt = (vol.Shape == RenderLocalFogVolumeShape::Sphere)
            ? glm::vec3(vol.Radius)
            : vol.Extents;
        const glm::mat4 worldM = vol.WorldTransform * glm::scale(glm::mat4(1.0f), halfExt);
        const glm::mat4 viewM = glm::inverse(constants.InvView);
        const glm::mat4 projM = glm::inverse(constants.InvProjection);

        bool anyBehindNear = false;
        float minU = 1.0f, maxU = 0.0f;
        float minV = 1.0f, maxV = 0.0f;
        float minZ = std::numeric_limits<float>::max();
        float maxZ = 0.0f;

        for (int cx = 0; cx < 2; ++cx) {
            for (int cy = 0; cy < 2; ++cy) {
                for (int cz = 0; cz < 2; ++cz) {
                    const glm::vec4 localCorner(cx ? 1.0f : -1.0f, cy ? 1.0f : -1.0f, cz ? 1.0f : -1.0f, 1.0f);
                    const glm::vec4 viewPos = viewM * (worldM * localCorner);
                    const float vz = -viewPos.z;
                    minZ = std::min(minZ, vz);
                    maxZ = std::max(maxZ, vz);
                    if (vz <= nearZ * 1.001f) {
                        anyBehindNear = true;
                    } else {
                        const glm::vec4 clip = projM * viewPos;
                        if (std::abs(clip.w) > 1e-6f) {
                            const glm::vec2 ndc = glm::vec2(clip.x, clip.y) / clip.w;
                            const float u = ndc.x * 0.5f + 0.5f;
                            const float v = 0.5f - ndc.y * 0.5f;
                            minU = std::min(minU, u);
                            maxU = std::max(maxU, u);
                            minV = std::min(minV, v);
                            maxV = std::max(maxV, v);
                        } else {
                            anyBehindNear = true;
                        }
                    }
                }
            }
        }

        if (maxZ < nearZ || minZ > farZ) {
            return false;
        }
        if (anyBehindNear) {
            minU = 0.0f; maxU = 1.0f;
            minV = 0.0f; maxV = 1.0f;
        }
        if (maxU < 0.0f || minU > 1.0f || maxV < 0.0f || minV > 1.0f) {
            return false;
        }

        const float clampedMinU = std::clamp(minU, 0.0f, 1.0f);
        const float clampedMaxU = std::clamp(maxU, 0.0f, 1.0f);
        const float clampedMinV = std::clamp(minV, 0.0f, 1.0f);
        const float clampedMaxV = std::clamp(maxV, 0.0f, 1.0f);
        const float clampedMinZ = std::clamp(minZ, nearZ, farZ);
        const float clampedMaxZ = std::clamp(maxZ, nearZ, farZ);

        const float zSlice0 = std::clamp(std::log(clampedMinZ / nearZ) / logRatio * static_cast<float>(gridD), 0.0f, static_cast<float>(gridD - 1u));
        const float zSlice1 = std::clamp(std::log(clampedMaxZ / nearZ) / logRatio * static_cast<float>(gridD), 0.0f, static_cast<float>(gridD));

        outMin.x = static_cast<uint32_t>(std::max(0, static_cast<int>(std::floor(clampedMinU * gridW)) - 1));
        outMin.y = static_cast<uint32_t>(std::max(0, static_cast<int>(std::floor(clampedMinV * gridH)) - 1));
        outMin.z = static_cast<uint32_t>(std::max(0, static_cast<int>(std::floor(zSlice0)) - 1));
        outMax.x = std::min(gridW, static_cast<uint32_t>(std::ceil(clampedMaxU * gridW)) + 1u);
        outMax.y = std::min(gridH, static_cast<uint32_t>(std::ceil(clampedMaxV * gridH)) + 1u);
        outMax.z = std::min(gridD, static_cast<uint32_t>(std::ceil(zSlice1)) + 1u);
        return outMax.x > outMin.x && outMax.y > outMin.y && outMax.z > outMin.z;
    }

    bool LocalFogVolumeExecutor::RecordInlineInFogInject(
        RHI::RHICommandBuffer& cmd,
        const FroxelFogContract::FroxelShaderConstants& constants,
        nri::Descriptor* fogCBV,
        nri::Descriptor* lightCBV,
        const RHI::RHITexture& scatteringTex,
        uint32_t& dispatchCount) {
        if (!m_Initialized || m_PreparedVolumes.empty() || !fogCBV || !lightCBV || !m_VolumeCountTex) {
            return true;
        }
        const uint32_t gridW = scatteringTex.GetWidth();
        const uint32_t gridH = scatteringTex.GetHeight();
        const uint32_t gridD = scatteringTex.GetDepth();
        if (gridW == 0u || gridH == 0u || gridD == 0u) return false;

        const uint32_t slotIdx = m_PreparedSlotIdx;
        auto& clearCB = m_FrameClearCBs[slotIdx];
        auto& evalCBs = m_FrameEvalCBs[slotIdx];
        auto& tSlot = m_TelemetrySlots[slotIdx];

        LocalFogClearCB clearData{};
        clearData.GridDims = glm::uvec4(gridW, gridH, gridD, 0u);
        if (!clearCB.UpdateData(&clearData, sizeof(clearData))) {
            return false;
        }

        // Pre-clear barriers (RenderGraph already transitions m_VolumeCountTex to ShaderResourceStorage)
        {
            RHI::RHIBarrierGroup bg;
            bg.AddTexture(scatteringTex.GetNative(), RHI::RHIResourceLayout::ShaderResourceStorage, RHI::RHIResourceLayout::ShaderResourceStorage);
            bg.AddTexture(
                m_VolumeCountTex->GetNative(),
                RHI::RHIResourceLayout::ShaderResourceStorage,
                RHI::RHIResourceLayout::ShaderResourceStorage);
            bg.AddBuffer(
                m_TelemetryBuffer.GetNative(),
                m_TelemetryBufferInitialized ? RHI::RHIAccess::ShaderResourceStorage : RHI::RHIAccess::None,
                RHI::RHIAccess::ShaderResourceStorage,
                m_TelemetryBufferInitialized ? RHI::RHIPipelineStage::ComputeShader : RHI::RHIPipelineStage::None,
                RHI::RHIPipelineStage::ComputeShader);
            cmd.PipelineBarrier(bg);
            m_VolumeCountInitialized = true;
            m_TelemetryBufferInitialized = true;
        }

        const auto& core = m_Device->GetNRICore();
        if (tSlot.QueryPool && core.ResetQueries && core.CmdEndQuery) {
            core.ResetQueries(*tSlot.QueryPool, 0u, 2u);
            core.CmdEndQuery(*cmd.GetNative(), *tSlot.QueryPool, 0u);
        }

        // Keep alives
        cmd.KeepAlive(m_Pool.AcquireLease());
        cmd.KeepAlive(m_VolumeCountTex->AcquireLease());
        cmd.KeepAlive(m_TelemetryBuffer.AcquireLease());
        cmd.KeepAlive(clearCB.AcquireLease());
        auto& bindless = RHI::RHIBindlessRegistry::Get();
        if (bindless.GetMaterialHeapBuffer().IsValid()) cmd.KeepAlive(bindless.GetMaterialHeapBuffer().AcquireLease());
        if (bindless.GetMaterialGraphParamHeapBuffer().IsValid()) cmd.KeepAlive(bindless.GetMaterialGraphParamHeapBuffer().AcquireLease());
        if (bindless.GetMaterialReliefHeapBuffer().IsValid()) cmd.KeepAlive(bindless.GetMaterialReliefHeapBuffer().AcquireLease());

        // Clear counters
        m_Pool.Bind(cmd.GetNative());
        cmd.SetPipeline(m_ClearPSO);
        cmd.SetPipelineLayout(nri::BindPoint::COMPUTE, m_ClearLayout);
        cmd.SetRootDescriptor(0u, clearCB.GetCBV(), 0u, nri::BindPoint::COMPUTE);
        RHI::RHIDescriptorPool::BindDescriptorSet(cmd.GetNative(), 0u, m_FrameClearSets[slotIdx], nri::BindPoint::COMPUTE);
        cmd.Dispatch((gridW + 3u) / 4u, (gridH + 3u) / 4u, (gridD + 3u) / 4u);
        ++dispatchCount;

        // Barrier after clear
        {
            RHI::RHIBarrierGroup bg;
            bg.AddTexture(m_VolumeCountTex->GetNative(), RHI::RHIResourceLayout::ShaderResourceStorage, RHI::RHIResourceLayout::ShaderResourceStorage);
            bg.AddBuffer(
                m_TelemetryBuffer.GetNative(),
                RHI::RHIAccess::ShaderResourceStorage, RHI::RHIAccess::ShaderResourceStorage,
                RHI::RHIPipelineStage::ComputeShader, RHI::RHIPipelineStage::ComputeShader);
            cmd.PipelineBarrier(bg);
        }

        // Bind shared eval layout & descriptor sets
        cmd.SetPipelineLayout(nri::BindPoint::COMPUTE, m_EvalLayout);
        cmd.SetRootDescriptor(0u, fogCBV, 0u, nri::BindPoint::COMPUTE);
        cmd.SetRootDescriptor(1u, lightCBV, 0u, nri::BindPoint::COMPUTE);
        RHI::RHIDescriptorPool::BindDescriptorSet(cmd.GetNative(), 0u, m_FrameSpace2Sets[slotIdx], nri::BindPoint::COMPUTE);
        RHI::RHIDescriptorPool::BindDescriptorSet(cmd.GetNative(), 1u, m_FrameSpace9Sets[slotIdx], nri::BindPoint::COMPUTE);

        uint32_t dispatched = 0u;
        for (size_t i = 0u; i < m_PreparedVolumes.size(); ++i) {
            const auto& pv = m_PreparedVolumes[i];
            glm::uvec3 bMin{}, bMax{};
            if (!ComputeTightFroxelAABB(pv.Volume, constants, gridW, gridH, gridD, bMin, bMax)) {
                continue;
            }
            const glm::vec3 halfExt = (pv.Volume.Shape == RenderLocalFogVolumeShape::Sphere)
                ? glm::vec3(pv.Volume.Radius)
                : pv.Volume.Extents;
            LocalFogVolumeEvalCB cbData{};
            cbData.WorldToLocal = glm::inverse(pv.Volume.WorldTransform * glm::scale(glm::mat4(1.0f), halfExt));
            cbData.ColorAndIntensity = glm::vec4(pv.Volume.Color, pv.Volume.Intensity);
            cbData.ShapeParams = glm::vec4(
                pv.Volume.Shape == RenderLocalFogVolumeShape::Sphere ? 1.0f : 0.0f,
                pv.Volume.Density,
                pv.Volume.EdgeSoftness,
                pv.Volume.AnisotropyG);
            float paramBaseF = 0.0f;
            std::memcpy(&paramBaseF, &pv.ParamByteOffset, sizeof(float));
            cbData.GridMinAndParamBase = glm::vec4(
                static_cast<float>(bMin.x), static_cast<float>(bMin.y), static_cast<float>(bMin.z), paramBaseF);
            cbData.GridMaxAndTime = glm::vec4(
                static_cast<float>(bMax.x), static_cast<float>(bMax.y), static_cast<float>(bMax.z), m_SceneTime);
            cbData.EmissiveScaleAndFlags = glm::vec4(
                pv.Volume.EmissiveScale, static_cast<float>(kMaxLocalFogVolumesPerFroxel), 0.0f, 0.0f);

            auto& evalCB = evalCBs[i];
            if (!evalCB.UpdateData(&cbData, sizeof(cbData))) {
                return false;
            }
            cmd.KeepAlive(evalCB.AcquireLease());
            for (RHI::RHITexture* tex : pv.RequiredTextures) {
                if (tex && tex->IsValid()) cmd.KeepAlive(tex->AcquireLease());
            }

            if (dispatched > 0u) {
                RHI::RHIBarrierGroup bg;
                bg.AddTexture(scatteringTex.GetNative(), RHI::RHIResourceLayout::ShaderResourceStorage, RHI::RHIResourceLayout::ShaderResourceStorage);
                bg.AddTexture(m_VolumeCountTex->GetNative(), RHI::RHIResourceLayout::ShaderResourceStorage, RHI::RHIResourceLayout::ShaderResourceStorage);
                bg.AddBuffer(
                    m_TelemetryBuffer.GetNative(),
                    RHI::RHIAccess::ShaderResourceStorage, RHI::RHIAccess::ShaderResourceStorage,
                    RHI::RHIPipelineStage::ComputeShader, RHI::RHIPipelineStage::ComputeShader);
                cmd.PipelineBarrier(bg);
            }

            cmd.SetRootDescriptor(2u, evalCB.GetCBV(), 0u, nri::BindPoint::COMPUTE);
            cmd.SetPipeline(pv.ComputePSO);
            const uint32_t dx = bMax.x - bMin.x;
            const uint32_t dy = bMax.y - bMin.y;
            const uint32_t dz = bMax.z - bMin.z;
            cmd.Dispatch((dx + 3u) / 4u, (dy + 3u) / 4u, (dz + 3u) / 4u);
            ++dispatchCount;
            ++dispatched;
        }
        m_LastDispatchedVolumeCount = dispatched;

        // Telemetry copy back (non-blocking)
        {
            RHI::RHIBarrierGroup preCopy;
            preCopy.AddBuffer(
                m_TelemetryBuffer.GetNative(),
                RHI::RHIAccess::ShaderResourceStorage, RHI::RHIAccess::CopySource,
                RHI::RHIPipelineStage::ComputeShader, RHI::RHIPipelineStage::Copy);
            cmd.PipelineBarrier(preCopy);

            cmd.CopyBuffer(*tSlot.Readback.GetNative(), 0u, *m_TelemetryBuffer.GetNative(), 0u, 16u);
            cmd.KeepAlive(tSlot.Readback.AcquireLease());

            RHI::RHIBarrierGroup postCopy;
            postCopy.AddBuffer(
                m_TelemetryBuffer.GetNative(),
                RHI::RHIAccess::CopySource, RHI::RHIAccess::ShaderResourceStorage,
                RHI::RHIPipelineStage::Copy, RHI::RHIPipelineStage::ComputeShader);
            cmd.PipelineBarrier(postCopy);
        }

        if (tSlot.QueryPool && core.CmdEndQuery && core.CmdCopyQueries) {
            core.CmdEndQuery(*cmd.GetNative(), *tSlot.QueryPool, 1u);
            core.CmdCopyQueries(*cmd.GetNative(), *tSlot.QueryPool, 0u, 2u, *tSlot.TimestampReadback.GetNative(), 0ull);
            cmd.KeepAlive(tSlot.TimestampReadback.AcquireLease());
        }

        tSlot.ActiveVolumeCount = m_LastActiveVolumeCount;
        tSlot.DispatchedVolumeCount = m_LastDispatchedVolumeCount;
        tSlot.FallbackCount = m_LastFallbackCount;
        m_HasPendingRecord = true;
        return true;
    }

    void LocalFogVolumeExecutor::StampCompletion(RHI::RHICompletionToken token) {
        if (!m_HasPendingRecord || !token) return;
        m_LastSubmittedToken = token;
        m_FrameSlotTokens[m_PreparedSlotIdx] = token;
        auto& tSlot = m_TelemetrySlots[m_PreparedSlotIdx];
        tSlot.Token = token;
        tSlot.Pending = true;
        m_FrameCursor = (m_FrameCursor + 1u) % kFrameSlotCount;
        m_HasPendingRecord = false;
    }

    void LocalFogVolumeExecutor::PollCompletedTelemetry() const {
        if (!m_Device || !m_Device->IsInitialized()) return;
        const uint64_t tsFreq = m_Device->GetCapabilities().TimestampFrequencyHz;
        for (uint32_t i = 0u; i < kFrameSlotCount; ++i) {
            auto& slot = m_TelemetrySlots[i];
            if (!slot.Pending || !slot.Token || !m_Device->IsCompleted(slot.Token)) continue;

            LocalFogVolumeTelemetry out{};
            out.ActiveVolumeCount = slot.ActiveVolumeCount;
            out.DispatchedVolumeCount = slot.DispatchedVolumeCount;
            out.FallbackCount = slot.FallbackCount;

            if (slot.Readback.IsValid()) {
                if (const auto* ptr = static_cast<const uint32_t*>(slot.Readback.Map(0u, 16u))) {
                    out.EvaluatedFroxelVolumeCount = ptr[0];
                    out.SkippedOverlapCount = ptr[1];
                    slot.Readback.Unmap();
                }
            }
            if (slot.QueryPool && slot.TimestampReadback.IsValid() && tsFreq > 0ull) {
                if (const auto* ts = static_cast<const uint64_t*>(slot.TimestampReadback.Map(0u, 16u))) {
                    if (ts[1] >= ts[0]) {
                        out.GpuMs = (static_cast<double>(ts[1] - ts[0]) * 1000.0) / static_cast<double>(tsFreq);
                        out.HasValidGpuTimestamp = true;
                    }
                    slot.TimestampReadback.Unmap();
                }
            }
            m_LatestTelemetry = out;
            slot.Pending = false;
        }
    }

    LocalFogVolumeTelemetry LocalFogVolumeExecutor::GetLatestTelemetry() const {
        PollCompletedTelemetry();
        LocalFogVolumeTelemetry res = m_LatestTelemetry;
        if (m_LastFallbackCount > res.FallbackCount) {
            res.FallbackCount = m_LastFallbackCount;
        }
        return res;
    }

} // namespace Kite::Passes
