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

#include <Kite/RenderFeature.hpp>
#include "RenderFeatureBuiltIns.hpp"
#include "RHISceneRendererFrameState.hpp"

#include "Passes/ForwardOpaquePass.hpp"
#include "Passes/FroxelFogPass.hpp"
#include "Passes/PhysicalAtmospherePass.hpp"
#include "Passes/VolumetricCloudPass.hpp"
#include "Passes/GeometrySurfacePass.hpp"
#include "Passes/CustomDepthPass.hpp"
#include "Passes/PostProcessMaterialExecutor.hpp"
#include "Passes/PostProcessPass.hpp"
#include "Passes/VisibilityBufferScenePass.hpp"
#include <Kite/GeometryVisibilityPolicy.hpp>
#include "Passes/RTDebugViewPass.hpp"
#include "Passes/MaterialDebugViewPass.hpp"
#include "Passes/RayTracedShadowPass.hpp"
#include "Passes/RayTracedReflectionPass.hpp"
#include "Passes/SceneDrawListBuilder.hpp"
#include "Passes/SceneFrameState.hpp"
#include "Passes/ShadowPass.hpp"
#include "Passes/SkyboxAndResolvePass.hpp"
#include "Passes/TransparentAndRefractionPass.hpp"

#include <Kite/ViewContext.hpp>

#include <algorithm>
#include <string>

namespace Kite {

    namespace {

        void AddPass(RenderPassScheduler& scheduler, BlackboardSceneBindings& bs, IRenderPass& pass) {
            scheduler.AddBorrowed(pass);
            ++bs.RegisteredPassCount;
        }

        class AtmospherePostFeature final : public IRenderFeature {
        public:
            const char* GetName() const override { return "AtmospherePostFeature"; }
            RenderFeatureStage GetStage() const override { return RenderFeatureStage::AtmospherePost; }
            bool IsEnabled(const RenderFeatureContext& ctx) const override {
                return ctx.Blackboard && ctx.Blackboard->Find<BlackboardSceneBindings>() != nullptr;
            }
            void DeclareTransients(RenderFeatureContext& ctx) override {
                if (!ctx.Blackboard) return;
                auto* tp = ctx.Blackboard->Find<BlackboardTransientPlan>();
                const auto* base = ctx.Blackboard->Find<BlackboardBaseTargets>();
                const auto* pp = ctx.Blackboard->Find<BlackboardPostProcess>();
                if (!tp || !tp->Graph || !base || !pp) return;

                if (pp->UseBloom) {
                    for (uint32_t level = 0; level < 6u; ++level) {
                        uint32_t bw = 1u, bh = 1u;
                        RHI::RHIViewTargets::ComputeBloomExtent(tp->Width, tp->Height, level, bw, bh);
                        auto bDesc = RHI::RHITextureDesc::StorageTexture2D(
                            bw, bh, RHI::RHITextureFormat::RGBA16_FLOAT, "Transient_Bloom" + std::to_string(level));
                        bDesc.Usage = BlackboardTransientPlan::AliasedHDRUsage();
                        tp->ResBloomLevels[level] = tp->AddTexture("Bloom" + std::to_string(level), std::move(bDesc));
                    }
                }
                if (pp->UseDOF) {
                    const uint32_t postW = pp->UseTAA ? tp->OutputWidth : tp->Width;
                    const uint32_t postH = pp->UseTAA ? tp->OutputHeight : tp->Height;
                    auto desc = RHI::RHITextureDesc::RenderTarget2D(
                        postW, postH, RHI::RHITextureFormat::RGBA16_FLOAT, "Transient_DOFColor");
                    desc.Usage = BlackboardTransientPlan::AliasedHDRUsage();
                    tp->ResDOFColor = tp->AddTexture("DOFColor", std::move(desc));
                }
                if (pp->UseSeparateTranslucency) {
                    auto desc = RHI::RHITextureDesc::RenderTarget2D(
                        tp->Width, tp->Height, RHI::RHITextureFormat::RGBA16_FLOAT, "Transient_SeparateTranslucency");
                    desc.Usage = BlackboardTransientPlan::AliasedHDRUsage();
                    tp->ResSeparateTranslucency = tp->AddTexture("SeparateTranslucency", std::move(desc));
                }
                if (pp->UseMotionBlur) {
                    const uint32_t postW = pp->UseTAA ? tp->OutputWidth : tp->Width;
                    const uint32_t postH = pp->UseTAA ? tp->OutputHeight : tp->Height;
                    auto desc = RHI::RHITextureDesc::RenderTarget2D(
                        postW, postH, RHI::RHITextureFormat::RGBA16_FLOAT, "Transient_MotionBlurColor");
                    desc.Usage = BlackboardTransientPlan::AliasedHDRUsage();
                    tp->ResMotionBlurColor = tp->AddTexture("MotionBlurColor", std::move(desc));
                }
                if (base->NeedsTransientFXAA) {
                    auto desc = RHI::RHITextureDesc::RenderTarget2D(
                        tp->OutputWidth, tp->OutputHeight, tp->DisplayColorFormat, "Transient_FXAA");
                    tp->ResFXAA = tp->AddTexture("FXAA", std::move(desc));
                }
                if (pp->UseCustomDepth) {
                    auto cdDesc = RHI::RHITextureDesc::DepthStencil2D(
                        tp->Width, tp->Height, RHI::RHITextureFormat::D32_FLOAT, "Transient_CustomDepth");
                    cdDesc.Usage = RHI::RHITextureUsage::DepthStencil |
                                   RHI::RHITextureUsage::ShaderResource |
                                   RHI::RHITextureUsage::CopySource;
                    tp->ResCustomDepth = tp->AddTexture("CustomDepth", std::move(cdDesc), true);

                    auto csDesc = RHI::RHITextureDesc::RenderTarget2D(
                        tp->Width, tp->Height, RHI::RHITextureFormat::R8_UINT, "Transient_CustomStencil");
                    csDesc.Usage = RHI::RHITextureUsage::ColorAttachment |
                                   RHI::RHITextureUsage::ShaderResource |
                                   RHI::RHITextureUsage::CopySource;
                    tp->ResCustomStencil = tp->AddTexture("CustomStencil", std::move(csDesc), false);
                }
                if (pp->UsePostProcessPing) {
                    auto pingDesc = RHI::RHITextureDesc::RenderTarget2D(
                        tp->Width, tp->Height, tp->SceneColorFormat, "Transient_PostProcessInternalPing");
                    pingDesc.Usage = RHI::RHITextureUsage::ShaderResource |
                                     RHI::RHITextureUsage::ColorAttachment |
                                     RHI::RHITextureUsage::CopySource |
                                     RHI::RHITextureUsage::CopyDest;
                    tp->ResPostProcessPing = tp->AddTexture("PostProcessInternalPing", std::move(pingDesc), true);
                }
                if (pp->UsePostProcessOutputPing0) {
                    auto out0Desc = RHI::RHITextureDesc::RenderTarget2D(
                        tp->OutputWidth, tp->OutputHeight, tp->DisplayColorFormat, "Transient_PostProcessOutputPing0");
                    out0Desc.Usage = RHI::RHITextureUsage::ShaderResource |
                                     RHI::RHITextureUsage::ColorAttachment |
                                     RHI::RHITextureUsage::CopySource |
                                     RHI::RHITextureUsage::CopyDest;
                    tp->ResPostProcessOutputPing0 = tp->AddTexture("PostProcessOutputPing0", std::move(out0Desc), true);
                }
                if (pp->UsePostProcessOutputPing1) {
                    auto out1Desc = RHI::RHITextureDesc::RenderTarget2D(
                        tp->OutputWidth, tp->OutputHeight, tp->DisplayColorFormat, "Transient_PostProcessOutputPing1");
                    out1Desc.Usage = RHI::RHITextureUsage::ShaderResource |
                                     RHI::RHITextureUsage::ColorAttachment |
                                     RHI::RHITextureUsage::CopySource |
                                     RHI::RHITextureUsage::CopyDest;
                    tp->ResPostProcessOutputPing1 = tp->AddTexture("PostProcessOutputPing1", std::move(out1Desc), true);
                }
            }
            void BindRealizedTransients(RenderFeatureContext& ctx) override {
                if (!ctx.Blackboard) return;
                const auto* tp = ctx.Blackboard->Find<BlackboardTransientPlan>();
                auto* base = ctx.Blackboard->Find<BlackboardBaseTargets>();
                auto* pp = ctx.Blackboard->Find<BlackboardPostProcess>();
                if (!tp || !tp->Scope || !base || !pp) return;

                if (tp->ResDOFColor != UINT32_MAX) pp->DOFOutputTex = tp->Scope->GetTexture(tp->ResDOFColor);
                if (tp->ResSeparateTranslucency != UINT32_MAX) pp->SeparateTranslucencyTex = tp->Scope->GetTexture(tp->ResSeparateTranslucency);
                if (tp->ResMotionBlurColor != UINT32_MAX) pp->MotionBlurOutputTex = tp->Scope->GetTexture(tp->ResMotionBlurColor);
                if (tp->ResCustomDepth != UINT32_MAX) pp->CustomDepthTex = tp->Scope->GetTexture(tp->ResCustomDepth);
                if (tp->ResCustomStencil != UINT32_MAX) pp->CustomStencilTex = tp->Scope->GetTexture(tp->ResCustomStencil);
                if (tp->ResPostProcessPing != UINT32_MAX) pp->PostProcessPingTex = tp->Scope->GetTexture(tp->ResPostProcessPing);
                if (tp->ResPostProcessOutputPing0 != UINT32_MAX) pp->PostProcessOutputPing0Tex = tp->Scope->GetTexture(tp->ResPostProcessOutputPing0);
                if (tp->ResPostProcessOutputPing1 != UINT32_MAX) pp->PostProcessOutputPing1Tex = tp->Scope->GetTexture(tp->ResPostProcessOutputPing1);
                if (tp->ResFXAA != UINT32_MAX) base->IntermediateFXAATex = tp->Scope->GetTexture(tp->ResFXAA);
                for (uint32_t level = 0; level < 6u; ++level) {
                    if (tp->ResBloomLevels[level] != UINT32_MAX) {
                        pp->BloomTargets[level] = tp->Scope->GetTexture(tp->ResBloomLevels[level]);
                    }
                }
            }
            void Setup(RenderFeatureContext& ctx) override {
                auto* bs = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardSceneBindings>() : nullptr;
                const auto* base = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardBaseTargets>() : nullptr;
                const auto* lt = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardLighting>() : nullptr;
                const auto* pp = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardPostProcess>() : nullptr;
                const auto* atmo = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardAtmosphere>() : nullptr;
                if (!bs || !base || !lt || !pp || !ctx.View || !ctx.Graph || !ctx.Settings) return;

                const auto& view = ctx.View->GetInput();
                const auto targets = ctx.View->GetTargets();
                auto* fs = bs->SceneFrame;
                uint32_t dummyDispatch = 0u;
                uint32_t* dispatchPtr = fs ? &fs->DispatchCount : &dummyDispatch;

                if (bs->PhysicalAtmospherePass) {
                    const bool runAerial = pp->UseFog && atmo && atmo->UsePhysicalAtmosphere &&
                                           atmo->AerialPerspectiveIntensity > 0.0f &&
                                           atmo->AerialPerspectiveRes != UINT32_MAX;
                    bs->PhysicalAtmospherePass->SetFrameInputs({
                        atmo && atmo->UsePhysicalAtmosphere,
                        runAerial,
                        atmo && atmo->UsePhysicalAtmosphere && atmo->UseDynamicSkyIBL &&
                            bs->PhysicalAtmospherePass->HasDynamicIBLCaptureThisFrame() &&
                            atmo->DynamicSkyCubeRes != UINT32_MAX,
                        atmo && atmo->UsePhysicalAtmosphere && atmo->UseDynamicSkyIBL &&
                            bs->PhysicalAtmospherePass->HasDynamicIBLConvolveThisFrame() &&
                            atmo->DynamicSkyCubeRes != UINT32_MAX &&
                            atmo->DynamicIBLIrradRes != UINT32_MAX &&
                            atmo->DynamicIBLPrefilterRes != UINT32_MAX,
                        ctx.Settings->AtmosphereQuality == SkyAtmosphereQuality::Ultra,
                        atmo ? atmo->TransmittanceRes : UINT32_MAX,
                        atmo ? atmo->MultiScatteringRes : UINT32_MAX,
                        atmo ? atmo->SkyViewRes : UINT32_MAX,
                        atmo ? atmo->AerialPerspectiveRes : UINT32_MAX,
                        atmo ? atmo->AerialTransmittanceRes : UINT32_MAX,
                        atmo ? atmo->DynamicSkyCubeRes : UINT32_MAX,
                        atmo ? atmo->DynamicIBLIrradRes : UINT32_MAX,
                        atmo ? atmo->DynamicIBLPrefilterRes : UINT32_MAX,
                        ctx.World,
                        &view.Camera,
                        ctx.Settings,
                        fs ? fs->Lighting.Scene : SceneLighting{},
                        bs->UnjitteredViewProjZO,
                        dispatchPtr
                    });
                }

                    if (bs->VolumetricCloudPass) {
                        bs->VolumetricCloudPass->SetFrameInputs({
                            atmo && atmo->UseVolumetricClouds,
                            atmo && atmo->UseVolumetricClouds && atmo->UseCloudShadows,
                            atmo ? atmo->CloudNeedsDepthCopy : false,
                            base->ViewKey,
                            base->Width,
                            base->Height,
                            base->SceneTargetFormat,
                            atmo ? atmo->CloudShadowMapRes : UINT32_MAX,
                            atmo ? atmo->CloudTargetRes : UINT32_MAX,
                            atmo ? atmo->CloudDepthRes : UINT32_MAX,
                            base->SceneDepth,
                            atmo ? atmo->CloudColorRes : UINT32_MAX,
                            atmo ? atmo->CloudPrevColorRes : UINT32_MAX,
                            (atmo && atmo->UsePhysicalAtmosphere) ? atmo->SkyViewRes : UINT32_MAX,
                            (atmo && atmo->UsePhysicalAtmosphere) ? atmo->TransmittanceRes : UINT32_MAX,
                            atmo ? atmo->CloudColorTargetRTV : nullptr,
                            atmo ? atmo->CloudDepthTex : nullptr,
                            bs->SceneDepthTexture,
                            (atmo && atmo->UsePhysicalAtmosphere) ? atmo->SkyViewLUT : nullptr,
                            (atmo && atmo->UsePhysicalAtmosphere) ? atmo->TransmittanceLUT : nullptr,
                            ctx.World,
                            &view.Camera,
                            ctx.Settings,
                            fs ? fs->Lighting.Scene : SceneLighting{},
                            bs->UnjitteredViewProjZO,
                            dispatchPtr,
                            view.CameraCut
                        });
                    }

                if (bs->FroxelFogPass) {
                    FroxelFogContract::FroxelShaderConstants fogConstants =
                        bs->ActiveFogConstants ? *bs->ActiveFogConstants : FroxelFogContract::FroxelShaderConstants{};
                    if (!(pp->FogHistoryRead && ctx.View->GetFroxelHistory().Valid)) {
                        fogConstants.TemporalParams.x = 0.0f;
                    }
                    const bool useAerial = atmo && atmo->UsePhysicalAtmosphere &&
                                           atmo->AerialPerspectiveIntensity > 0.0f &&
                                           atmo->AerialPerspectiveRes != UINT32_MAX;
                    const bool useCloudShadow = atmo && atmo->UseCloudShadows && atmo->CloudShadowMapRes != UINT32_MAX;
                    fogConstants.TemporalParams.z = useAerial ? atmo->AerialPerspectiveMaxDistMeters : 0.0f;
                    fogConstants.TemporalParams.w = useAerial ? atmo->AerialPerspectiveIntensity : 0.0f;
                    fogConstants.AerialExtraParams = glm::vec4(
                        useAerial ? atmo->AerialPerspectiveStartDistMeters : 0.0f,
                        (useAerial && useCloudShadow) ? atmo->CrepuscularRayIntensity : 0.0f,
                        0.0f, 0.0f);
                    fogConstants.FogParams.w = bs->FroxelFogPass->HasActiveLocalFogVolumes() ? 1.0f : 0.0f;
                    bs->FroxelFogPass->SetFrameInputs({
                        pp->UseFog,
                        { pp->FogOutSlot.Res, pp->FogInSlot.Res, base->SceneDepth, pp->FogDepthRes,
                          pp->FogScattering, pp->FogIntegrated,
                          base->Output, base->Output, false, false, pp->FogHistoryInput, pp->FogHistoryOutput,
                          pp->FogHistoryWrite != nullptr, pp->FogHistoryRead != nullptr,
                          pp->FogNeedsColorCopy, pp->FogNeedsDepthCopy,
                          UINT32_MAX, false,
                          useAerial ? atmo->AerialPerspectiveRes : base->Output,
                          useAerial ? atmo->AerialTransmittanceRes : base->Output,
                          useAerial,
                          useCloudShadow ? atmo->CloudShadowMapRes : base->Output, useCloudShadow },
                        fogConstants, targets,
                        (pp->FogHistoryRead && ctx.View->GetFroxelHistory().Valid) ? pp->FogHistoryRead : nullptr,
                        pp->FogHistoryWrite,
                        pp->FogOutSlot.Native, bs->SceneDepthTexture, pp->FogOutSlot.RTV, base->SceneTargetFormat,
                        base->Width, base->Height, dispatchPtr,
                        pp->FogInSlot.Tex, pp->FogDepthTex,
                        bs->ForwardOpaquePass ? bs->ForwardOpaquePass->GetLightBuffer().GetCBV() : nullptr,
                        bs->ShadowPass ? bs->ShadowPass->GetCascadedShadows().GetConstantsCBV() : nullptr,
                        bs->ShadowPass ? bs->ShadowPass->GetLocalShadows().GetConstantsCBV() : nullptr,
                        nullptr, nullptr, fs, pp->FogNeedsColorCopy, pp->FogNeedsDepthCopy,
                        useAerial ? atmo->AerialPerspectiveLUT : nullptr,
                        useAerial ? atmo->AerialTransmittanceLUT : nullptr,
                        useCloudShadow ? atmo->CloudShadowMapTex : nullptr
                    });
                }
                if (bs->CustomDepthPass) {
                    if (pp->UseCustomDepth && pp->CustomDepthTex && pp->CustomStencilTex &&
                        pp->CustomDepthRes != UINT32_MAX && pp->CustomStencilRes != UINT32_MAX) {
                        Passes::CustomDepthFrameBinding cdBinding{};
                        cdBinding.Resources.UseCustomDepth = true;
                        cdBinding.Resources.CustomDepth = pp->CustomDepthRes;
                        cdBinding.Resources.CustomStencil = pp->CustomStencilRes;
                        cdBinding.World = ctx.World;
                        cdBinding.CustomDepthTexture = pp->CustomDepthTex;
                        cdBinding.CustomStencilTexture = pp->CustomStencilTex;
                        cdBinding.ViewProjectionZO = bs->ViewProjZO;
                        cdBinding.Viewport = bs->ViewportPixelRect;
                        cdBinding.ReverseWinding = base->ReverseWinding;
                        cdBinding.DrawCallCount = bs->LastDrawCallCount;
                        bs->CustomDepthPass->SetFrameInputs(cdBinding);
                    } else {
                        bs->CustomDepthPass->ClearFrameInputs();
                        bs->CustomDepthPass->ResetLastStats();
                    }
                }
                const auto* ppMatPlan = static_cast<const Passes::PostProcessMaterialPlan*>(pp->PostProcessMaterialPlanPtr);
                Passes::PostProcessMaterialSceneContext ppSceneCtx{};
                if (bs->PostProcessMaterialExecutor && ppMatPlan && ppMatPlan->HasAny()) {
                    bs->PostProcessMaterialExecutor->BeginFrame();
                    const auto outputExtent = view.OutputDisplayExtent();
                    const auto validRes = [&](RenderGraph::Resource res, const RHI::RHITexture* tex) -> RenderGraph::Resource {
                        return (tex && tex->IsValid() && res != UINT32_MAX && res != base->Output) ? res : UINT32_MAX;
                    };
                    ppSceneCtx.SceneColorTex = (base->OpaqueSceneColorTex && base->OpaqueColor != base->Output)
                        ? base->OpaqueSceneColorTex : nullptr;
                    ppSceneCtx.SceneColorRes = validRes(base->OpaqueColor, ppSceneCtx.SceneColorTex);
                    if (pp->TAADepthTex && pp->TAADepthTex->GetSRV() && pp->TAADepthRes != base->Output) {
                        ppSceneCtx.SceneDepthTex = pp->TAADepthTex;
                        ppSceneCtx.SceneDepthRes = validRes(pp->TAADepthRes, pp->TAADepthTex);
                    } else if (base->OpaqueSceneDepthTex && base->OpaqueSceneDepthTex->GetSRV() && base->OpaqueDepth != base->Output) {
                        ppSceneCtx.SceneDepthTex = base->OpaqueSceneDepthTex;
                        ppSceneCtx.SceneDepthRes = validRes(base->OpaqueDepth, base->OpaqueSceneDepthTex);
                    } else if (base->SceneDepthHasSRV && base->SceneDepthWrapper && base->SceneDepthWrapper->GetSRV()) {
                        ppSceneCtx.SceneDepthTex = base->SceneDepthWrapper;
                        ppSceneCtx.SceneDepthRes = validRes(base->SceneDepth, base->SceneDepthWrapper);
                    }
                    const bool isVisActive = (bs->EffectiveRoute && bs->EffectiveRoute->VisibilityBufferActive);
                    if (!isVisActive && bs->OpaqueSceneNormal && base->SceneNormal != base->Output) {
                        ppSceneCtx.WorldNormalTex = bs->OpaqueSceneNormal;
                        ppSceneCtx.WorldNormalRes = validRes(base->SceneNormal, bs->OpaqueSceneNormal);
                    }
                    if (isVisActive && bs->VisBinding) {
                        for (size_t gi = 0u; gi < 3u; ++gi) {
                            ppSceneCtx.GBufferTex[gi] = bs->VisBinding->GBuffer[gi];
                            ppSceneCtx.GBufferRes[gi] = validRes(bs->VisBinding->GBufferRes[gi], bs->VisBinding->GBuffer[gi]);
                        }
                    }
                    if (pp->UseVelocity && pp->VelocityTex && pp->VelocityTarget != base->Output) {
                        ppSceneCtx.VelocityTex = pp->VelocityTex;
                        ppSceneCtx.VelocityRes = validRes(pp->VelocityTarget, pp->VelocityTex);
                    }
                    if (pp->UseCustomDepth) {
                        ppSceneCtx.CustomDepthTex = pp->CustomDepthTex;
                        ppSceneCtx.CustomDepthRes = validRes(pp->CustomDepthRes, pp->CustomDepthTex);
                        ppSceneCtx.CustomStencilTex = pp->CustomStencilTex;
                        ppSceneCtx.CustomStencilRes = validRes(pp->CustomStencilRes, pp->CustomStencilTex);
                    }
                    ppSceneCtx.InvViewProjectionZO = glm::inverse(bs->UnjitteredViewProjZO);
                    ppSceneCtx.CameraPos = view.Camera.GetPosition();
                    ppSceneCtx.CameraForward = view.Camera.GetOrientation() * glm::vec3(0.0f, 0.0f, -1.0f);
                    if (bs->OutLightingFrame && ctx.World && ctx.World->DirectionalLight.has_value()) {
                        ppSceneCtx.SunDir = ctx.World->DirectionalLight->Direction;
                    }
                    ppSceneCtx.TimeSeconds = ctx.World ? ctx.World->SceneTime : 0.0f;
                    ppSceneCtx.NearPlane = view.Camera.GetNearClip();
                    ppSceneCtx.FarPlane = view.Camera.GetFarClip();
                    ppSceneCtx.IsVisBufferActive = (bs->EffectiveRoute && bs->EffectiveRoute->VisibilityBufferActive);
                    ppSceneCtx.InternalWidth = base->Width;
                    ppSceneCtx.InternalHeight = base->Height;
                    ppSceneCtx.OutputWidth = outputExtent.x;
                    ppSceneCtx.OutputHeight = outputExtent.y;
                }
                if (bs->PostProcessBeforeTranslucencyPass) {
                    if (bs->PostProcessMaterialExecutor && ppMatPlan && !ppMatPlan->BeforeTranslucency.empty() &&
                        base->SampleCount == 1u && pp->PostProcessPingTex && pp->PostProcessPingRes != UINT32_MAX) {
                        Passes::PostProcessBeforeTranslucencyBinding btBinding{};
                        btBinding.Executor = bs->PostProcessMaterialExecutor;
                        btBinding.Plan = ppMatPlan;
                        btBinding.Targets.InPlaceMode = true;
                        btBinding.Targets.MainTex = base->ForwardOutSlot.Tex;
                        btBinding.Targets.MainRes = base->ForwardOutSlot.Res;
                        btBinding.Targets.MainNative = base->ForwardOutSlot.Native;
                        btBinding.Targets.MainRTV = base->ForwardOutSlot.RTV;
                        btBinding.Targets.TargetFormat = base->SceneTargetFormat;
                        btBinding.Targets.Width = base->Width;
                        btBinding.Targets.Height = base->Height;
                        btBinding.Targets.PingTex = pp->PostProcessPingTex;
                        btBinding.Targets.PingRes = pp->PostProcessPingRes;
                        btBinding.SceneContext = ppSceneCtx;
                        btBinding.DrawCallCount = bs->LastDrawCallCount;
                        bs->PostProcessBeforeTranslucencyPass->SetFrameInputs(btBinding);
                    } else {
                        bs->PostProcessBeforeTranslucencyPass->ClearFrameInputs();
                    }
                }
                if (bs->TransparentAndRefractionPass) {
                    bs->TransparentAndRefractionPass->SetFrameInputs({
                        base->AllowCaptureTransparent, fs, bs->ForwardOpaquePass, bs->DrawListBuilder,
                        base->BaseSceneColorRes, base->SceneDepth, base->OpaqueColor, base->OpaqueDepth,
                        pp->FogIntegrated, pp->FogResolved,
                        lt->DDGIOutput, lt->DDGIDistanceOutput,
                        base->BaseSceneTargetTexture, base->BaseSceneTargetRTV, bs->SceneDepthTexture, bs->SceneDepthDSV,
                        base->OpaqueSceneColorTex, base->OpaqueSceneDepthTex,
                        base->Width, base->Height, bs->ViewportPixelRect,
                        pp->RefractionNeedsDepthCopy, base->TransparentNeedsRefraction,
                        pp->UseSeparateTranslucency, pp->SeparateTranslucencyRes, pp->SeparateTranslucencyTex
                    });
                }
                if (bs->SkyboxAndResolvePass) {
                    bs->SkyboxAndResolvePass->ParticlesAndResolveStage().SetFrameInputs({
                        base->AllowCaptureParticlesAndOverlays || base->UseMSAA,
                        base->UseMSAA, base->UseToneMap, base->UseFXAA,
                        bs->DeferPhysicsDebugOverlay, bs->HasPhysicsDebug,
                        base->SampleCount, base->Width, base->Height, bs->ViewportPixelRect,
                        base->SceneTargetFormat, base->DepthFormat,
                        base->BaseSceneColorRes, base->SceneDepth,
                        base->UseToneMap ? base->HDR : (base->UseFXAA ? base->FXAA : base->Output),
                        base->BaseSceneTargetRTV, bs->SceneDepthDSV, bs->ColorTarget,
                        bs->MSAAColorTarget, bs->IntermediateHDRTarget, base->IntermediateFXAATex,
                        bs->Physics, bs->ViewOverrides, bs->PhysicsDebugRenderer,
                        fs, bs->LastDrawCallCount
                    });
                    bs->SkyboxAndResolvePass->PhysicsDebugOverlayStage().SetFrameInputs({
                        bs->DeferPhysicsDebugOverlay, base->Width, base->Height, bs->ViewportPixelRect,
                        base->DisplayColorFormat, base->DepthFormat,
                        base->Output, base->SceneDepth, bs->ColorRTV, bs->SceneDepthDSV,
                        bs->Physics, bs->ViewOverrides, bs->PhysicsDebugRenderer,
                        fs, bs->LastDrawCallCount
                    });
                    bs->SkyboxAndResolvePass->ExportStage().SetFrameInputs({
                        base->Output, base->SceneDepth, base->CaptureCubemap, lt->DDGIOutput, lt->DDGIDistanceOutput,
                        bs->SceneDepthDSV != nullptr, base->CaptureActive, lt->UseDDGI,
                        { bs->TimestampPool, bs->TimestampReadback, bs->TimestampQueryCount, bs->TimestampDevice }
                    });
                }
                if (bs->GeometrySurfacePass && fs) {
                    bs->GeometrySurfacePass->ReactiveMaskStage().SetFrameInputs({
                        Passes::GeometrySurfaceMode::ReactiveMask, pp->UseReactive, "SurfaceNormal",
                        base->SceneDepth, pp->ReactiveTarget, {}, {}, {}, pp->ReactiveTarget,
                        false, &fs->DrawList, bs->DrawListBuilder,
                        nullptr, nullptr, nullptr, nullptr, pp->ReactiveTex,
                        bs->SceneDepthDSV, base->DepthFormat, base->SampleCount, base->Width, base->Height,
                        false, base->ReverseWinding, ctx.Settings->EnableParticles, bs->VFXTranslucentPass,
                        bs->ViewProjZO, bs->UnjitteredViewProjZO,
                        bs->TemporalSelection ? *bs->TemporalSelection : TemporalHistorySelection{},
                        bs->ForwardOpaquePass ? &bs->ForwardOpaquePass->GetDescriptorPool() : nullptr,
                        bs->ForwardOpaquePass ? bs->ForwardOpaquePass->GetDefaultDescriptorSet() : nullptr,
                        nullptr, nullptr, bs->LastDrawCallCount, fs
                    });
                }
                if (bs->PostProcessPass) {
                    const auto exposureHistogram = (pp->UseAutoExposure && bs->PostProcessPass->GetAutoExposureHistogram().IsValid())
                        ? ctx.Graph->Import("ExposureHistogram", bs->PostProcessPass->GetAutoExposureHistogram().GetNative()) : base->Output;
                    const auto exposureOutput = (pp->UseAutoExposure && targets && targets->GetExposure() && targets->GetExposure()->IsValid())
                        ? ctx.Graph->Import("ExposureOutput", targets->GetExposure()->GetNative(), !pp->ResetAutoExposure) : base->Output;
                    const auto outputExtent = view.OutputDisplayExtent();
                    const bool useFXAAStage = base->UseFXAA && !pp->UseTAA;

                    const auto atmoDebug = ctx.Settings ? ctx.Settings->AtmoDebugView : AtmoDebugViewMode::None;
                    const auto rtDebug = ctx.Settings ? ctx.Settings->RTDebugView : RTDebugViewMode::None;
                    const bool rtDebugActive =
                        (rtDebug != RTDebugViewMode::None) &&
                        (atmoDebug == AtmoDebugViewMode::None) &&
                        bs->RTDebugViewPass && bs->RTDebugViewPass->IsInitialized() &&
                        base->UseToneMap && base->SampleCount == 1u &&
                        base->SceneDepthHasSRV && base->SceneDepthWrapper && base->SceneDepthWrapper->IsValid();

                    RenderGraph::Resource toneMapInputRes = pp->ToneMapInputRes;
                    RHI::RHITexture* toneMapInputTex = pp->ToneMapInputTex;
                    bool effectiveBloom = pp->UseBloom;
                    bool effectiveAutoExp = pp->UseAutoExposure;
                    bool effectiveDOF = pp->UseDOF;
                    bool effectiveSeparateTranslucency = pp->UseSeparateTranslucency;
                    bool effectiveMB = pp->UseMotionBlur;
                    if (rtDebugActive) {
                        RHI::RHITexture* rtDbgOut = bs->RTDebugViewPass->EnsureDebugTarget(base->Width, base->Height);
                        if (rtDbgOut && rtDbgOut->IsValid()) {
                            const auto rtDbgRes = ctx.Graph->Import("RTDebugViewOut", rtDbgOut->GetNative(), false);
                            const auto* lt = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardLighting>() : nullptr;
                            RHI::RHITexture* rtShadTex = (fs->UseRTShadows && bs->RayTracedShadowPass)
                                ? bs->RayTracedShadowPass->GetResolvedMaskTexture(base->ViewKey) : nullptr;
                            RHI::RHITexture* rtReflTex = (lt && lt->UseRTReflections && bs->RayTracedReflectionPass)
                                ? bs->RayTracedReflectionPass->GetResolvedReflectionTexture(base->ViewKey) : nullptr;
                            const RenderGraph::Resource rtReflRes = (rtReflTex && rtReflTex->IsValid())
                                ? ctx.Graph->Import("RTReflDebugSrc", rtReflTex->GetNative(), true) : UINT32_MAX;
                            const bool ddgiValid = lt && lt->UseDDGI &&
                                lt->DDGIIrradTex && lt->DDGIIrradTex->IsValid() &&
                                lt->DDGIDistTex && lt->DDGIDistTex->IsValid() &&
                                lt->DDGIOutput != UINT32_MAX && lt->DDGIDistanceOutput != UINT32_MAX;
                            bs->RTDebugViewPass->SetFrameInputs({
                                true,
                                rtDebug,
                                base->Width,
                                base->Height,
                                bs->ViewProjZO,
                                ctx.World,
                                &view.Camera,
                                ctx.Settings,
                                bs->RayTracingASManagerPtr,
                                base->SceneDepthWrapper,
                                (base->UseToneMap && bs->IntermediateHDRTarget && base->HDR != UINT32_MAX) ? bs->IntermediateHDRTarget : nullptr,
                                rtShadTex,
                                rtReflTex,
                                ddgiValid ? lt->DDGIIrradTex : nullptr,
                                ddgiValid ? lt->DDGIDistTex : nullptr,
                                ddgiValid,
                                &fs->DDGIPlanData.Constants,
                                base->SceneDepth,
                                (base->UseToneMap && bs->IntermediateHDRTarget && base->HDR != UINT32_MAX) ? base->HDR : UINT32_MAX,
                                (fs->UseRTShadows && rtShadTex) ? fs->RTShadowMaskRes : UINT32_MAX,
                                rtReflRes,
                                ddgiValid ? lt->DDGIOutput : UINT32_MAX,
                                ddgiValid ? lt->DDGIDistanceOutput : UINT32_MAX,
                                rtDbgRes,
                                dispatchPtr
                            });
                            toneMapInputRes = rtDbgRes;
                            toneMapInputTex = rtDbgOut;
                            effectiveBloom = false;
                            effectiveAutoExp = false;
                            effectiveDOF = false;
                            effectiveSeparateTranslucency = false;
                            effectiveMB = false;
                        } else {
                            bs->RTDebugViewPass->SetFrameInputs({});
                        }
                    } else if (bs->RTDebugViewPass) {
                        bs->RTDebugViewPass->SetFrameInputs({});
                    }

                    const auto matDebug = ctx.Settings ? ctx.Settings->MaterialDebugView : MaterialDebugViewMode::Lit;
                    const bool matDebugActive =
                        (matDebug != MaterialDebugViewMode::Lit) &&
                        !rtDebugActive &&
                        (atmoDebug == AtmoDebugViewMode::None) &&
                        bs->MaterialDebugViewPass && bs->MaterialDebugViewPass->IsInitialized() &&
                        base->UseToneMap && base->SampleCount == 1u;
                    if (matDebugActive) {
                        RHI::RHITexture* matDbgOut = bs->MaterialDebugViewPass->EnsureDebugTarget(base->Width, base->Height);
                        if (matDbgOut && matDbgOut->IsValid()) {
                            const auto matDbgRes = ctx.Graph->Import("MaterialDebugViewOut", matDbgOut->GetNative(), false);
                            const bool hasCustom = pp && pp->UseCustomDepth &&
                                pp->CustomDepthTex && pp->CustomDepthTex->IsValid() &&
                                pp->CustomStencilTex && pp->CustomStencilTex->IsValid();
                            glm::vec3 sunDir(0.3f, 0.8f, 0.5f);
                            if (bs->SceneFrame) {
                                sunDir = bs->SceneFrame->SceneConstants.SunDirection;
                            }
                            bs->MaterialDebugViewPass->SetFrameInputs({
                                true,
                                matDebug,
                                base->Width,
                                base->Height,
                                bs->ViewProjZO,
                                sunDir,
                                ctx.World,
                                &view.Camera,
                                bs->CustomProgramCachePtr,
                                (base->UseToneMap && bs->IntermediateHDRTarget && base->HDR != UINT32_MAX) ? bs->IntermediateHDRTarget : nullptr,
                                base->SceneDepthWrapper,
                                hasCustom ? pp->CustomDepthTex : nullptr,
                                hasCustom ? pp->CustomStencilTex : nullptr,
                                (base->UseToneMap && bs->IntermediateHDRTarget && base->HDR != UINT32_MAX) ? base->HDR : UINT32_MAX,
                                base->SceneDepth,
                                hasCustom ? pp->CustomDepthRes : UINT32_MAX,
                                hasCustom ? pp->CustomStencilRes : UINT32_MAX,
                                matDbgRes,
                                dispatchPtr
                            });
                            toneMapInputRes = matDbgRes;
                            toneMapInputTex = matDbgOut;
                            effectiveBloom = false;
                            effectiveAutoExp = false;
                            effectiveDOF = false;
                            effectiveSeparateTranslucency = false;
                            effectiveMB = false;
                        } else {
                            bs->MaterialDebugViewPass->SetFrameInputs({});
                        }
                    } else if (bs->MaterialDebugViewPass) {
                        bs->MaterialDebugViewPass->SetFrameInputs({});
                    }

                    const bool atmoValid = atmo && atmo->UsePhysicalAtmosphere;
                    const RenderGraph::Resource dbgTransRes =
                        (atmoValid && atmo->TransmittanceLUT && atmo->TransmittanceLUT->IsValid() && atmo->TransmittanceRes != UINT32_MAX)
                        ? atmo->TransmittanceRes : UINT32_MAX;
                    const RenderGraph::Resource dbgSkyRes =
                        (atmoValid && atmo->SkyViewLUT && atmo->SkyViewLUT->IsValid() && atmo->SkyViewRes != UINT32_MAX)
                        ? atmo->SkyViewRes : UINT32_MAX;
                    const RenderGraph::Resource dbgAerialRes =
                        (atmoValid && atmo->AerialPerspectiveLUT && atmo->AerialPerspectiveLUT->IsValid() && atmo->AerialPerspectiveRes != UINT32_MAX)
                        ? atmo->AerialPerspectiveRes : UINT32_MAX;
                    RHI::RHITexture* dbgIBLCubeTex = nullptr;
                    RenderGraph::Resource dbgIBLCubeRes = UINT32_MAX;
                    if (atmoValid && atmo->UseDynamicSkyIBL && bs->PhysicalAtmospherePass &&
                        (bs->PhysicalAtmospherePass->HasDynamicIBLCaptureThisFrame() ||
                         bs->PhysicalAtmospherePass->HasPublishedDynamicSkyIBL()) &&
                        bs->PhysicalAtmospherePass->GetDynamicSkyCube() &&
                        bs->PhysicalAtmospherePass->GetDynamicSkyCube()->IsValid()) {
                        dbgIBLCubeTex = bs->PhysicalAtmospherePass->GetDynamicSkyCube();
                        if (atmoDebug == AtmoDebugViewMode::DynamicSkyIBL) {
                            dbgIBLCubeRes = (atmo->DynamicSkyCubeRes != UINT32_MAX)
                                ? atmo->DynamicSkyCubeRes
                                : ctx.Graph->Import("AtmoDynamicSkyCubeDebug", dbgIBLCubeTex->GetNative(), true);
                        }
                    }

                    bs->PostProcessPass->SetFrameInputs({
                        { base->BaseSceneColorRes, base->SceneDepth, base->Output, base->HDR, base->FXAA,
                          pp->BloomInputRes, pp->AEInputRes, exposureHistogram, exposureOutput,
                          pp->TAAInputRes, pp->TAADepthRes, pp->VelocityTarget, pp->ReactiveTarget,
                          pp->TAAHistoryRead, pp->TAAHistoryWrite, pp->TAAHistoryDepth, pp->MotionDepth, pp->BloomResources,
                          effectiveBloom, effectiveAutoExp, pp->UseTAA, pp->UseVelocity,
                          pp->UseReactive, base->UseToneMap, useFXAAStage, pp->ResetAutoExposure,
                          true, pp->AENeedsCopy, pp->BloomNeedsCopy, pp->TAANeedsSourceCopy,
                          pp->TAANeedsDepthCopy, pp->TAACopyColorToScene,
                          pp->BloomOutputRes, pp->TAAInputRes, pp->TAADepthRes, toneMapInputRes,
                          effectiveDOF, effectiveMB, pp->DOFNeedsDepthCopy, pp->MotionBlurNeedsDepthCopy,
                          pp->DOFInputRes, pp->DOFDepthRes, pp->DOFOutputRes,
                          pp->MotionBlurInputRes, pp->MotionBlurDepthRes, pp->MotionBlurOutputRes,
                          atmoDebug, dbgTransRes, dbgSkyRes, dbgAerialRes, dbgIBLCubeRes,
                          effectiveSeparateTranslucency, pp->SeparateTranslucencyRes,
                          bs->PostProcessMaterialExecutor, ppMatPlan,
                          ppMatPlan && base->UseToneMap && ppMatPlan->ReplacingTonemapperActive,
                          ppMatPlan && !ppMatPlan->AfterTonemapping.empty(),
                          pp->PreBloomTargetRes, pp->PostProcessPingRes, pp->PostProcessOutputPing0Res, pp->PostProcessOutputPing1Res,
                          ppSceneCtx },
                        ctx.Settings, targets,
                        bs->TemporalSelection ? *bs->TemporalSelection : TemporalHistorySelection{},
                        bs->ViewProjZO, bs->UnjitteredViewProjZO,
                        ctx.View->Temporal().GetRebasedPreviousUnjitteredViewProjection(ctx.View->GetInput().ViewOriginD),
                        base->BaseSceneTargetTexture, base->BaseSceneTargetRTV, bs->ColorTarget, bs->ColorRTV,
                        base->SceneTargetFormat, base->DisplayColorFormat, base->Width, base->Height,
                        outputExtent.x, outputExtent.y,
                        view.Jitter.x, view.Jitter.y, view.DeltaTime, pp->ResetAutoExposure,
                        effectiveBloom, effectiveAutoExp, pp->UseTAA, pp->UseVelocity, pp->UseReactive,
                        base->UseToneMap, useFXAAStage,
                        pp->HistoryRead, pp->HistoryWrite, pp->VelocityTex, pp->ReactiveTex,
                        pp->HistoryDepth, pp->MotionPreviousDepth,
                        base->OpaqueSceneColorTex, pp->TAADepthTex, bs->IntermediateHDRTarget, base->IntermediateFXAATex,
                        bs->SceneDepthTexture, dispatchPtr, bs->LastDrawCallCount, fs,
                        true, pp->AENeedsCopy, pp->BloomNeedsCopy, pp->TAANeedsSourceCopy,
                        pp->TAANeedsDepthCopy, pp->TAACopyColorToScene,
                        pp->AEInputTex, pp->BloomInputTex, pp->BloomOutputTex,
                        pp->TAAInputTex, pp->TAADepthTex, toneMapInputTex, pp->BloomTargets,
                        effectiveDOF, effectiveMB, pp->DOFNeedsDepthCopy, pp->MotionBlurNeedsDepthCopy,
                        bs->ProjZO, static_cast<uint32_t>(ctx.View->GetFrameIndex()),
                        pp->DOFInputTex, pp->DOFDepthTex, pp->DOFOutputTex,
                        pp->MotionBlurInputTex, pp->MotionBlurDepthTex, pp->MotionBlurOutputTex,
                        (atmoDebug == AtmoDebugViewMode::TransmittanceLUT && dbgTransRes != UINT32_MAX) ? atmo->TransmittanceLUT : nullptr,
                        (atmoDebug == AtmoDebugViewMode::SkyViewLUT && dbgSkyRes != UINT32_MAX) ? atmo->SkyViewLUT : nullptr,
                        (atmoDebug == AtmoDebugViewMode::AerialPerspectiveSlice && dbgAerialRes != UINT32_MAX) ? atmo->AerialPerspectiveLUT : nullptr,
                        (atmoDebug == AtmoDebugViewMode::DynamicSkyIBL && dbgIBLCubeRes != UINT32_MAX) ? dbgIBLCubeTex : nullptr,
                        effectiveSeparateTranslucency,
                        pp->SeparateTranslucencyTex,
                        bs->PostProcessMaterialExecutor,
                        ppMatPlan,
                        pp->PreBloomTargetTex,
                        pp->PreBloomTargetNative,
                        pp->PreBloomTargetRTV,
                        pp->PostProcessPingTex,
                        pp->PostProcessOutputPing0Tex,
                        pp->PostProcessOutputPing1Tex,
                        pp->PreBloomTargetRes,
                        pp->PostProcessPingRes,
                        pp->PostProcessOutputPing0Res,
                        pp->PostProcessOutputPing1Res,
                        ppSceneCtx
                    });
                }
            }
            void RegisterPhasePasses(RenderFrameSchedulePhase phase,
                                     RenderFeatureContext& ctx,
                                     RenderPassScheduler& scheduler) override {
                auto* bs = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardSceneBindings>() : nullptr;
                const auto* pp = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardPostProcess>() : nullptr;
                const auto* sh = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardShadow>() : nullptr;
                if (!bs) return;

                const bool splitFog = pp && pp->UseFog && bs->FroxelFogPass != nullptr;
                const bool fogNeedsVSM = sh && sh->UseVSM;
                switch (phase) {
                    case RenderFrameSchedulePhase::EarlyLightingCull:
                        if (bs->PhysicalAtmospherePass) {
                            AddPass(scheduler, *bs, *bs->PhysicalAtmospherePass);
                        }
                        if (bs->VolumetricCloudPass) {
                            AddPass(scheduler, *bs, bs->VolumetricCloudPass->CloudShadowStage());
                        }
                        break;
                    case RenderFrameSchedulePhase::PrePassAOAndGI:
                        // Coalesce froxel fog volume compute onto AsyncCompute right after GTAO
                        // when VSM does not write the physical page pool later in VirtualShadow.
                        if (splitFog && !fogNeedsVSM) {
                            AddPass(scheduler, *bs, bs->FroxelFogPass->VolumeStage());
                        }
                        break;
                    case RenderFrameSchedulePhase::VirtualShadow:
                        // Overlap froxel fog volume compute with VisBuffer + lighting + SSR once VSM finishes.
                        if (splitFog && fogNeedsVSM) {
                            AddPass(scheduler, *bs, bs->FroxelFogPass->VolumeStage());
                        }
                        break;
                    case RenderFrameSchedulePhase::VolumetricsFog:
                        if (bs->VolumetricCloudPass) {
                            AddPass(scheduler, *bs, bs->VolumetricCloudPass->CloudRenderStage());
                        }
                        if (bs->FroxelFogPass) {
                            if (splitFog) {
                                AddPass(scheduler, *bs, bs->FroxelFogPass->ApplyStage());
                            } else {
                                AddPass(scheduler, *bs, *bs->FroxelFogPass);
                            }
                        }
                        break;
                    case RenderFrameSchedulePhase::TransparentAndRefraction:
                        if (bs->CustomDepthPass && pp && pp->UseCustomDepth) {
                            AddPass(scheduler, *bs, *bs->CustomDepthPass);
                        }
                        if (bs->PostProcessBeforeTranslucencyPass && pp && pp->PostProcessMaterialPlanPtr) {
                            AddPass(scheduler, *bs, *bs->PostProcessBeforeTranslucencyPass);
                        }
                        if (bs->TransparentAndRefractionPass) {
                            AddPass(scheduler, *bs, *bs->TransparentAndRefractionPass);
                        }
                        break;
                    case RenderFrameSchedulePhase::ParticlesAndPost:
                        if (bs->SkyboxAndResolvePass) {
                            AddPass(scheduler, *bs, bs->SkyboxAndResolvePass->ParticlesAndResolveStage());
                        }
                        if (bs->GeometrySurfacePass) {
                            AddPass(scheduler, *bs, bs->GeometrySurfacePass->ReactiveMaskStage());
                        }
                        break;
                    case RenderFrameSchedulePhase::PostProcess:
                        if (bs->RTDebugViewPass) {
                            AddPass(scheduler, *bs, *bs->RTDebugViewPass);
                        }
                        if (bs->MaterialDebugViewPass) {
                            AddPass(scheduler, *bs, *bs->MaterialDebugViewPass);
                        }
                        if (bs->PostProcessPass) {
                            AddPass(scheduler, *bs, *bs->PostProcessPass);
                        }
                        break;
                    case RenderFrameSchedulePhase::PhysicsDebugAndCapture:
                        if (bs->SkyboxAndResolvePass) {
                            AddPass(scheduler, *bs, bs->SkyboxAndResolvePass->PhysicsDebugOverlayStage());
                        }
                        break;
                    case RenderFrameSchedulePhase::Export:
                        if (bs->SkyboxAndResolvePass) {
                            AddPass(scheduler, *bs, bs->SkyboxAndResolvePass->ExportStage());
                        }
                        break;
                    default:
                        break;
                }
            }
        };

    } // namespace

    namespace Detail {
        std::unique_ptr<IRenderFeature> CreateAtmospherePostFeature() {
            return std::make_unique<AtmospherePostFeature>();
        }
    } // namespace Detail

} // namespace Kite
