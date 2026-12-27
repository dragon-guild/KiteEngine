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

    void VFXTranslucentPass::ResolveMaterialGraphDraws(FrameSlot& activeSlot,
                                                       SceneFrameState& fs,
                                                       const RenderVFXSnapshot& vfx,
                                                       uint32_t width,
                                                       uint32_t height,
                                                       const std::shared_ptr<const RHITexture>& whiteTex,
                                                       const std::shared_ptr<const RHITexture>& flatNormal,
                                                       const std::shared_ptr<const RHITexture>& blackTex,
                                                       const std::shared_ptr<const RHITexture>& transparentBlackTex,
                                                       const std::shared_ptr<const RHITexture>& defaultIrr,
                                                       const std::shared_ptr<const RHITexture>& defaultPref,
                                                       const std::shared_ptr<const RHITexture>& defaultBRDF,
                                                       nri::Descriptor* softDepthSRV,
                                                       nri::Descriptor* opaqueColorSRV,
                                                       nri::Descriptor* fogIntSRV,
                                                       nri::Descriptor* fogMediaSRV,
                                                       nri::Descriptor* fogCBV,
                                                       ViewContext& viewCtx) {
        // M69-B0: Reuse cached GraphDraws/descriptor sets in steady state (0 pool resets,
        // 0 ResolveSurface calls, 0 PSO lookups, 0 steady-state descriptor writes).
        m_ScratchGraphFingerprints.clear();
        uint32_t graphCursor = 0u;
        bool poolResetPerformed = false;

        auto resolveGraphDescriptor = [&](const VFXPreparedDrawItem& draw,
                                          const RenderVFXEmitterBatch& batch,
                                          const RHIAutoPipelineLayout::DescriptorSetStorage& setDesc,
                                          const nri::DescriptorRangeDesc& range,
                                          const VFXGraphDrawResources& gres,
                                          const std::vector<PackedBufferData>* buffers,
                                          const ResolvedShaderSurface* surface) -> nri::Descriptor* {
            nri::Descriptor* desc = nullptr;
            const ShaderAddress address{setDesc.RegisterSpace, range.baseRegisterIndex};
            if (range.descriptorType == nri::DescriptorType::CONSTANT_BUFFER) {
                if (buffers) {
                    for (size_t bi = 0; bi < buffers->size(); ++bi) {
                        if ((*buffers)[bi].Address == address) desc = gres.ConstantBuffers[bi].GetCBV();
                    }
                }
                if (!desc && address == ShaderAddress{3, 0}) desc = fs.ForwardPass->GetLightBuffer().GetCBV();
                if (!desc && address == ShaderAddress{0, 4}) desc = fs.ShadowsPass->GetCascadedShadows().GetConstantsCBV();
                if (!desc && address == ShaderAddress{0, 5}) desc = fs.ShadowsPass->GetLocalShadows().GetConstantsCBV();
                if (!desc && address == ShaderAddress{0, 6}) desc = fs.EnvCoordinator->GetReflectionProbeBuffer().GetCBV();
                if (!desc && address == ShaderAddress{0, 7}) {
                    desc = (batch.BlendMode == VFXBlendMode::Additive && fs.AdditiveFogCBV) ? fs.AdditiveFogCBV : fogCBV;
                }
                if (!desc && address == ShaderAddress{0, 8}) {
                    desc = fs.ActiveForwardDDGICBV ? fs.ActiveForwardDDGICBV : m_DisabledDDGICBV.GetCBV();
                }
                if (!desc && address == ShaderAddress{0, 12}) {
                    desc = fs.ForwardPass ? fs.ForwardPass->GetWindConstantBuffer().GetCBV() : nullptr;
                }
            } else if (range.descriptorType == nri::DescriptorType::STRUCTURED_BUFFER && address.RegisterSpace == 3u) {
                if (address.RegisterIndex == 1u) desc = fs.ClusterHeaderSRV;
                else if (address.RegisterIndex == 2u) desc = fs.ClusterGridSRV;
                else if (address.RegisterIndex == 3u) desc = fs.ClusterIndicesSRV;
                else if (address.RegisterIndex == 4u) desc = fs.ClusterLightsSRV;
            } else if (range.descriptorType == nri::DescriptorType::STRUCTURED_BUFFER && address.RegisterSpace == 7u) {
                if (address.RegisterIndex == 0u) {
                    desc = (draw.IsGpuIndirect && draw.GpuParticlesBuffer)
                        ? draw.GpuParticlesBuffer->GetSRV() : activeSlot.ParticlesBuffer.GetSRV();
                } else if (address.RegisterIndex == 1u) {
                    desc = (draw.IsGpuIndirect && draw.GpuAliveIndicesBuffer)
                        ? draw.GpuAliveIndicesBuffer->GetSRV() : activeSlot.IndicesBuffer.GetSRV();
                } else if (address.RegisterIndex == 2u) {
                    if (draw.IsGpuIndirect && draw.GeometryMode == VFXGeometryMode::Ribbon && draw.GpuRibbonNodesBuffer) {
                        desc = draw.GpuRibbonNodesBuffer->GetSRV();
                    } else {
                        desc = activeSlot.RibbonNodesBuffer.IsValid()
                            ? activeSlot.RibbonNodesBuffer.GetSRV() : m_DummyRibbonBuffer.GetSRV();
                    }
                } else if (address.RegisterIndex == 3u) desc = activeSlot.HeadersBuffer.GetSRV();
                else if (address.RegisterIndex == 4u) {
                    desc = activeSlot.CustomDataBuffer.IsValid()
                        ? activeSlot.CustomDataBuffer.GetSRV() : m_DummyCustomDataBuffer.GetSRV();
                }
            } else if (range.descriptorType == nri::DescriptorType::TEXTURE) {
                if (surface) {
                    for (size_t ti = 0; ti < surface->Textures.size(); ++ti) {
                        if (surface->Textures[ti].Address == address) desc = gres.Textures[ti]->GetSRV();
                    }
                }
                if (!desc && address.RegisterSpace == 5u && address.RegisterIndex < 3u) {
                    desc = (address.RegisterIndex == 0u) ? fogIntSRV
                         : (address.RegisterIndex == 1u) ? fogMediaSRV
                         : whiteTex->GetSRV();
                }
                if (!desc && address.RegisterSpace == 4u) {
                    const auto& probePrefilters = fs.EnvCoordinator->GetActiveProbePrefilters();
                    const auto& probeOctahedrals = fs.EnvCoordinator->GetActiveProbeOctahedrals();
                    if (address.RegisterIndex == 0u || address.RegisterIndex == 1u) desc = whiteTex->GetSRV();
                    else if (address.RegisterIndex == 6u) desc = fs.ForwardPass->GetAreaLightLTC().IsValid() ? fs.ForwardPass->GetAreaLightLTC().GetSRV() : nullptr;
                    else if (address.RegisterIndex == 7u) desc = (fs.UseDDGI && fs.DDGIIrradTex && fs.DDGIIrradTex->IsValid()) ? fs.DDGIIrradTex->GetSRV() : whiteTex->GetSRV();
                    else if (address.RegisterIndex == 8u) desc = (fs.UseDDGI && fs.DDGIDistTex && fs.DDGIDistTex->IsValid()) ? fs.DDGIDistTex->GetSRV() : whiteTex->GetSRV();
                    else if (address.RegisterIndex >= 9u && address.RegisterIndex <= 12u) {
                        const uint32_t probeIdx = address.RegisterIndex - 9u;
                        const auto& octTex = probeIdx < probeOctahedrals.size() ? probeOctahedrals[probeIdx] : std::shared_ptr<RHITexture>{};
                        auto resolvedOct = (octTex && octTex->IsValid() && !fs.FeedbackFilter.IsFeedbackTexture(*octTex)) ? octTex : std::shared_ptr<RHITexture>{};
                        desc = resolvedOct ? resolvedOct->GetSRV() : blackTex->GetSRV();
                    } else if (address.RegisterIndex >= 13u && address.RegisterIndex <= 15u) desc = transparentBlackTex->GetSRV();
                    else if (address.RegisterIndex >= 2u && address.RegisterIndex < 2u + MaxActiveReflectionProbes) {
                        const uint32_t probeIdx = address.RegisterIndex - 2u;
                        const auto& probeTex = probeIdx < probePrefilters.size() ? probePrefilters[probeIdx] : std::shared_ptr<RHITexture>{};
                        auto resolvedProbe = (probeTex && probeTex->IsValid() && !fs.FeedbackFilter.IsFeedbackTexture(*probeTex)) ? probeTex : defaultPref;
                        desc = resolvedProbe ? resolvedProbe->GetSRV() : nullptr;
                    }
                }
                if (!desc && address.RegisterSpace == 2u) {
                    if (address.RegisterIndex == 0u) desc = defaultIrr->GetSRV();
                    else if (address.RegisterIndex == 1u) desc = defaultPref->GetSRV();
                    else if (address.RegisterIndex == 2u) desc = defaultBRDF->GetSRV();
                    else if (address.RegisterIndex == 3u) desc = fs.ShadowsPass->GetCascadedShadows().GetSRV();
                    else if (address.RegisterIndex == 4u) desc = fs.ShadowsPass->GetLocalShadows().GetSRV();
                    else if (address.RegisterIndex == 5u) desc = opaqueColorSRV;
                    else if (address.RegisterIndex == 6u) desc = softDepthSRV;
                }
            } else if (range.descriptorType == nri::DescriptorType::SAMPLER) {
                desc = m_GraphDefaultSampler.GetNative();
                if (address.RegisterSpace == 2u && address.RegisterIndex == 1u) desc = m_GraphShadowSampler.GetNative();
                else if (address.RegisterSpace == 2u && (address.RegisterIndex == 0u || address.RegisterIndex == 2u)) {
                    desc = m_GraphPolicySamplers.at(ShaderSamplerPolicy::LinearClamp).GetNative();
                }
                if (gres.Generation) {
                    for (const auto& samp : gres.Generation->BindingPlan.Samplers) {
                        if (samp.Address == address && samp.Policy != ShaderSamplerPolicy::Default) {
                            const auto it = m_GraphPolicySamplers.find(samp.Policy);
                            if (it == m_GraphPolicySamplers.end()) return nullptr;
                            desc = it->second.GetNative();
                        }
                    }
                }
            }
            return desc;
        };

        size_t di = 0u;
        while (di < m_PreparedDraws.size()) {
            auto& draw = m_PreparedDraws[di];
            const auto& batch = vfx.Batches[draw.BatchIndex];
            if (!batch.Material.UseMaterialGraph) {
                ++di;
                continue;
            }

            SelectedMaterialGraph selected;
            if (fs.ViewOverrides && fs.ViewOverrides->MaterialGraphGenerationOverride &&
                (batch.Material.MaterialPath == "__studio_private_preview__" || batch.Material.MaterialPath.empty())) {
                auto directGen = std::static_pointer_cast<const MaterialGraphReadyGeneration>(
                    fs.ViewOverrides->MaterialGraphGenerationOverride);
                if (directGen && directGen->DeviceEpoch == m_Device->GetEpoch() && directGen->Native) {
                    selected.Generation = std::move(directGen);
                } else {
                    selected.Diagnostic = "Preview Material Graph generation is not ready for the active device epoch.";
                }
            } else if (fs.ProgramCache && !batch.Material.MaterialPath.empty()) {
                selected = fs.ProgramCache->SelectMaterialGraph(batch.Material.MaterialPath, *m_Device, m_ScratchGraphFingerprints);
            } else {
                selected.Diagnostic = "Material Graph asset path is empty or program cache unavailable.";
            }

            // M69-B0: Async compile still in flight -> keep VFXParticleUber.hlsl placeholder silently.
            if (selected.IsPlaceholder) {
                ++di;
                continue;
            }

            const CustomReadyGeneration* nativePtr = selected.Generation ? selected.Generation->Native.get() : nullptr;
            bool hasModePass = false;
            const RHIPipelineLayout* modeLayout = nullptr;
            const RHIAutoPipelineLayout* modeAutoLayout = nullptr;
            const RHIShaderReflection* modeReflection = nullptr;
            if (nativePtr) {
                if (batch.GeometryMode == VFXGeometryMode::Ribbon) {
                    hasModePass = nativePtr->HasParticleRibbonPass;
                    modeLayout = nativePtr->ParticleRibbonPipelineLayout.get();
                    modeAutoLayout = &nativePtr->ParticleRibbonLayoutDescription;
                    modeReflection = &nativePtr->ParticleRibbonReflection;
                } else if (batch.GeometryMode == VFXGeometryMode::Mesh) {
                    hasModePass = nativePtr->HasParticleMeshPass;
                    modeLayout = nativePtr->ParticleMeshPipelineLayout.get();
                    modeAutoLayout = &nativePtr->ParticleMeshLayoutDescription;
                    modeReflection = &nativePtr->ParticleMeshReflection;
                } else {
                    hasModePass = nativePtr->HasParticleBillboardPass;
                    modeLayout = nativePtr->ParticleBillboardPipelineLayout.get();
                    modeAutoLayout = &nativePtr->ParticleBillboardLayoutDescription;
                    modeReflection = &nativePtr->ParticleBillboardReflection;
                }
            }

            if (nativePtr && !HasMaterialUsage(nativePtr->UsageMask, nativePtr->HasExplicitUsage, MaterialUsageFlag::Particles)) {
                if (RecordMissingMaterialUsageFallback(batch.Material.MaterialPath, MaterialUsageFlag::Particles)) {
                    viewCtx.Diagnostics().AddFallback(
                        "MATERIAL_USAGE_MISSING: MaterialGraph lacks required usage flag 'Particles'; skipping custom particle shader");
                }
                ++di;
                continue;
            }
            if (!selected.Generation || !nativePtr || !hasModePass || !modeLayout || !modeLayout->IsValid()) {
                viewCtx.Diagnostics().AddFallback("vfx_material_graph_fallback: " +
                    (selected.Diagnostic.empty() ? "generation unavailable" : selected.Diagnostic));
                ++di;
                continue;
            }

            const auto& generation = *selected.Generation;
            const auto& native = *nativePtr;
            const CullMode graphCull = ParseGraphCull(generation.Program.CullMode);
            if (batch.IsOpaqueOrCutoutMesh) {
                draw.Cull = graphCull;
            }

            const bool opaqueMesh = draw.IsOpaqueOrCutoutMesh;
            const bool wantSSR = opaqueMesh && (fs.UseSSR || fs.UsePlanarResolve);
            const bool wantSSS = opaqueMesh && fs.UseSSS;
            if (graphCursor < activeSlot.GraphDraws.size()) {
                auto& cached = activeSlot.GraphDraws[graphCursor];
                const bool keyMatch =
                    cached.Generation &&
                    cached.Pipeline &&
                    cached.Layout == modeLayout &&
                    cached.Sets.size() == modeAutoLayout->DescriptorSets.size() &&
                    cached.GenerationID == generation.ID &&
                    cached.DeviceEpoch == generation.DeviceEpoch &&
                    cached.ColorFormat == fs.SceneTargetFormat &&
                    cached.DepthFormat == fs.DepthFormat &&
                    cached.SampleCount == fs.SampleCount &&
                    cached.BlendMode == batch.BlendMode &&
                    cached.GeometryMode == batch.GeometryMode &&
                    cached.Cull == draw.Cull &&
                    cached.OpaqueMesh == opaqueMesh &&
                    cached.UseTAA == fs.UseTAA &&
                    cached.UseSSR == wantSSR &&
                    cached.UseSSS == wantSSS &&
                    cached.UseGTAO == fs.UseGTAO &&
                    cached.ReverseWinding == fs.ReverseWinding &&
                    cached.IsGpuIndirect == draw.IsGpuIndirect;
                if (keyMatch) {
                    if (cached.CachedInvTexSize.x > 0.0f && cached.CachedInvTexSize.y > 0.0f) {
                        auto* cbPtr = reinterpret_cast<VFXDrawConstants*>(
                            m_ScratchDrawCBBytes.data() + draw.DrawCBOffsetBytes);
                        if (cbPtr->AtlasAndRibbonParams.x <= 0.0f) {
                            cbPtr->AtlasAndRibbonParams.x = cached.CachedInvTexSize.x;
                            cbPtr->AtlasAndRibbonParams.y = cached.CachedInvTexSize.y;
                        }
                    }
                    if (cached.DrawConstantsCBIndex >= 0 &&
                        static_cast<size_t>(cached.DrawConstantsCBIndex) < cached.ConstantBuffers.size()) {
                        VFXDrawConstants graphCB{};
                        std::memcpy(&graphCB, m_ScratchDrawCBBytes.data() + draw.DrawCBOffsetBytes, sizeof(VFXDrawConstants));
                        graphCB.CameraNearFarScreen.z = 1.0f / static_cast<float>(std::max(1u, width));
                        graphCB.CameraNearFarScreen.w = 1.0f / static_cast<float>(std::max(1u, height));
                        (void)cached.ConstantBuffers[static_cast<size_t>(cached.DrawConstantsCBIndex)].UpdateData(&graphCB, sizeof(graphCB));
                    }
                    bool hitOk = true;
                    size_t flatIdx = 0u;
                    for (size_t setIndex = 0; setIndex < modeAutoLayout->DescriptorSets.size() && hitOk; ++setIndex) {
                        const auto& setDesc = modeAutoLayout->DescriptorSets[setIndex];
                        auto* set = cached.Sets[setIndex];
                        for (size_t rangeIndex = 0; rangeIndex < setDesc.Ranges.size(); ++rangeIndex) {
                            const auto& range = setDesc.Ranges[rangeIndex];
                            const ShaderAddress addr{setDesc.RegisterSpace, range.baseRegisterIndex};
                            const bool isStatic =
                                (range.descriptorType == nri::DescriptorType::CONSTANT_BUFFER &&
                                 ((addr.RegisterSpace == 0u && addr.RegisterIndex <= 2u) ||
                                  addr == ShaderAddress{0, 9} || addr == ShaderAddress{0, 11})) ||
                                (range.descriptorType == nri::DescriptorType::TEXTURE && addr.RegisterSpace == 1u) ||
                                (range.descriptorType == nri::DescriptorType::SAMPLER);
                            if (isStatic) {
                                ++flatIdx;
                                continue;
                            }
                            nri::Descriptor* d = resolveGraphDescriptor(draw, batch, setDesc, range, cached, nullptr, nullptr);
                            if (!d || flatIdx >= cached.BoundDescriptors.size()) {
                                hitOk = false;
                                break;
                            }
                            if (cached.BoundDescriptors[flatIdx] != d) {
                                const bool upd = (range.descriptorType == nri::DescriptorType::STRUCTURED_BUFFER)
                                    ? activeSlot.GraphDescriptorPool.UpdateStructuredBuffer(set, static_cast<uint32_t>(rangeIndex), 0u, d)
                                    : activeSlot.GraphDescriptorPool.UpdateTexture(set, static_cast<uint32_t>(rangeIndex), 0u, d);
                                if (!upd) { hitOk = false; break; }
                                cached.BoundDescriptors[flatIdx] = d;
                            }
                            ++flatIdx;
                        }
                    }
                    if (hitOk) {
                        draw.UseMaterialGraph = true;
                        draw.RenderResolution = VFXRenderResolution::Full;
                        draw.GraphDrawIndex = graphCursor++;
                        ++di;
                        continue;
                    }
                }
            }

            EngineMaterialValues engineValues;
            engineValues.Model = glm::mat4(1.0f);
            engineValues.ViewProjection = fs.SceneConstants.ViewProjection;
            engineValues.View = fs.SceneConstants.View;
            engineValues.Projection = fs.SceneConstants.Projection;
            engineValues.CameraPosition = fs.SceneConstants.CameraPosition;
            engineValues.SunDirection = fs.SceneConstants.SunDirection;
            engineValues.SunColor = fs.SceneConstants.SunColor;
            engineValues.SubsurfaceObjectKey = 0.0f;

            auto resolved = MaterialGraphRuntime::ResolveSurface(generation, MaterialGraphInstance{}, engineValues);
            const auto* surface = std::get_if<ResolvedShaderSurface>(&resolved);
            if (!surface) {
                const auto& err = std::get<MaterialBindingError>(resolved);
                viewCtx.Diagnostics().AddFallback("vfx_material_graph_fallback: " + err.Code + ": " + err.Message);
                ++di;
                continue;
            }

            nri::Pipeline* graphPipe = CreateCustomMaterialParticlePipeline(
                native, batch.BlendMode, fs.SceneTargetFormat, fs.DepthFormat, fs.SampleCount, false,
                batch.GeometryMode, false, graphCull, opaqueMesh,
                wantSSR, wantSSS, fs.ReverseWinding);
            RHIResourceLease pipeLease = graphPipe ? m_Device->GetResources().AcquireNative(graphPipe) : RHIResourceLease{};
            if (!graphPipe || !pipeLease.IsLive()) {
                viewCtx.Diagnostics().AddFallback("vfx_material_graph_fallback: particle pipeline unavailable");
                ++di;
                continue;
            }

            const auto& layoutDesc = *modeAutoLayout;
            if (graphCursor < activeSlot.GraphDraws.size()) {
                const auto& prev = activeSlot.GraphDraws[graphCursor];
                if ((prev.Layout != modeLayout || prev.Sets.size() != layoutDesc.DescriptorSets.size()) &&
                    !prev.Sets.empty() && !poolResetPerformed) {
                    activeSlot.GraphDescriptorPool.Reset();
                    for (auto& gd : activeSlot.GraphDraws) {
                        gd.Sets.clear();
                        gd.BoundDescriptors.clear();
                        gd.GenerationID = 0ull;
                    }
                    poolResetPerformed = true;
                    graphCursor = 0u;
                    di = 0u;
                    continue;
                }
            }

            if (graphCursor == activeSlot.GraphDraws.size()) {
                activeSlot.GraphDraws.emplace_back();
            }
            auto& gres = activeSlot.GraphDraws[graphCursor];
            gres.Generation = generation.Native;
            gres.Pipeline = graphPipe;
            gres.PipelineLease = std::move(pipeLease);
            gres.Layout = modeLayout;
            gres.Textures.clear();
            gres.ReactivePipeline = nullptr;
            gres.ReactivePipelineLease = {};
            gres.NormalPipeline = nullptr;
            gres.NormalPipelineLease = {};
            gres.GenerationID = generation.ID;
            gres.DeviceEpoch = generation.DeviceEpoch;
            gres.ColorFormat = fs.SceneTargetFormat;
            gres.DepthFormat = fs.DepthFormat;
            gres.SampleCount = fs.SampleCount;
            gres.BlendMode = batch.BlendMode;
            gres.GeometryMode = batch.GeometryMode;
            gres.Cull = draw.Cull;
            gres.OpaqueMesh = opaqueMesh;
            gres.UseTAA = fs.UseTAA;
            gres.UseSSR = wantSSR;
            gres.UseSSS = wantSSS;
            gres.UseGTAO = fs.UseGTAO;
            gres.ReverseWinding = fs.ReverseWinding;
            gres.IsGpuIndirect = draw.IsGpuIndirect;
            gres.DrawConstantsCBIndex = -1;
            gres.CachedInvTexSize = glm::vec2(0.0f);
            if (!opaqueMesh && fs.UseTAA) {
                nri::Pipeline* reactivePipe = CreateCustomMaterialParticlePipeline(
                    native, batch.BlendMode, nri::Format::R8_UNORM, fs.DepthFormat, fs.SampleCount, true,
                    batch.GeometryMode);
                if (reactivePipe) {
                    gres.ReactivePipeline = reactivePipe;
                    gres.ReactivePipelineLease = m_Device->GetResources().AcquireNative(reactivePipe);
                }
            }
            if (opaqueMesh && native.HasParticleNormalPass) {
                nri::Pipeline* normPipe = CreateCustomMaterialParticlePipeline(
                    native, batch.BlendMode, nri::Format::RGBA16_SFLOAT, fs.DepthFormat, fs.SampleCount, false,
                    VFXGeometryMode::Mesh, true, graphCull, fs.UseGTAO, false, false, fs.ReverseWinding);
                if (normPipe) {
                    gres.NormalPipeline = normPipe;
                    gres.NormalPipelineLease = m_Device->GetResources().AcquireNative(normPipe);
                }
            }

            bool ok = true;
            gres.Textures.reserve(surface->Textures.size());
            glm::vec2 graphInvTexSize(0.0f);
            for (const auto& req : surface->Textures) {
                std::shared_ptr<const RHITexture> t = req.Native;
                if (!t && fs.MaterialTextures && !req.ResolvedPath.empty()) {
                    t = fs.MaterialTextures->Get(req.ResolvedPath, req.Role == TextureRole::Color);
                }
                if (t && fs.FeedbackFilter.IsFeedbackTexture(*t)) {
                    t = t->GetDesc().IsCubeMap ? RHIMaterial::GetDefaultPrefilterCubemap() : RHIMaterial::GetDefaultBlackTexture();
                }
                if (!t) {
                    t = (req.Role == TextureRole::TangentNormal) ? flatNormal : whiteTex;
                }
                if (!t || !t->GetSRV()) {
                    ok = false;
                    break;
                }
                if (graphInvTexSize.x == 0.0f && !t->GetDesc().IsCubeMap &&
                    t->GetWidth() > 2u && t->GetHeight() > 2u) {
                    graphInvTexSize = glm::vec2(
                        1.0f / static_cast<float>(t->GetWidth()),
                        1.0f / static_cast<float>(t->GetHeight()));
                }
                gres.Textures.push_back(std::move(t));
            }
            if (!ok) {
                viewCtx.Diagnostics().AddFallback("vfx_material_graph_fallback: texture binding failed");
                ++di;
                continue;
            }
            gres.CachedInvTexSize = graphInvTexSize;

            if (graphInvTexSize.x > 0.0f && graphInvTexSize.y > 0.0f) {
                VFXDrawConstants* cbPtr = reinterpret_cast<VFXDrawConstants*>(
                    m_ScratchDrawCBBytes.data() + draw.DrawCBOffsetBytes);
                if (cbPtr->AtlasAndRibbonParams.x <= 0.0f) {
                    cbPtr->AtlasAndRibbonParams.x = graphInvTexSize.x;
                    cbPtr->AtlasAndRibbonParams.y = graphInvTexSize.y;
                }
            }

            auto buffers = surface->Constants.Buffers;
            for (const auto& reflected : modeReflection->ConstantBuffers) {
                if (reflected.Name == "EngineRefraction" && reflected.Space == 0 && reflected.BindPoint == 9) {
                    const bool exists = std::any_of(buffers.begin(), buffers.end(), [](const auto& b) {
                        return b.Address == ShaderAddress{0, 9};
                    });
                    if (!exists) {
                        const glm::vec4 frameData(
                            static_cast<float>(width),
                            static_cast<float>(height),
                            0.0f,
                            static_cast<float>(static_cast<uint8_t>(batch.BlendMode == VFXBlendMode::Additive
                                ? SurfaceType::Additive
                                : batch.BlendMode == VFXBlendMode::Cutout ? SurfaceType::Cutout : SurfaceType::Transparent)));
                        std::vector<uint8_t> bytes(sizeof(frameData), 0);
                        std::memcpy(bytes.data(), &frameData, sizeof(frameData));
                        buffers.push_back({"EngineRefraction", ShaderAddress{0, 9}, std::move(bytes)});
                    }
                } else if (reflected.Name == "VFXDrawConstantsBuffer" && reflected.Space == 0 && reflected.BindPoint == 11) {
                    std::vector<uint8_t> bytes(sizeof(VFXDrawConstants), 0);
                    std::memcpy(bytes.data(), m_ScratchDrawCBBytes.data() + draw.DrawCBOffsetBytes, sizeof(VFXDrawConstants));
                    auto* graphCB = reinterpret_cast<VFXDrawConstants*>(bytes.data());
                    graphCB->CameraNearFarScreen.z = 1.0f / static_cast<float>(std::max(1u, width));
                    graphCB->CameraNearFarScreen.w = 1.0f / static_cast<float>(std::max(1u, height));
                    gres.DrawConstantsCBIndex = static_cast<int32_t>(buffers.size());
                    buffers.push_back({"VFXDrawConstantsBuffer", ShaderAddress{0, 11}, std::move(bytes)});
                }
            }

            gres.ConstantBuffers.resize(buffers.size());
            for (size_t bi = 0; bi < buffers.size(); ++bi) {
                const size_t aligned = (buffers[bi].Bytes.size() + 255u) & ~size_t(255u);
                auto& buf = gres.ConstantBuffers[bi];
                if ((!buf.IsValid() || buf.GetDesc().Size < aligned) &&
                    !buf.Init(RHIBufferDesc::Constant(aligned, RHIMemoryLocation::HostUpload, "VFXGraphCB"))) {
                    ok = false;
                    break;
                }
                if (!buf.UpdateData(buffers[bi].Bytes.data(), buffers[bi].Bytes.size())) {
                    ok = false;
                    break;
                }
            }
            if (!ok) {
                viewCtx.Diagnostics().AddFallback("vfx_material_graph_fallback: cbuffer upload failed");
                ++di;
                continue;
            }

            if (gres.Sets.size() != layoutDesc.DescriptorSets.size()) {
                gres.Sets.clear();
                gres.Sets.reserve(layoutDesc.DescriptorSets.size());
                for (size_t setIndex = 0; setIndex < layoutDesc.DescriptorSets.size() && ok; ++setIndex) {
                    auto* set = activeSlot.GraphDescriptorPool.AllocateDescriptorSet(
                        *gres.Layout, static_cast<uint32_t>(setIndex));
                    if (!set) { ok = false; break; }
                    gres.Sets.push_back(set);
                }
            }
            gres.BoundDescriptors.clear();
            for (size_t setIndex = 0; setIndex < layoutDesc.DescriptorSets.size() && ok; ++setIndex) {
                auto* set = gres.Sets[setIndex];
                const auto& setDesc = layoutDesc.DescriptorSets[setIndex];
                for (size_t rangeIndex = 0; rangeIndex < setDesc.Ranges.size(); ++rangeIndex) {
                    const auto& range = setDesc.Ranges[rangeIndex];
                    nri::Descriptor* desc = resolveGraphDescriptor(draw, batch, setDesc, range, gres, &buffers, surface);
                    if (!desc || range.descriptorNum != 1u) {
                        ok = false;
                        break;
                    }
                    const bool updated = (range.descriptorType == nri::DescriptorType::STRUCTURED_BUFFER)
                        ? activeSlot.GraphDescriptorPool.UpdateStructuredBuffer(set, static_cast<uint32_t>(rangeIndex), 0u, desc)
                        : activeSlot.GraphDescriptorPool.UpdateTexture(set, static_cast<uint32_t>(rangeIndex), 0u, desc);
                    if (!updated) {
                        ok = false;
                        break;
                    }
                    gres.BoundDescriptors.push_back(desc);
                }
            }

            if (!ok) {
                gres.GenerationID = 0ull;
                viewCtx.Diagnostics().AddFallback("vfx_material_graph_fallback: descriptor set binding failed");
                ++di;
                continue;
            }

            draw.UseMaterialGraph = true;
            draw.RenderResolution = VFXRenderResolution::Full;
            draw.GraphDrawIndex = graphCursor++;
            ++di;
        }
    }

} // namespace Kite::Passes
