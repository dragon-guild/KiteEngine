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

#include "VFXTranslucentPassInternal.hpp"
#include <Kite/MaterialUsageFallback.hpp>

namespace Kite::Passes {
    using namespace Kite::RHI;
    using namespace Kite::Passes::Detail;


    bool VFXTranslucentPass::PrepareSharedGeometryAndDraws(SceneFrameState& fs,
                                                             bool useSoftDepth,
                                                             bool useFog,
                                                             RHITexture* softDepthTex,
                                                             uint32_t width,
                                                             uint32_t height,
                                                             ViewContext& viewCtx,
                                                             std::string& outError) {
        if (!m_Initialized || !fs.World || !fs.Camera || !fs.ForwardPass || !fs.EnvCoordinator) {
            outError = "VFXTranslucentPass: missing active frame state";
            return false;
        }
        if (m_PreparedGeometryThisView) {
            return true;
        }

        if (!m_PreparedThisView) {
            if (!BeginFrame()) {
                outError = "VFXTranslucentPass: failed to acquire idle frame slot";
                return false;
            }
            m_PreparedThisView = true;
            m_PreparedDraws.clear();
            m_ScratchParticles.clear();
            m_ScratchRibbonNodes.clear();
            m_ScratchRibbonIndices.clear();
            m_ScratchSortedIndices.clear();
            m_ScratchHeaders.clear();
            m_ScratchCustomData.clear();
            m_ScratchDrawCBBytes.clear();
            m_ScratchVelocityMatBytes.clear();
            m_Slots[m_ActiveSlot].RetainedMeshes.clear();
        }

        FrameSlot& activeSlot = m_Slots[m_ActiveSlot];
        const auto& vfx = fs.World->VFX;

        auto whiteTex = RHIMaterial::GetDefaultWhiteTexture();
        auto flatNormal = RHIMaterial::GetDefaultFlatNormalTexture();
        auto blackTex = RHIMaterial::GetDefaultBlackTexture();
        auto transparentBlackTex = RHIMaterial::GetDefaultTransparentBlackTexture();
        auto defaultIrr = fs.EnvCoordinator->ActiveIrradiance();
        if (!defaultIrr) defaultIrr = RHIMaterial::GetDefaultIrradianceCubemap();
        auto defaultPref = fs.EnvCoordinator->ActivePrefilter();
        if (!defaultPref) defaultPref = RHIMaterial::GetDefaultPrefilterCubemap();
        auto defaultBRDF = fs.EnvCoordinator->ActiveBRDF();
        if (!defaultBRDF) defaultBRDF = RHIMaterial::GetDefaultBRDFLUT();
        auto emptyFog = RHIMaterial::GetDefaultEmptyFroxelVolumeTexture();
        if (!whiteTex || !flatNormal || !blackTex || !transparentBlackTex || !defaultIrr || !defaultPref || !defaultBRDF || !emptyFog) {
            outError = "VFXTranslucentPass: default textures unavailable";
            return false;
        }

        nri::Descriptor* softDepthSRV = (useSoftDepth && softDepthTex && softDepthTex->IsValid())
            ? softDepthTex->GetSRV() : whiteTex->GetSRV();
        nri::Descriptor* opaqueColorSRV = blackTex->GetSRV();
        nri::Descriptor* fogIntSRV = (useFog && fs.FroxelIntegratedTex && fs.FroxelIntegratedTex->IsValid())
            ? fs.FroxelIntegratedTex->GetSRV() : emptyFog->GetSRV();
        nri::Descriptor* fogMediaSRV = (useFog && fs.ResolvedFogMediaTex && fs.ResolvedFogMediaTex->IsValid())
            ? fs.ResolvedFogMediaTex->GetSRV() : emptyFog->GetSRV();
        nri::Descriptor* fogCBV = (useFog && fs.TransparentFogCBV)
            ? fs.TransparentFogCBV : m_DisabledFogCBV.GetCBV();

        if (!vfx.IsEmpty()) {
            if (fs.SampleCount > 1 && vfx.AnySoftParticles()) {
                viewCtx.Diagnostics().AddFallback("vfx_soft_particles_disabled_msaa");
            }

            // Order translucent batches in both stages (PreTransparent + PostTransparent),
            // then append opaque/cutout 64B mesh particle batches
            m_ScratchBatchOrder.clear();
            m_ScratchPreOrder.clear();
            m_ScratchPostOrder.clear();
            VFXRenderPlanner::OrderBatchesForView(vfx, *fs.Camera, true, m_ScratchPreOrder);
            VFXRenderPlanner::OrderBatchesForView(vfx, *fs.Camera, false, m_ScratchPostOrder);
            m_ScratchBatchOrder.insert(m_ScratchBatchOrder.end(), m_ScratchPreOrder.begin(), m_ScratchPreOrder.end());
            m_ScratchBatchOrder.insert(m_ScratchBatchOrder.end(), m_ScratchPostOrder.begin(), m_ScratchPostOrder.end());
            for (uint32_t bi = 0; bi < static_cast<uint32_t>(vfx.Batches.size()); ++bi) {
                const auto& b = vfx.Batches[bi];
                if (b.IsOpaqueOrCutoutMesh && b.GeometryMode == VFXGeometryMode::Mesh &&
                    b.MeshView && b.MeshView->IsValid() && b.ParticleCount > 0 &&
                    VFXRenderPlanner::IsBatchVisibleForCamera(b, *fs.Camera)) {
                    m_ScratchBatchOrder.push_back(bi);
                }
            }

            const uint32_t batchCount = static_cast<uint32_t>(m_ScratchBatchOrder.size());
            if (batchCount > 0) {
                uint32_t totalParticlesRequested = 0;
                uint32_t totalRibbonNodesRequested = 0;
                uint32_t totalRibbonIndicesRequested = 0;
                uint32_t totalVelMatSlices = 0;
                for (uint32_t idx : m_ScratchBatchOrder) {
                    const auto& b = vfx.Batches[idx];
                    if (b.GeometryMode == VFXGeometryMode::Ribbon) {
                        totalRibbonNodesRequested += b.RibbonNodeCount;
                        totalRibbonIndicesRequested += b.RibbonIndexCount;
                    } else if (!b.IsGpuIndirect) {
                        totalParticlesRequested += b.ParticleCount;
                    }
                    if (b.IsOpaqueOrCutoutMesh) {
                        totalVelMatSlices += 1u;
                    }
                }

                bool allocFailed = false;
                if (!EnsureSlotParticleCapacity(activeSlot, std::max(1u, totalParticlesRequested), allocFailed)) {
                    if (!allocFailed) {
                        outError = "VFXTranslucentPass: particle buffer descriptor refresh failed";
                        return false;
                    }
                    viewCtx.Diagnostics().AddFallback("vfx_draw_skipped:buffer_growth_allocation_failed");
                }
                if (totalRibbonNodesRequested > 0 &&
                    (!EnsureSlotRibbonNodeCapacity(activeSlot, totalRibbonNodesRequested) ||
                     !EnsureSlotRibbonIndexCapacity(activeSlot, std::max(1u, totalRibbonIndicesRequested)))) {
                    outError = "VFXTranslucentPass: ribbon buffer allocation failed";
                    return false;
                }
                if (totalVelMatSlices > 0 && !EnsureSlotVelocityMatCapacity(activeSlot, totalVelMatSlices)) {
                    outError = "VFXTranslucentPass: velocity material buffer allocation failed";
                    return false;
                }

                const uint32_t maxFitParticles = activeSlot.ParticleCapacity;
                uint32_t particleCursor = 0;
                uint32_t indexCursor = 0;
                uint32_t ribbonNodeCursor = 0;
                uint32_t ribbonIndexCursor = 0;
                uint32_t headerCursor = 0;
                uint32_t customDataCursor = 0;
                uint32_t drawCursor = 0;
                uint32_t velMatCursor = 0;

                const glm::mat4& viewMat = fs.Camera->GetViewMatrix();
                const glm::vec4 camRight(viewMat[0][0], viewMat[1][0], viewMat[2][0], 0.0f);
                const glm::vec4 camUp(viewMat[0][1], viewMat[1][1], viewMat[2][1], 0.0f);
                const glm::vec4 camForward(-viewMat[0][2], -viewMat[1][2], -viewMat[2][2], 0.0f);
                const glm::vec4 camPosAndTime(fs.Camera->GetPosition(), 0.0f);
                const float rawDt = fs.ViewCtx ? fs.ViewCtx->GetInput().DeltaTime : (1.0f / 60.0f);
                const float frameDt = (rawDt > 0.0f && std::isfinite(rawDt)) ? rawDt : (1.0f / 60.0f);
                const bool softDepthAvailable = (useSoftDepth && softDepthTex && softDepthTex->IsValid());

                m_ScratchLocalIndices.clear();
                m_ScratchDrawCBBytes.resize(static_cast<size_t>(batchCount) * sizeof(VFXDrawConstants), 0);
                m_ScratchVelocityMatBytes.resize(static_cast<size_t>(std::max(1u, totalVelMatSlices)) * sizeof(RHIMaterialConstants), 0);

                for (uint32_t bOrderIdx : m_ScratchBatchOrder) {
                    const auto& batch = vfx.Batches[bOrderIdx];
                    if (batch.HeaderIndex >= vfx.EmitterHeaders.size()) continue;
                    const VFXEmitterHeader& batchHdr = vfx.EmitterHeaders[batch.HeaderIndex];

                    uint32_t batchBaseOffset = particleCursor;
                    uint32_t batchBaseIndexOffset = indexCursor;
                    uint32_t batchRibbonIndexCount = 0;
                    uint32_t batchRibbonIndexOffset = 0;
                    uint32_t batchCustomOffset = 0;
                    uint32_t batchCustomStride = 0;

                    const RHI::RHIBuffer* gpuParticlesBuf = nullptr;
                    const RHI::RHIBuffer* gpuAliveIndicesBuf = nullptr;
                    const RHI::RHIBuffer* gpuRibbonNodesBuf = nullptr;
                    const RHI::RHIBuffer* gpuRibbonIndicesBuf = nullptr;
                    const RHI::RHIBuffer* gpuIndirectArgsBuf = nullptr;

                    if (batch.GeometryMode == VFXGeometryMode::Ribbon && !batch.IsGpuIndirect) {
                        if (batch.RibbonNodeCount == 0 || batch.RibbonIndexCount == 0 ||
                            batch.RibbonNodeOffset + batch.RibbonNodeCount > vfx.RibbonNodes.size() ||
                            batch.RibbonIndexOffset + batch.RibbonIndexCount > vfx.RibbonIndices.size()) {
                            continue;
                        }
                        batchBaseOffset = ribbonNodeCursor;
                        batchRibbonIndexOffset = ribbonIndexCursor;
                        batchRibbonIndexCount = batch.RibbonIndexCount;

                        const size_t prevNSize = m_ScratchRibbonNodes.size();
                        m_ScratchRibbonNodes.resize(prevNSize + batch.RibbonNodeCount);
                        std::memcpy(m_ScratchRibbonNodes.data() + prevNSize,
                                    vfx.RibbonNodes.data() + batch.RibbonNodeOffset,
                                    static_cast<size_t>(batch.RibbonNodeCount) * sizeof(VFXRibbonNode));

                        const size_t prevRSize = m_ScratchRibbonIndices.size();
                        m_ScratchRibbonIndices.resize(prevRSize + batch.RibbonIndexCount);
                        std::memcpy(m_ScratchRibbonIndices.data() + prevRSize,
                                    vfx.RibbonIndices.data() + batch.RibbonIndexOffset,
                                    static_cast<size_t>(batch.RibbonIndexCount) * sizeof(uint32_t));

                        ribbonNodeCursor += batch.RibbonNodeCount;
                        ribbonIndexCursor += batch.RibbonIndexCount;
                    } else if (batch.IsGpuIndirect) {
                        VFXGpuPoolRenderView gpuView{};
                        if (batch.RequiresViewSort && fs.VFXViewPass && fs.ActiveVFXViewKey != 0ull) {
                            gpuView = fs.VFXViewPass->GetViewEmitterRenderView(fs.ActiveVFXViewKey, batch.GpuPoolKey);
                        }
                        if ((!gpuView.RenderParticlesBuffer || !gpuView.AliveIndicesBuffer || !gpuView.IndirectArgsBuffer) &&
                            fs.VFXSimPass) {
                            gpuView = fs.VFXSimPass->GetEmitterRenderView(batch.GpuPoolKey);
                        }
                        if (!gpuView.RenderParticlesBuffer || !gpuView.RenderParticlesBuffer->IsValid() ||
                            !gpuView.AliveIndicesBuffer || !gpuView.AliveIndicesBuffer->IsValid() ||
                            !gpuView.IndirectArgsBuffer || !gpuView.IndirectArgsBuffer->IsValid()) {
                            continue;
                        }
                        if (batch.GeometryMode == VFXGeometryMode::Mesh &&
                            (!batch.MeshView || !batch.MeshView->IsValid())) {
                            continue;
                        }
                        if (batch.GeometryMode == VFXGeometryMode::Ribbon) {
                            if (!gpuView.IsRibbon ||
                                !gpuView.RibbonNodesBuffer || !gpuView.RibbonNodesBuffer->IsValid() ||
                                !gpuView.RibbonIndicesBuffer || !gpuView.RibbonIndicesBuffer->IsValid()) {
                                continue;
                            }
                            batchRibbonIndexCount = 1u;
                            gpuRibbonNodesBuf = gpuView.RibbonNodesBuffer;
                            gpuRibbonIndicesBuf = gpuView.RibbonIndicesBuffer;
                        }
                        batchBaseOffset = 0u;
                        batchBaseIndexOffset = 0u;
                        gpuParticlesBuf = gpuView.RenderParticlesBuffer;
                        gpuAliveIndicesBuf = gpuView.AliveIndicesBuffer;
                        gpuIndirectArgsBuf = gpuView.IndirectArgsBuffer;
                        if (batch.MeshView) {
                            activeSlot.RetainedMeshes.push_back(batch.MeshView);
                        }
                    } else {
                        if (batch.ParticleCount == 0 ||
                            batch.ParticleOffset + batch.ParticleCount > vfx.Particles.size()) {
                            continue;
                        }
                        if (batch.GeometryMode == VFXGeometryMode::Mesh &&
                            (!batch.MeshView || !batch.MeshView->IsValid())) {
                            continue;
                        }
                        if (particleCursor + batch.ParticleCount > maxFitParticles) {
                            viewCtx.Diagnostics().AddFallback("vfx_draw_skipped:buffer_growth_allocation_failed");
                            continue;
                        }

                        const VFXRenderParticle* batchSrcParticles = vfx.Particles.data() + batch.ParticleOffset;
                        if (batch.IsOpaqueOrCutoutMesh) {
                            m_ScratchLocalIndices.resize(batch.ParticleCount);
                            for (uint32_t k = 0; k < batch.ParticleCount; ++k) m_ScratchLocalIndices[k] = k;
                        } else {
                            VFXRenderPlanner::BuildSortedIndices(
                                batchSrcParticles, batchHdr, batch, *fs.Camera, m_ScratchSortKeys, m_ScratchLocalIndices);
                        }

                        const size_t prevPSize = m_ScratchParticles.size();
                        m_ScratchParticles.resize(prevPSize + batch.ParticleCount);
                        std::memcpy(m_ScratchParticles.data() + prevPSize,
                                    batchSrcParticles,
                                    static_cast<size_t>(batch.ParticleCount) * sizeof(VFXRenderParticle));

                        const size_t prevISize = m_ScratchSortedIndices.size();
                        m_ScratchSortedIndices.resize(prevISize + m_ScratchLocalIndices.size());
                        std::memcpy(m_ScratchSortedIndices.data() + prevISize,
                                    m_ScratchLocalIndices.data(),
                                    m_ScratchLocalIndices.size() * sizeof(uint32_t));

                        if (batch.CustomDataCount >= batch.ParticleCount &&
                            batch.CustomDataOffset + batch.ParticleCount <= vfx.CustomData.size()) {
                            batchCustomOffset = customDataCursor;
                            batchCustomStride = 16u;
                            const size_t prevCSize = m_ScratchCustomData.size();
                            m_ScratchCustomData.resize(prevCSize + batch.ParticleCount);
                            std::memcpy(m_ScratchCustomData.data() + prevCSize,
                                        vfx.CustomData.data() + batch.CustomDataOffset,
                                        static_cast<size_t>(batch.ParticleCount) * sizeof(glm::vec4));
                            customDataCursor += batch.ParticleCount;
                        }

                        if (batch.MeshView) {
                            activeSlot.RetainedMeshes.push_back(batch.MeshView);
                        }

                        particleCursor += batch.ParticleCount;
                        indexCursor += static_cast<uint32_t>(m_ScratchLocalIndices.size());
                    }

                    m_ScratchHeaders.push_back(batchHdr);

                    auto texPtr = (batch.Material.UseTexture && fs.MaterialTextures && !batch.Material.TexturePath.empty())
                        ? fs.MaterialTextures->Get(batch.Material.TexturePath, true) : nullptr;
                    const bool isSixPoint = (batch.ShadingModel == VFXShadingModel::SixPointLightmap);
                    auto slot1Ptr = (isSixPoint && fs.MaterialTextures && !batch.Material.SixPointPosMapPath.empty())
                        ? fs.MaterialTextures->Get(batch.Material.SixPointPosMapPath, false)
                        : ((batch.Material.UseNormalMap && fs.MaterialTextures && !batch.Material.NormalMapPath.empty())
                            ? fs.MaterialTextures->Get(batch.Material.NormalMapPath, false) : nullptr);
                    auto slot2Ptr = (isSixPoint && fs.MaterialTextures && !batch.Material.SixPointNegMapPath.empty())
                        ? fs.MaterialTextures->Get(batch.Material.SixPointNegMapPath, false)
                        : ((batch.Material.UseFlowMap && fs.MaterialTextures && !batch.Material.FlowMapPath.empty())
                            ? fs.MaterialTextures->Get(batch.Material.FlowMapPath, false) : nullptr);
                    nri::Descriptor* texSRV = (texPtr && texPtr->IsValid()) ? texPtr->GetSRV() : nullptr;
                    nri::Descriptor* normSRV = (!isSixPoint && slot1Ptr && slot1Ptr->IsValid()) ? slot1Ptr->GetSRV() : nullptr;
                    nri::Descriptor* flowSRV = (!isSixPoint && slot2Ptr && slot2Ptr->IsValid()) ? slot2Ptr->GetSRV() : nullptr;
                    nri::Descriptor* sixPosSRV = (isSixPoint && slot1Ptr && slot1Ptr->IsValid()) ? slot1Ptr->GetSRV() : nullptr;
                    nri::Descriptor* sixNegSRV = (isSixPoint && slot2Ptr && slot2Ptr->IsValid()) ? slot2Ptr->GetSRV() : nullptr;

                    while (activeSlot.Space1Sets.size() <= drawCursor) {
                        nri::DescriptorSet* newSet = activeSlot.DescriptorPool.AllocateDescriptorSet(m_PipelineLayout, 0u);
                        if (!newSet) {
                            outError = "VFXTranslucentPass: failed to allocate space1 descriptor set";
                            return false;
                        }
                        activeSlot.Space1Sets.push_back(newSet);
                    }
                    nri::DescriptorSet* matSet = activeSlot.Space1Sets[drawCursor];
                    if (!activeSlot.DescriptorPool.UpdateTextureRange(matSet, 0u, 0u, {
                            texSRV ? texSRV : whiteTex->GetSRV(),
                            (slot1Ptr && slot1Ptr->IsValid()) ? slot1Ptr->GetSRV() : (isSixPoint ? whiteTex->GetSRV() : flatNormal->GetSRV()),
                            (slot2Ptr && slot2Ptr->IsValid()) ? slot2Ptr->GetSRV() : (isSixPoint ? whiteTex->GetSRV() : flatNormal->GetSRV())})) {
                        outError = "VFXTranslucentPass: failed to update space1 descriptor set";
                        return false;
                    }

                    const float invAtlasW = (texPtr && texPtr->IsValid() && texPtr->GetWidth() > 0)
                        ? (1.0f / static_cast<float>(texPtr->GetWidth())) : 0.0f;
                    const float invAtlasH = (texPtr && texPtr->IsValid() && texPtr->GetHeight() > 0)
                        ? (1.0f / static_cast<float>(texPtr->GetHeight())) : 0.0f;

                    VFXDrawConstants cb{};
                    cb.EmitterHeaderIdx = headerCursor;
                    cb.BaseParticleOffset = batchBaseOffset;
                    cb.BaseIndexOffset = batchBaseIndexOffset;
                    cb.RenderFlags = PackRenderFlags(batch, texSRV, normSRV, flowSRV, useSoftDepth, softDepthAvailable, sixPosSRV, sixNegSRV);
                    cb.FrameDeltaSeconds = frameDt;
                    cb.CustomDataStride = batchCustomStride;
                    cb.MaterialTint = batch.Material.BaseColor;
                    cb.MaterialEmission = glm::vec4(batch.Material.EmissiveColor, batch.Material.EmissiveIntensity);
                    cb.UVTransform = glm::vec4(batch.Material.UVScale, batch.Material.UVOffset);
                    cb.MaterialPBR = glm::vec4(
                        batch.Material.Roughness,
                        batch.Material.Metallic,
                        batch.Material.AO,
                        batch.Material.AlphaCutoff);
                    cb.CustomAxisAndSoft = glm::vec4(batch.CustomAxis, batch.SoftnessDistance);
                    const uint32_t resDiv = (batch.RenderResolution == VFXRenderResolution::Quarter)
                        ? 4u
                        : ((batch.RenderResolution == VFXRenderResolution::Half) ? 2u : 1u);
                    const uint32_t effW = std::max(1u, width / resDiv);
                    const uint32_t effH = std::max(1u, height / resDiv);
                    cb.CameraNearFarScreen = glm::vec4(
                        fs.Camera->GetNearClip(),
                        fs.Camera->GetFarClip(),
                        1.0f / static_cast<float>(effW),
                        1.0f / static_cast<float>(effH));
                    cb.CameraRight = camRight;
                    cb.CameraUp = camUp;
                    cb.CameraForward = camForward;
                    cb.CameraPosAndTime = camPosAndTime;
                    cb.CustomDataInfo = glm::uvec4(batchCustomOffset, 0u, 0u, 0u);
                    cb.AtlasAndRibbonParams = glm::vec4(
                        invAtlasW, invAtlasH,
                        batch.MaxMiterRatio,
                        batch.RibbonAxial ? 1.0f : 0.0f);
                    cb.FlowMapParams = glm::vec4(
                        std::max(0.0f, batch.Material.FlowMapStrength),
                        1.0f / std::max(1.0f, static_cast<float>(batch.TextureCols)),
                        1.0f / std::max(1.0f, static_cast<float>(batch.TextureRows)),
                        0.0f);
                    cb.ShadowAndDistortionParams = glm::vec4(
                        std::clamp(batch.ShadowStrength, 0.0f, 1.0f),
                        batch.HeatDistortionEnabled ? std::max(0.0f, batch.DistortionStrength) : 0.0f,
                        std::max(0.0f, batch.VolumetricSoftness),
                        0.0f);

                    const uint32_t cbOffset = drawCursor * static_cast<uint32_t>(sizeof(VFXDrawConstants));
                    std::memcpy(m_ScratchDrawCBBytes.data() + cbOffset, &cb, sizeof(VFXDrawConstants));

                    VFXPreparedDrawItem item{};
                    item.BatchIndex = bOrderIdx;
                    item.ParticleCount = batch.ParticleCount;
                    item.RibbonIndexCount = batchRibbonIndexCount;
                    item.RibbonIndexOffset = batchRibbonIndexOffset;
                    item.DrawCBOffsetBytes = cbOffset;
                    item.GeometryMode = batch.GeometryMode;
                    item.BlendMode = batch.BlendMode;
                    item.Cull = CullMode::None;
                    item.SortLayer = batch.SortLayer;
                    item.PreTransparent = !batch.IsOpaqueOrCutoutMesh && (batch.SortLayer < 0);
                    item.IsOpaqueOrCutoutMesh = batch.IsOpaqueOrCutoutMesh;
                    item.CastShadows = batch.CastShadows;
                    item.MeshView = batch.MeshView;
                    item.MaterialSet = matSet;
                    item.TextureSRV = texSRV ? texSRV : whiteTex->GetSRV();
                    item.NormalSRV = normSRV ? normSRV : flatNormal->GetSRV();
                    item.FlowMapSRV = flowSRV ? flowSRV : flatNormal->GetSRV();
                    item.IsGpuIndirect = batch.IsGpuIndirect;
                    item.RenderResolution = batch.RenderResolution;
                    item.GpuPoolKey = batch.GpuPoolKey;
                    item.GpuParticlesBuffer = gpuParticlesBuf;
                    item.GpuAliveIndicesBuffer = gpuAliveIndicesBuf;
                    item.GpuRibbonNodesBuffer = gpuRibbonNodesBuf;
                    item.GpuRibbonIndicesBuffer = gpuRibbonIndicesBuf;
                    item.GpuIndirectArgsBuffer = gpuIndirectArgsBuf;
                    if (item.IsGpuIndirect) {
                        uint32_t gpuSetIdx = 0u;
                        for (const auto& existing : m_PreparedDraws) {
                            if (existing.IsGpuIndirect) ++gpuSetIdx;
                        }
                        while (activeSlot.GpuSpace7Sets.size() <= gpuSetIdx) {
                            nri::DescriptorSet* gset = activeSlot.DescriptorPool.AllocateDescriptorSet(m_PipelineLayout, 3u);
                            if (!gset) {
                                outError = "VFXTranslucentPass: failed to allocate GPU indirect space7 descriptor set";
                                return false;
                            }
                            activeSlot.GpuSpace7Sets.push_back(gset);
                        }
                        item.GpuSpace7Set = activeSlot.GpuSpace7Sets[gpuSetIdx];
                    }

                    if (batch.IsOpaqueOrCutoutMesh && velMatCursor < totalVelMatSlices) {
                        RHIMaterialConstants velMat{};
                        const bool hasCutout = (batch.Material.AlphaCutoff > 0.0f);
                        velMat.UVTransform = glm::vec4(batch.Material.UVScale, batch.Material.UVOffset);
                        velMat.Flags.x = (texSRV != nullptr) ? 1u : 0u;
                        velMat.Flags.y = 1u;
                        velMat.Reserved[2] = glm::vec4(batch.Material.UVOffset, 0.0f, 0.0f);
                        velMat.Reserved[3] = glm::vec4(
                            batch.Material.BaseColor.a,
                            batch.Material.AlphaCutoff,
                            hasCutout ? 1.0f : 0.0f,
                            1.0f);
                        item.VelocityMatSliceOffset = velMatCursor * static_cast<uint32_t>(sizeof(RHIMaterialConstants));
                        std::memcpy(m_ScratchVelocityMatBytes.data() + item.VelocityMatSliceOffset,
                                    &velMat, sizeof(RHIMaterialConstants));
                        ++velMatCursor;
                    }

                    m_PreparedDraws.push_back(std::move(item));

                    headerCursor += 1u;
                    drawCursor += 1u;
                }

                ResolveMaterialGraphDraws(activeSlot, fs, vfx, width, height,
                                          whiteTex, flatNormal, blackTex, transparentBlackTex,
                                          defaultIrr, defaultPref, defaultBRDF,
                                          softDepthSRV, opaqueColorSRV, fogIntSRV, fogMediaSRV, fogCBV,
                                          viewCtx);

                // Perform bulk GPU buffer uploads after all DrawCB/Graph adjustments
                if (!m_PreparedDraws.empty()) {
                    if (!EnsureSlotIndexCapacity(activeSlot, std::max<uint32_t>(1u, static_cast<uint32_t>(m_ScratchSortedIndices.size()))) ||
                        !EnsureSlotHeaderCapacity(activeSlot, std::max<uint32_t>(1u, static_cast<uint32_t>(m_ScratchHeaders.size()))) ||
                        !EnsureSlotCustomDataCapacity(activeSlot, std::max<uint32_t>(1u, static_cast<uint32_t>(m_ScratchCustomData.size()))) ||
                        !EnsureSlotDrawCBCapacity(activeSlot, std::max<uint32_t>(1u, drawCursor))) {
                        outError = "VFXTranslucentPass: failed to allocate index/header/CBV buffers";
                        return false;
                    }

                    if (!m_ScratchParticles.empty() &&
                        !activeSlot.ParticlesBuffer.UpdateData(
                            m_ScratchParticles.data(),
                            m_ScratchParticles.size() * sizeof(VFXRenderParticle))) {
                        outError = "VFXTranslucentPass: failed to upload GPU particle buffer";
                        return false;
                    }
                    if (!m_ScratchSortedIndices.empty() &&
                        !activeSlot.IndicesBuffer.UpdateData(
                            m_ScratchSortedIndices.data(),
                            m_ScratchSortedIndices.size() * sizeof(uint32_t))) {
                        outError = "VFXTranslucentPass: failed to upload GPU particle index buffer";
                        return false;
                    }
                    if (!m_ScratchRibbonNodes.empty() &&
                        !activeSlot.RibbonNodesBuffer.UpdateData(
                            m_ScratchRibbonNodes.data(),
                            m_ScratchRibbonNodes.size() * sizeof(VFXRibbonNode))) {
                        outError = "VFXTranslucentPass: failed to upload GPU ribbon node buffer";
                        return false;
                    }
                    if (!m_ScratchRibbonIndices.empty() &&
                        !activeSlot.RibbonIndexBuffer.UpdateData(
                            m_ScratchRibbonIndices.data(),
                            m_ScratchRibbonIndices.size() * sizeof(uint32_t))) {
                        outError = "VFXTranslucentPass: failed to upload GPU ribbon index buffer";
                        return false;
                    }
                    if (!m_ScratchHeaders.empty() &&
                        !activeSlot.HeadersBuffer.UpdateData(
                            m_ScratchHeaders.data(),
                            m_ScratchHeaders.size() * sizeof(VFXEmitterHeader))) {
                        outError = "VFXTranslucentPass: failed to upload GPU header buffer";
                        return false;
                    }
                    if (!activeSlot.DrawCBVBuffer.UpdateData(
                            m_ScratchDrawCBBytes.data(),
                            static_cast<size_t>(drawCursor) * sizeof(VFXDrawConstants))) {
                        outError = "VFXTranslucentPass: failed to upload GPU draw constant buffer";
                        return false;
                    }
                    if (!m_ScratchCustomData.empty() &&
                        !activeSlot.CustomDataBuffer.UpdateData(
                            m_ScratchCustomData.data(),
                            m_ScratchCustomData.size() * sizeof(glm::vec4))) {
                        outError = "VFXTranslucentPass: failed to upload GPU particle custom data";
                        return false;
                    }
                    if (velMatCursor > 0 &&
                        !activeSlot.VelocityMatBuffer.UpdateData(
                            m_ScratchVelocityMatBytes.data(),
                            static_cast<size_t>(velMatCursor) * sizeof(RHIMaterialConstants))) {
                        outError = "VFXTranslucentPass: failed to upload GPU velocity material buffer";
                        return false;
                    }

                    nri::Descriptor* dummyRibbonSRV = activeSlot.RibbonNodesBuffer.IsValid()
                        ? activeSlot.RibbonNodesBuffer.GetSRV()
                        : m_DummyRibbonBuffer.GetSRV();
                    nri::Descriptor* dummyCustomSRV = activeSlot.CustomDataBuffer.IsValid()
                        ? activeSlot.CustomDataBuffer.GetSRV()
                        : m_DummyCustomDataBuffer.GetSRV();
                    for (const auto& draw : m_PreparedDraws) {
                        if (!draw.IsGpuIndirect || !draw.GpuSpace7Set ||
                            !draw.GpuParticlesBuffer || !draw.GpuAliveIndicesBuffer) {
                            continue;
                        }
                        nri::Descriptor* ribbonSRV =
                            (draw.GeometryMode == VFXGeometryMode::Ribbon && draw.GpuRibbonNodesBuffer)
                                ? draw.GpuRibbonNodesBuffer->GetSRV()
                                : dummyRibbonSRV;
                        if (!activeSlot.DescriptorPool.UpdateBufferRange(draw.GpuSpace7Set, 0u, 0u, {
                                draw.GpuParticlesBuffer->GetSRV(),
                                draw.GpuAliveIndicesBuffer->GetSRV(),
                                ribbonSRV,
                                activeSlot.HeadersBuffer.GetSRV(),
                                dummyCustomSRV})) {
                            outError = "VFXTranslucentPass: failed to update GPU indirect space7 descriptor set";
                            return false;
                        }
                    }
                }

                // Update space2, space3, and space5 sets for active slot
                nri::Descriptor* cascSRV = ResolveCascadeSRV(fs, *whiteTex);
                nri::Descriptor* localSRV = ResolveLocalShadowSRV(fs, *whiteTex);
                nri::Descriptor* cloudSRV = ResolveCloudShadowSRV(fs, *whiteTex);
                nri::Descriptor* liveOpaqueSRV = (fs.CopyRefraction && fs.OpaqueSceneColor && fs.OpaqueSceneColor->IsValid() && fs.OpaqueSceneColor->GetSRV())
                    ? fs.OpaqueSceneColor->GetSRV() : opaqueColorSRV;
                if (!activeSlot.DescriptorPool.UpdateTextureRange(activeSlot.Space2Set, 0u, 0u, {
                        defaultIrr->GetSRV(), defaultPref->GetSRV(), defaultBRDF->GetSRV(),
                        cascSRV, localSRV, liveOpaqueSRV, softDepthSRV}) ||
                    !activeSlot.DescriptorPool.UpdateTextureRange(activeSlot.Space5Set, 0u, 0u, {
                        fogIntSRV, fogMediaSRV, cloudSRV}) ||
                    !UpdateSpace3Set(activeSlot, fs)) {
                    outError = "VFXTranslucentPass: failed to update scene/fog/cluster descriptor sets";
                    return false;
                }

                activeSlot.NeedsCompletionStamp = true;
            }
        }

        m_PreparedGeometryThisView = true;
        return true;
    }

} // namespace Kite::Passes
