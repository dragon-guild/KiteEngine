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

#include "TransparentAndRefractionPass.hpp"
#include "ForwardOpaquePass.hpp"
#include "SceneDrawListBuilder.hpp"
#include "SceneFrameState.hpp"
#include "ShadowPass.hpp"
#include <Kite/RenderFrameBlackboard.hpp>
#include <Kite/VirtualShadowMapManager.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <algorithm>

namespace Kite::Passes {
    using namespace Kite::RHI;

    RenderPassResult TransparentAndRefractionPass::Configure(const RenderPassContext& context) {
        if (!m_Frame.has_value() || !m_Frame->Enabled) {
            return {RenderPassStatus::Disabled, "Transparent: disabled"};
        }
        if (!m_Frame->FrameState || !m_Frame->ForwardPass || !m_Frame->DrawListBuilder) {
            return RenderPassResult::Failed("Transparent: missing dependencies");
        }
        if (!context.World || !context.Camera || !context.Settings || !context.View ||
            !context.Graph || !context.Commands || !context.Commands->IsRecording()) {
            return RenderPassResult::Failed("Transparent: incomplete active frame context");
        }
        return {};
    }

    void TransparentAndRefractionPass::Declare(RenderGraph& graph) {
        if (!m_Frame.has_value() || !m_Frame->Enabled || !m_Frame->FrameState) return;
        const auto& b = *m_Frame;
        const auto& fs = *b.FrameState;
        using Layout = RHIResourceLayout;
        using Access = RenderGraph::Access;
        using Load = RenderGraph::Load;

        if (fs.CopyRefraction && b.EnableRefractionCopy) {
            std::vector<RenderGraph::Use> copyUses{
                {b.SceneColor, Layout::CopySource},
                {b.OpaqueColor, Layout::CopyDest, Access::Write}};
            if (b.NeedsDepthCopy) {
                copyUses.push_back({b.SceneDepth, Layout::CopySource});
                copyUses.push_back({b.OpaqueDepth, Layout::CopyDest, Access::Write});
            }
            graph.AddPass("RefractionCopy", std::move(copyUses));
        }

        auto appendSceneReads = [&](std::vector<RenderGraph::Use>& uses) {
            if (b.SceneDepthDSV) {
                uses.push_back({b.SceneDepth, Layout::DepthStencilWrite, Access::Write, Load::Load});
            }
            if (fs.Shadows.SampledLocalAtlas) uses.push_back({fs.Shadows.LocalShadowAtlas, Layout::ShaderResource});
            if (fs.Shadows.SampledCascadeAtlas) uses.push_back({fs.Shadows.CascadeAtlas, Layout::ShaderResource});
            if (fs.CopyRefraction && b.EnableRefractionCopy) {
                uses.push_back({b.OpaqueColor, Layout::ShaderResource});
                uses.push_back({b.OpaqueDepth, Layout::ShaderResource});
            }
            if (fs.UseFog) {
                uses.push_back({b.FogIntegrated, Layout::ShaderResource});
                uses.push_back({b.FogResolved, Layout::ShaderResource});
            }
            if (fs.UseFog && fs.Atmosphere && fs.Atmosphere->UsePhysicalAtmosphere &&
                fs.Atmosphere->AerialPerspectiveIntensity > 0.0f &&
                fs.Atmosphere->AerialPerspectiveRes != UINT32_MAX) {
                uses.push_back({fs.Atmosphere->AerialPerspectiveRes, Layout::ShaderResource});
                if (fs.Atmosphere->AerialTransmittanceRes != UINT32_MAX) {
                    uses.push_back({fs.Atmosphere->AerialTransmittanceRes, Layout::ShaderResource});
                }
            }
            if (fs.Atmosphere && fs.Atmosphere->UseCloudShadows && fs.Atmosphere->CloudShadowMapRes != UINT32_MAX) {
                uses.push_back({fs.Atmosphere->CloudShadowMapRes, Layout::ShaderResource});
            }
            if (fs.UseDDGI) {
                uses.push_back({b.DDGIOutput, Layout::ShaderResource});
                uses.push_back({b.DDGIDistanceOutput, Layout::ShaderResource});
            }
            if (fs.UseVSM && fs.ActiveVSMManager && fs.ActiveVSMManager->IsInitialized()) {
                const auto& vsmPoolTex = fs.ActiveVSMManager->GetPhysicalPagePoolTexture();
                if (vsmPoolTex.IsValid()) {
                    const auto vsmRes = graph.Import("VSMPhysicalPagePool", vsmPoolTex.GetNative(), true);
                    uses.push_back({vsmRes, Layout::ShaderResource, Access::Read});
                }
            }
        };

        std::vector<RenderGraph::Use> uses{{b.SceneColor, Layout::ColorAttachment, Access::Write, Load::Load}};
        appendSceneReads(uses);
        graph.AddPass("Transparent", std::move(uses));

        if (b.UseSeparateTranslucency && b.SeparateTranslucency != UINT32_MAX) {
            std::vector<RenderGraph::Use> sepUses{
                {b.SeparateTranslucency, Layout::ColorAttachment, Access::Write, Load::Clear}
            };
            appendSceneReads(sepUses);
            graph.AddPass("SeparateTranslucency", std::move(sepUses));
        }
    }

    RenderPassResult TransparentAndRefractionPass::Prepare(const RenderPassContext& context) {
        if (!m_Frame.has_value() || !m_Frame->Enabled || !m_Frame->FrameState) {
            return RenderPassResult::Failed("Transparent: missing frame binding");
        }
        m_Recorder.Reset(&context);
        auto& b = *m_Frame;
        auto& fs = *b.FrameState;
        auto& graph = *context.Graph;

        if (!fs.PrepareSceneQueues(graph)) {
            return RenderPassResult::Failed(fs.QueuesPrepareError.empty()
                ? "Transparent: scene queue preparation failed"
                : fs.QueuesPrepareError);
        }
        const bool updateFogSet = fs.UseFog && !fs.DrawList.TransparentQueue.empty();
        if (updateFogSet) {
            auto& resources = fs.Device->GetResources();
            nri::DescriptorSet* chosenSet = nullptr;
            for (auto* candidate : b.ForwardPass->GetForwardFogSets()) {
                if (!candidate) continue;
                auto lease = resources.AcquireNative(candidate);
                if (lease.IsLive() && !resources.IsInUse(lease)) {
                    chosenSet = candidate;
                    break;
                }
            }
            if (!chosenSet) {
                chosenSet = b.ForwardPass->GetDescriptorPool().AllocateDescriptorSet(b.ForwardPass->GetPipelineLayout(), 2);
                if (chosenSet) b.ForwardPass->GetForwardFogSets().push_back(chosenSet);
            }
            nri::Descriptor* cloudShadowSRV = (fs.Atmosphere && fs.Atmosphere->UseCloudShadows &&
                                               fs.Atmosphere->CloudShadowMapTex && fs.Atmosphere->CloudShadowMapTex->IsValid() &&
                                               fs.Atmosphere->CloudShadowMapTex->GetSRV())
                ? fs.Atmosphere->CloudShadowMapTex->GetSRV()
                : (RHI::RHIMaterial::GetDefaultWhiteTexture() ? RHI::RHIMaterial::GetDefaultWhiteTexture()->GetSRV() : nullptr);
            auto emptyFroxel = RHI::RHIMaterial::GetDefaultEmptyFroxelVolumeTexture();
            nri::Descriptor* emptyFroxelSRV = emptyFroxel ? emptyFroxel->GetSRV() : nullptr;
            nri::Descriptor* aerialSRV = (fs.Atmosphere && fs.Atmosphere->UsePhysicalAtmosphere &&
                                          fs.Atmosphere->AerialPerspectiveIntensity > 0.0f &&
                                          fs.Atmosphere->AerialPerspectiveLUT && fs.Atmosphere->AerialPerspectiveLUT->IsValid() &&
                                          fs.Atmosphere->AerialPerspectiveLUT->GetSRV())
                ? fs.Atmosphere->AerialPerspectiveLUT->GetSRV()
                : emptyFroxelSRV;
            nri::Descriptor* aerialTransSRV = (fs.Atmosphere && fs.Atmosphere->UsePhysicalAtmosphere &&
                                               fs.Atmosphere->AerialPerspectiveIntensity > 0.0f &&
                                               fs.Atmosphere->AerialTransmittanceLUT && fs.Atmosphere->AerialTransmittanceLUT->IsValid() &&
                                               fs.Atmosphere->AerialTransmittanceLUT->GetSRV())
                ? fs.Atmosphere->AerialTransmittanceLUT->GetSRV()
                : emptyFroxelSRV;
            if (!chosenSet || !cloudShadowSRV || !aerialSRV || !aerialTransSRV ||
                !b.ForwardPass->GetDescriptorPool().UpdateTextureRange(chosenSet, 0, 0,
                    { fs.FroxelIntegratedTex->GetSRV(), fs.ResolvedFogMediaTex->GetSRV(), cloudShadowSRV, aerialSRV, aerialTransSRV })) {
                return RenderPassResult::Failed("Transparent: volumetric fog descriptor allocation/update failed");
            }
            fs.TransparentFogSet = chosenSet;
        }
        if (!b.ForwardPass->UpdateActiveVSMDescriptors(fs.UseVSM ? fs.ActiveVSMManager : nullptr) ||
            !b.ForwardPass->UpdateActiveBindlessDescriptors()) {
            return RenderPassResult::Failed("Transparent: failed updating VSM/bindless descriptors");
        }
        nri::DescriptorSet* activeVsmSet = (fs.UseVSM && fs.ActiveVSMManager)
            ? b.ForwardPass->GetVSMDescriptorSet()
            : b.ForwardPass->GetVSMFallbackDescriptorSet();
        auto declarePassResources = [&](const char* passName) -> std::string {
            if (!fs.DeclareForwardPassReads(graph, passName)) {
                return std::string(passName) + ": forward resource declaration failed";
            }
            if (updateFogSet) {
                if (!graph.DeclareRead(passName, fs.TransparentFogCBV) ||
                    !graph.DeclareRead(passName, fs.TransparentFogSet)) {
                    return std::string(passName) + ": volumetric fog declaration failed";
                }
            } else {
                if (!graph.DeclareRead(passName, b.ForwardPass->GetForwardFogFallbackDescriptorSet()) ||
                    !graph.DeclareRead(passName, b.ForwardPass->GetOpaqueFogConstantBuffer().GetCBV())) {
                    return std::string(passName) + ": fallback fog declaration failed";
                }
            }
            if (!graph.DeclareRead(passName, b.ForwardPass->GetDefaultInstanceBuffer().GetCBV())) {
                return std::string(passName) + ": default instance buffer declaration failed";
            }
            if (activeVsmSet && !graph.DeclareRead(passName, activeVsmSet)) {
                return std::string(passName) + ": VSM descriptor set declaration failed";
            }
            if (auto* bindlessSet = b.ForwardPass->GetBindlessSpace9DescriptorSet()) {
                if (!graph.DeclareRead(passName, bindlessSet)) {
                    return std::string(passName) + ": bindless descriptor set declaration failed";
                }
            }
            auto& bindless = RHI::RHIBindlessRegistry::Get();
            if (bindless.IsInitialized()) {
                if (bindless.GetMaterialHeapBuffer().IsValid() &&
                    !graph.DeclareBuffer(passName, bindless.GetMaterialHeapBuffer().AcquireLease(), RHI::RHIAccess::ShaderResourceRead)) {
                    return std::string(passName) + ": bindless material heap declaration failed";
                }
                if (bindless.GetMaterialGraphParamHeapBuffer().IsValid() &&
                    !graph.DeclareBuffer(passName, bindless.GetMaterialGraphParamHeapBuffer().AcquireLease(), RHI::RHIAccess::ShaderResourceRead)) {
                    return std::string(passName) + ": bindless param heap declaration failed";
                }
                if (bindless.GetMaterialReliefHeapBuffer().IsValid() &&
                    !graph.DeclareBuffer(passName, bindless.GetMaterialReliefHeapBuffer().AcquireLease(), RHI::RHIAccess::ShaderResourceRead)) {
                    return std::string(passName) + ": bindless relief heap declaration failed";
                }
                for (nri::Descriptor* srv : bindless.CollectActiveTextureSRVs()) {
                    if (srv && !graph.DeclareRead(passName, srv)) {
                        return std::string(passName) + ": bindless texture declaration failed";
                    }
                }
            }
            return {};
        };
        if (const std::string err = declarePassResources("Transparent"); !err.empty()) {
            return RenderPassResult::Failed(err);
        }
        if (b.UseSeparateTranslucency && b.SeparateTranslucency != UINT32_MAX) {
            if (const std::string err = declarePassResources("SeparateTranslucency"); !err.empty()) {
                return RenderPassResult::Failed(err);
            }
        }
        return {};
    }

    RenderPassResult TransparentAndRefractionPass::Record(const RenderPassContext& context) {
        if (!m_Frame.has_value() || !m_Frame->FrameState || !context.Commands) {
            return RenderPassResult::Failed("Transparent: missing frame inputs");
        }
        m_Recorder.SetContext(&context);
        const auto& b = *m_Frame;
        auto& fs = *b.FrameState;
        fs.ObserveMaterialGenerationOnce();
        auto& commands = *context.Commands;

        if (fs.CopyRefraction && b.EnableRefractionCopy) {
            if (!m_Recorder.BeginPass("RefractionCopy") || !b.OpaqueSceneColor || !b.SceneTargetTexture ||
                (b.NeedsDepthCopy && (!b.OpaqueSceneDepth || !b.SceneDepthTexture))) {
                return RenderPassResult::Failed("RefractionCopy: recording failed");
            }
            commands.CopyTexture(*b.OpaqueSceneColor->GetNative(), nullptr, *b.SceneTargetTexture, nullptr);
            if (b.NeedsDepthCopy) {
                commands.CopyTexture(*b.OpaqueSceneDepth->GetNative(), nullptr, *b.SceneDepthTexture, nullptr);
            }
        }

        if (!m_Recorder.BeginPass("Transparent")) {
            return RenderPassResult::Failed("Transparent: begin pass failed");
        }

        nri::Descriptor* activeFogCBV = (fs.UseFog && !fs.DrawList.TransparentQueue.empty())
            ? fs.TransparentFogCBV
            : b.ForwardPass->GetOpaqueFogConstantBuffer().GetCBV();
        nri::DescriptorSet* activeFogSet = (fs.UseFog && !fs.DrawList.TransparentQueue.empty())
            ? fs.TransparentFogSet
            : b.ForwardPass->GetForwardFogFallbackDescriptorSet();

        nri::AttachmentDesc colorAttachment{};
        colorAttachment.descriptor = b.SceneTargetRTV;
        colorAttachment.loadOp = nri::LoadOp::LOAD;
        colorAttachment.storeOp = nri::StoreOp::STORE;
        nri::AttachmentDesc depthAttachment{};
        nri::RenderingDesc renderingDesc{};
        renderingDesc.colors = &colorAttachment;
        renderingDesc.colorNum = 1;
        if (b.SceneDepthDSV) {
            depthAttachment.descriptor = b.SceneDepthDSV;
            depthAttachment.loadOp = nri::LoadOp::LOAD;
            depthAttachment.storeOp = nri::StoreOp::STORE;
            renderingDesc.depth = depthAttachment;
        }

        const ViewPixelRect vpRect = b.ViewportPixelRect.IsEmpty()
            ? ViewPixelRect{0u, 0u, b.Width, b.Height}
            : b.ViewportPixelRect;
        m_Recorder.BeginRendering(renderingDesc);
        commands.SetViewport({
            static_cast<float>(vpRect.X),
            static_cast<float>(vpRect.Y),
            static_cast<float>(vpRect.Width),
            static_cast<float>(vpRect.Height),
            0.0f, 1.0f});
        commands.SetScissor({
            static_cast<int16_t>(vpRect.X),
            static_cast<int16_t>(vpRect.Y),
            static_cast<nri::Dim_t>(vpRect.Width),
            static_cast<nri::Dim_t>(vpRect.Height)});
        commands.SetPipelineLayout(nri::BindPoint::GRAPHICS, b.ForwardPass->GetPipelineLayout());
        b.ForwardPass->GetDescriptorPool().Bind(commands.GetNative());
        commands.SetRootDescriptor(0, b.ForwardPass->GetSceneConstantBuffer().GetCBV());
        commands.SetRootDescriptor(1, b.ForwardPass->GetLightBuffer().GetCBV());
        commands.SetRootDescriptor(3, fs.ShadowsPass->GetCascadedShadows().GetConstantsCBV());
        commands.SetRootDescriptor(4, fs.ShadowsPass->GetLocalShadows().GetConstantsCBV());
        commands.SetRootDescriptor(5, fs.EnvCoordinator->GetReflectionProbeBuffer().GetCBV());
        commands.SetRootDescriptor(6, activeFogCBV);
        commands.SetRootDescriptor(7, fs.ActiveForwardDDGICBV);
        commands.SetRootDescriptor(8, b.ForwardPass->GetDefaultInstanceBuffer().GetCBV());

        if (!fs.DrawList.TransparentQueue.empty()) {
            SceneDrawListBuilder::SortTransparentQueue(fs.DrawList);
            const ForwardDrawBindState drawBindState{
                &b.ForwardPass->GetPipelineLayout(),
                &b.ForwardPass->GetDescriptorPool(),
                b.ForwardPass->GetSceneConstantBuffer().GetCBV(),
                b.ForwardPass->GetLightBuffer().GetCBV(),
                fs.ShadowsPass->GetCascadedShadows().GetConstantsCBV(),
                fs.ShadowsPass->GetLocalShadows().GetConstantsCBV(),
                fs.EnvCoordinator->GetReflectionProbeBuffer().GetCBV(),
                activeFogCBV,
                fs.ActiveForwardDDGICBV,
                b.ForwardPass->GetDefaultInstanceBuffer().GetCBV(),
                b.ForwardPass->GetDDGICaptureOcclusionSet(),
                activeFogSet,
                fs.Skinning.ForwardSkinningSet,
                fs.Skinning.DrawConstantsCBV,
                fs.ActiveClusteredLightSet ? fs.ActiveClusteredLightSet : b.ForwardPass->GetClusteredLightFallbackDescriptorSet(),
                (fs.UseVSM && fs.ActiveVSMManager) ? b.ForwardPass->GetVSMDescriptorSet() : b.ForwardPass->GetVSMFallbackDescriptorSet(),
                b.ForwardPass->GetBindlessSpace9DescriptorSet()};

            uint32_t localDraws = 0, localEntities = 0;
            uint64_t localBytes = 0;
            uint32_t& drawRef = fs.DrawCallCount ? *fs.DrawCallCount : localDraws;
            uint32_t& entityRef = fs.RenderedEntityCount ? *fs.RenderedEntityCount : localEntities;
            uint64_t& byteRef = fs.StreamedTransformBytes ? *fs.StreamedTransformBytes : localBytes;

            const auto mainFilter = b.UseSeparateTranslucency
                ? SceneDrawListBuilder::TransparentPassFilter::BeforeDOFOnly
                : SceneDrawListBuilder::TransparentPassFilter::All;
            if (!b.DrawListBuilder->RenderTransparentQueue(commands, fs.DrawList, drawBindState, m_Recorder,
                                                           drawRef, entityRef, byteRef, mainFilter)) {
                m_Recorder.EndRendering();
                return RenderPassResult::Failed("Transparent: draw recording failed");
            }
        }

        m_Recorder.EndRendering();

        if (b.UseSeparateTranslucency && b.SeparateTranslucencyTexture && b.SeparateTranslucencyTexture->GetRTV()) {
            if (!m_Recorder.BeginPass("SeparateTranslucency")) {
                return RenderPassResult::Failed("SeparateTranslucency: begin pass failed");
            }
            nri::AttachmentDesc sepColorAttachment{};
            sepColorAttachment.descriptor = b.SeparateTranslucencyTexture->GetRTV();
            sepColorAttachment.loadOp = nri::LoadOp::CLEAR;
            sepColorAttachment.storeOp = nri::StoreOp::STORE;
            sepColorAttachment.clearValue.color.f = {0.0f, 0.0f, 0.0f, 1.0f};
            nri::RenderingDesc sepRenderingDesc{};
            sepRenderingDesc.colors = &sepColorAttachment;
            sepRenderingDesc.colorNum = 1;
            if (b.SceneDepthDSV) {
                sepRenderingDesc.depth = depthAttachment;
            }
            m_Recorder.BeginRendering(sepRenderingDesc);
            commands.SetViewport({
                static_cast<float>(vpRect.X),
                static_cast<float>(vpRect.Y),
                static_cast<float>(vpRect.Width),
                static_cast<float>(vpRect.Height),
                0.0f, 1.0f});
            commands.SetScissor({
                static_cast<int16_t>(vpRect.X),
                static_cast<int16_t>(vpRect.Y),
                static_cast<nri::Dim_t>(vpRect.Width),
                static_cast<nri::Dim_t>(vpRect.Height)});
            commands.SetPipelineLayout(nri::BindPoint::GRAPHICS, b.ForwardPass->GetPipelineLayout());
            b.ForwardPass->GetDescriptorPool().Bind(commands.GetNative());
            commands.SetRootDescriptor(0, b.ForwardPass->GetSceneConstantBuffer().GetCBV());
            commands.SetRootDescriptor(1, b.ForwardPass->GetLightBuffer().GetCBV());
            commands.SetRootDescriptor(3, fs.ShadowsPass->GetCascadedShadows().GetConstantsCBV());
            commands.SetRootDescriptor(4, fs.ShadowsPass->GetLocalShadows().GetConstantsCBV());
            commands.SetRootDescriptor(5, fs.EnvCoordinator->GetReflectionProbeBuffer().GetCBV());
            commands.SetRootDescriptor(6, activeFogCBV);
            commands.SetRootDescriptor(7, fs.ActiveForwardDDGICBV);
            commands.SetRootDescriptor(8, b.ForwardPass->GetDefaultInstanceBuffer().GetCBV());

            if (!fs.DrawList.TransparentQueue.empty()) {
                const ForwardDrawBindState sepBindState{
                    &b.ForwardPass->GetPipelineLayout(),
                    &b.ForwardPass->GetDescriptorPool(),
                    b.ForwardPass->GetSceneConstantBuffer().GetCBV(),
                    b.ForwardPass->GetLightBuffer().GetCBV(),
                    fs.ShadowsPass->GetCascadedShadows().GetConstantsCBV(),
                    fs.ShadowsPass->GetLocalShadows().GetConstantsCBV(),
                    fs.EnvCoordinator->GetReflectionProbeBuffer().GetCBV(),
                    activeFogCBV,
                    fs.ActiveForwardDDGICBV,
                    b.ForwardPass->GetDefaultInstanceBuffer().GetCBV(),
                    b.ForwardPass->GetDDGICaptureOcclusionSet(),
                    activeFogSet,
                    fs.Skinning.ForwardSkinningSet,
                    fs.Skinning.DrawConstantsCBV,
                    fs.ActiveClusteredLightSet ? fs.ActiveClusteredLightSet : b.ForwardPass->GetClusteredLightFallbackDescriptorSet(),
                    (fs.UseVSM && fs.ActiveVSMManager) ? b.ForwardPass->GetVSMDescriptorSet() : b.ForwardPass->GetVSMFallbackDescriptorSet(),
                    b.ForwardPass->GetBindlessSpace9DescriptorSet()};

                uint32_t localDraws = 0, localEntities = 0;
                uint64_t localBytes = 0;
                uint32_t& drawRef = fs.DrawCallCount ? *fs.DrawCallCount : localDraws;
                uint32_t& entityRef = fs.RenderedEntityCount ? *fs.RenderedEntityCount : localEntities;
                uint64_t& byteRef = fs.StreamedTransformBytes ? *fs.StreamedTransformBytes : localBytes;

                if (!b.DrawListBuilder->RenderTransparentQueue(
                        commands, fs.DrawList, sepBindState, m_Recorder, drawRef, entityRef, byteRef,
                        SceneDrawListBuilder::TransparentPassFilter::AfterDOFOnly)) {
                    m_Recorder.EndRendering();
                    return RenderPassResult::Failed("SeparateTranslucency: draw recording failed");
                }
            }
            m_Recorder.EndRendering();
        }
        return {};
    }

    void TransparentAndRefractionPass::Finalize(const RenderPassContext&, const RenderPassResult&) {
        m_Recorder.EndRendering();
        m_Recorder.Reset();
        m_Frame.reset();
    }
}
