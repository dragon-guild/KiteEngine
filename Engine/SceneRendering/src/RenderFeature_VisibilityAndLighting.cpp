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

#include "Passes/CaptureCoordinator.hpp"
#include "Passes/DDGIPass.hpp"
#include "Passes/DecalBufferPass.hpp"
#include "Passes/EnvironmentCoordinator.hpp"
#include "Passes/ForwardOpaquePass.hpp"
#include "Passes/GTAOPass.hpp"
#include "Passes/GeometrySurfacePass.hpp"
#include "Passes/HiZGenerationPass.hpp"
#include "Passes/PlanarReflectionPass.hpp"
#include "Passes/RayTracedReflectionPass.hpp"
#include "Passes/RayTracedShadowPass.hpp"
#include "Passes/ReflectionCapturePass.hpp"
#include "Passes/SceneDrawListBuilder.hpp"
#include "Passes/SceneFrameState.hpp"
#include "Passes/ScreenSpaceReflectionPass.hpp"
#include "Passes/SubsurfaceScatteringPass.hpp"
#include "Passes/TerrainHeightfieldPass.hpp"
#include "Passes/VisibilityBufferScenePass.hpp"

#include <Kite/ComputeSkinningArena.hpp>
#include <Kite/RHI/RHITexture.hpp>
#include <Kite/DecalData.hpp>
#include <Kite/GeometryVisibilityPolicy.hpp>
#include <Kite/MemoryTelemetry.hpp>
#include <Kite/Profiler.hpp>
#include <Kite/RayTracingASManager.hpp>
#include <Kite/VisBufferBinningData.hpp>
#include <Kite/VisBufferSWRasterizer.hpp>
#include <Kite/VirtualGeometryStreamer.hpp>
#include <Kite/VirtualSplatPagePool.hpp>
#include <Kite/VisibilityBufferData.hpp>
#include <Kite/ViewContext.hpp>

#include <array>
#include <glm/gtc/matrix_inverse.hpp>
#include <string>

namespace Kite {

    namespace {

        void AddPass(RenderPassScheduler& scheduler, BlackboardSceneBindings& bs, IRenderPass& pass) {
            scheduler.AddBorrowed(pass);
            ++bs.RegisteredPassCount;
        }

        class VisibilityGeometryFeature final : public IRenderFeature {
        public:
            const char* GetName() const override { return "VisibilityGeometryFeature"; }
            RenderFeatureStage GetStage() const override { return RenderFeatureStage::VisibilityGeometry; }
            bool IsEnabled(const RenderFeatureContext& ctx) const override {
                return ctx.Blackboard && ctx.Blackboard->Find<BlackboardSceneBindings>() != nullptr;
            }
            void DeclareTransients(RenderFeatureContext& ctx) override {
                if (!ctx.Blackboard) return;
                auto* tp = ctx.Blackboard->Find<BlackboardTransientPlan>();
                const auto* vis = ctx.Blackboard->Find<BlackboardVisibility>();
                if (!tp || !tp->Graph || !vis) return;

                if (vis->UseDecals) {
                    auto normDesc = RHI::RHITextureDesc::RenderTarget2D(
                        tp->Width, tp->Height, RHI::RHITextureFormat::RGBA16_FLOAT, "Transient_Stage1GeomNormal");
                    normDesc.Usage = RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::ColorAttachment |
                                     RHI::RHITextureUsage::Storage | RHI::RHITextureUsage::CopySource | RHI::RHITextureUsage::CopyDest;
                    tp->ResStage1GeomNormal = tp->AddTexture("Stage1GeomNormal", std::move(normDesc), true);

                    auto maskDesc = RHI::RHITextureDesc::RenderTarget2D(
                        tp->Width, tp->Height, RHI::RHITextureFormat::R32_UINT, "Transient_Stage1LayerMask");
                    maskDesc.Usage = RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::ColorAttachment |
                                     RHI::RHITextureUsage::Storage | RHI::RHITextureUsage::CopySource | RHI::RHITextureUsage::CopyDest;
                    tp->ResStage1LayerMask = tp->AddTexture("Stage1LayerMask", std::move(maskDesc), true);

                    auto dbBaseDesc = RHI::RHITextureDesc::StorageTexture2D(
                        tp->Width, tp->Height, kDBufferBaseColorFormat, "Transient_DBufferBaseColor");
                    dbBaseDesc.Usage = RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::Storage |
                                       RHI::RHITextureUsage::CopySource | RHI::RHITextureUsage::CopyDest;
                    tp->ResDBufferBaseColor = tp->AddTexture("DBufferBaseColor", std::move(dbBaseDesc), true);

                    auto dbNormDesc = RHI::RHITextureDesc::StorageTexture2D(
                        tp->Width, tp->Height, kDBufferNormalFormat, "Transient_DBufferNormal");
                    dbNormDesc.Usage = RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::Storage |
                                       RHI::RHITextureUsage::CopySource | RHI::RHITextureUsage::CopyDest;
                    tp->ResDBufferNormal = tp->AddTexture("DBufferNormal", std::move(dbNormDesc), true);

                    auto dbRoughDesc = RHI::RHITextureDesc::StorageTexture2D(
                        tp->Width, tp->Height, kDBufferRoughMetalWeightFormat, "Transient_DBufferRoughMetal");
                    dbRoughDesc.Usage = RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::Storage |
                                        RHI::RHITextureUsage::CopySource | RHI::RHITextureUsage::CopyDest;
                    tp->ResDBufferRoughMetal = tp->AddTexture("DBufferRoughMetal", std::move(dbRoughDesc), true);

                    if (vis->UseDecalEmissive) {
                        auto dbEmissiveDesc = RHI::RHITextureDesc::StorageTexture2D(
                            tp->Width, tp->Height, RHI::RHITextureFormat::RGBA16_FLOAT, "Transient_DBufferEmissive");
                        dbEmissiveDesc.Usage = RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::Storage |
                                               RHI::RHITextureUsage::CopySource | RHI::RHITextureUsage::CopyDest;
                        tp->ResDBufferEmissive = tp->AddTexture("DBufferEmissive", std::move(dbEmissiveDesc), true);
                    }
                }

                if (vis->WantVisBufferGBuffer) {
                    const std::array<RHI::RHITextureFormat, 4> gbFmts = {
                        kVisGBuffer0Format, kVisGBuffer1Format, kVisGBuffer2Format, kVisGBuffer3Format
                    };
                    for (size_t gi = 0u; gi < 4u; ++gi) {
                        auto gbDesc = RHI::RHITextureDesc::StorageTexture2D(
                            tp->Width, tp->Height, gbFmts[gi], "Transient_VisGBuffer" + std::to_string(gi));
                        gbDesc.Usage = RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::Storage |
                                       RHI::RHITextureUsage::CopySource | RHI::RHITextureUsage::CopyDest;
                        tp->ResVisGBuffers[gi] = tp->AddTexture("VisGBuffer" + std::to_string(gi), std::move(gbDesc));
                    }
                }
                if (vis->WantVisBufferSW) {
                    if (vis->SWUsesBufferFallback) {
                        auto bufDesc = VisBufferSWRasterizer::MakeTransientBufferDesc(
                            tp->Width, tp->Height, "Transient_VisBuffer64Buf");
                        const uint64_t estBytes = ComputeVisBuffer64SwizzledElementCount(tp->Width, tp->Height) * sizeof(uint64_t);
                        tp->ResVisBuffer64 = tp->AddBuffer("VisBuffer64", std::move(bufDesc), estBytes, true);
                    } else {
                        auto imgDesc = VisBufferSWRasterizer::MakeTransientImageDesc(
                            tp->Width, tp->Height, "Transient_VisBuffer64");
                        tp->ResVisBuffer64 = tp->AddTexture("VisBuffer64", std::move(imgDesc), true);
                    }
                }
            }
            void BindRealizedTransients(RenderFeatureContext& ctx) override {
                if (!ctx.Blackboard) return;
                const auto* tp = ctx.Blackboard->Find<BlackboardTransientPlan>();
                auto* vis = ctx.Blackboard->Find<BlackboardVisibility>();
                if (!tp || !tp->Scope || !vis) return;

                if (tp->ResStage1GeomNormal != UINT32_MAX) vis->Stage1GeomNormalTex = tp->Scope->GetTexture(tp->ResStage1GeomNormal);
                if (tp->ResStage1LayerMask != UINT32_MAX) vis->Stage1LayerMaskTex = tp->Scope->GetTexture(tp->ResStage1LayerMask);
                if (tp->ResDBufferBaseColor != UINT32_MAX) vis->DecalDBufferBaseColorTex = tp->Scope->GetTexture(tp->ResDBufferBaseColor);
                if (tp->ResDBufferNormal != UINT32_MAX) vis->DecalDBufferNormalTex = tp->Scope->GetTexture(tp->ResDBufferNormal);
                if (tp->ResDBufferRoughMetal != UINT32_MAX) vis->DecalDBufferRoughMetalTex = tp->Scope->GetTexture(tp->ResDBufferRoughMetal);
                if (tp->ResDBufferEmissive != UINT32_MAX) vis->DecalDBufferEmissiveTex = tp->Scope->GetTexture(tp->ResDBufferEmissive);
                for (size_t gi = 0u; gi < 4u; ++gi) {
                    if (tp->ResVisGBuffers[gi] != UINT32_MAX) {
                        vis->VisGBufferTex[gi] = tp->Scope->GetTexture(tp->ResVisGBuffers[gi]);
                    }
                }
                if (tp->ResVisBuffer64 != UINT32_MAX) {
                    if (vis->SWUsesBufferFallback) {
                        vis->VisBuffer64Buf = tp->Scope->GetBuffer(tp->ResVisBuffer64);
                    } else {
                        vis->VisBuffer64ImageTex = tp->Scope->GetTexture(tp->ResVisBuffer64);
                    }
                }
            }
            void Setup(RenderFeatureContext& ctx) override {
                auto* bs = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardSceneBindings>() : nullptr;
                const auto* base = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardBaseTargets>() : nullptr;
                const auto* vis = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardVisibility>() : nullptr;
                if (!bs || !base || !vis || !ctx.View || !ctx.Settings) return;

                auto* fs = bs->SceneFrame;
                if (bs->VisibilityBufferScenePass && bs->VisBinding) {
                    bs->VisibilityBufferScenePass->SetFrameInputs(*bs->VisBinding);
                }
                if (!base->CaptureActive && !base->PlanarActive &&
                    ctx.Settings->NaniteVisualize != NaniteVisualizeMode::None &&
                    (!vis->UseVisibilityBuffer || !bs->VisibilityBufferScenePass ||
                     !bs->VisibilityBufferScenePass->IsNaniteVisualizeAvailable())) {
                    ctx.View->Diagnostics().AddFallback(
                        "nanite_visualize_unavailable: VisibilityBuffer route inactive (MSAA 1x and Visibility route required)");
                }
                if (bs->DecalBufferPass) {
                    Passes::DecalBufferFrameBinding decalBind{};
                    decalBind.Enabled = vis->UseDecals;
                    if (vis->UseDecals) {
                        decalBind.World = ctx.World;
                        decalBind.Camera = &ctx.View->GetInput().Camera;
                        decalBind.Settings = ctx.Settings;
                        decalBind.MaterialTextures = bs->MaterialTextures;
                        if (bs->ActiveDecalIndices) {
                            decalBind.ActiveDecalIndices = *bs->ActiveDecalIndices;
                        }
                        decalBind.OmittedViewDecalCount = bs->DecalTelemetry ? bs->DecalTelemetry->OmittedViewDecals : 0u;
                        decalBind.ViewProjectionZO = bs->ViewProjZO;
                        decalBind.InvViewProjectionZO = glm::inverse(bs->ViewProjZO);
                        decalBind.Jitter = ctx.View->GetInput().Jitter;
                        decalBind.TimeSeconds = ctx.World ? ctx.World->SceneTime : 0.0f;
                        decalBind.Width = base->Width;
                        decalBind.Height = base->Height;
                        decalBind.SceneDepthTex = base->SceneDepthWrapper;
                        decalBind.Stage1GeomNormalTex = vis->Stage1GeomNormalTex;
                        decalBind.Stage1LayerMaskTex = vis->Stage1LayerMaskTex;
                        decalBind.DBufferBaseColorTex = vis->DecalDBufferBaseColorTex;
                        decalBind.DBufferNormalTex = vis->DecalDBufferNormalTex;
                        decalBind.DBufferRoughMetalTex = vis->DecalDBufferRoughMetalTex;
                        decalBind.DBufferEmissiveTex = vis->UseDecalEmissive ? vis->DecalDBufferEmissiveTex : nullptr;
                        decalBind.CorrespondenceHashTex = vis->DecalCorrespondenceTex;
                        decalBind.SceneDepthRes = base->SceneDepth;
                        decalBind.Stage1GeomNormalRes = vis->Stage1GeomNormalRes;
                        decalBind.Stage1LayerMaskRes = vis->Stage1LayerMaskRes;
                        decalBind.DBufferBaseColorRes = vis->DecalDBufferBaseColorRes;
                        decalBind.DBufferNormalRes = vis->DecalDBufferNormalRes;
                        decalBind.DBufferRoughMetalRes = vis->DecalDBufferRoughMetalRes;
                        decalBind.DBufferEmissiveRes = vis->UseDecalEmissive ? vis->DecalDBufferEmissiveRes : UINT32_MAX;
                        decalBind.CorrespondenceHashRes = vis->DecalCorrespondenceRes;
                        decalBind.DispatchCount = fs ? &fs->DispatchCount : nullptr;
                        decalBind.Diagnostics = &ctx.View->Diagnostics();
                    }
                    bs->DecalBufferPass->SetFrameInputs(std::move(decalBind));
                    bs->DecalBufferPass->SetClearCorrespondenceTarget(
                        vis->NeedDecalZeroClear ? vis->DecalCorrespondenceTex : nullptr,
                        vis->NeedDecalZeroClear ? vis->DecalCorrespondenceRes : UINT32_MAX,
                        base->Width, base->Height, fs ? &fs->DispatchCount : nullptr);

                    Passes::DecalEmissiveCompositeBinding emissiveBind{};
                    emissiveBind.Enabled = vis->UseDecals && vis->UseDecalEmissive &&
                                           vis->DecalDBufferEmissiveTex && base->ForwardOutSlot.RTV;
                    if (emissiveBind.Enabled) {
                        emissiveBind.DBufferEmissiveTex = vis->DecalDBufferEmissiveTex;
                        emissiveBind.DBufferEmissiveRes = vis->DecalDBufferEmissiveRes;
                        emissiveBind.EmissiveTargetRes = base->ForwardOutSlot.Res;
                        emissiveBind.EmissiveTargetRTV = base->ForwardOutSlot.RTV;
                        emissiveBind.EmissiveTargetFormat = RHI::FromNRIFormat(base->SceneTargetFormat);
                        emissiveBind.Width = base->Width;
                        emissiveBind.Height = base->Height;
                        emissiveBind.DrawCallCount = fs ? fs->DrawCallCount : nullptr;
                    }
                    bs->DecalBufferPass->SetEmissiveCompositeInputs(std::move(emissiveBind));
                }
            }
            void RegisterPhasePasses(RenderFrameSchedulePhase phase,
                                     RenderFeatureContext& ctx,
                                     RenderPassScheduler& scheduler) override {
                auto* bs = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardSceneBindings>() : nullptr;
                const auto* vis = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardVisibility>() : nullptr;
                const auto* lt = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardLighting>() : nullptr;
                const auto* terrain = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardTerrainClipmap>() : nullptr;
                if (!bs || !vis) return;

                if (phase == RenderFrameSchedulePhase::VisibilityAndSkinning) {
                    if (bs->VGUpdatePass && bs->SceneFrame && bs->SceneFrame->VGBindings.Active) {
                        AddPass(scheduler, *bs, *bs->VGUpdatePass);
                    }
                    if (bs->ComputeSkinningArenaPtr && bs->ComputeSkinningArenaPtr->HasActiveDispatches()) {
                        AddPass(scheduler, *bs, bs->ComputeSkinningArenaPtr->StagePass());
                    }
                    if (vis->UseVisibilityBuffer && bs->VisibilityBufferScenePass) {
                        AddPass(scheduler, *bs, bs->VisibilityBufferScenePass->DAGSelectStage());
                        AddPass(scheduler, *bs, bs->VisibilityBufferScenePass->Phase1CullStage());
                        AddPass(scheduler, *bs, bs->VisibilityBufferScenePass->RasterStage());
                        AddPass(scheduler, *bs, bs->VisibilityBufferScenePass->HiZMaxStage());
                        AddPass(scheduler, *bs, bs->VisibilityBufferScenePass->Phase2RetestStage());
                        AddPass(scheduler, *bs, bs->VisibilityBufferScenePass->Phase2RasterStage());
                        AddPass(scheduler, *bs, bs->VisibilityBufferScenePass->SWRasterStage());
                        AddPass(scheduler, *bs, bs->VisibilityBufferScenePass->DepthExportStage());
                        if (terrain && terrain->UseTerrainClipmap &&
                            bs->TerrainHeightfieldPass && bs->TerrainHeightfieldPass->IsInitialized()) {
                            AddPass(scheduler, *bs, bs->TerrainHeightfieldPass->VisRasterStage());
                        }
                        if (vis->UseDecals) {
                            AddPass(scheduler, *bs, bs->VisibilityBufferScenePass->Stage1ExtractStage());
                        }
                    }
                    return;
                }

                if (phase == RenderFrameSchedulePhase::DecalAndForwardDepthPrepass) {
                    if (vis->UseDecals) {
                        if (bs->DecalBufferPass) {
                            AddPass(scheduler, *bs, bs->DecalBufferPass->TileCullStage());
                            AddPass(scheduler, *bs, bs->DecalBufferPass->ProjectStage());
                        }
                    } else if (vis->NeedDecalZeroClear && bs->DecalBufferPass) {
                        AddPass(scheduler, *bs, bs->DecalBufferPass->ClearCorrespondenceStage());
                    }
                    return;
                }

                if (phase == RenderFrameSchedulePhase::VisibilityResolve) {
                    if (vis->UseVisibilityBuffer && bs->VisibilityBufferScenePass) {
                        AddPass(scheduler, *bs, bs->VisibilityBufferScenePass->BinClassifyStage());
                        AddPass(scheduler, *bs, bs->VisibilityBufferScenePass->MaterialEvaluateStage());
                        if (terrain && terrain->UseTerrainClipmap &&
                            bs->TerrainHeightfieldPass && bs->TerrainHeightfieldPass->IsInitialized()) {
                            AddPass(scheduler, *bs, bs->TerrainHeightfieldPass->MatEvalStage());
                        }
                        AddPass(scheduler, *bs, bs->VisibilityBufferScenePass->DeferredTileClassifyStage());
                        if (lt && lt->UseRTShadows && bs->RayTracedShadowPass) {
                            AddPass(scheduler, *bs, *bs->RayTracedShadowPass);
                        }
                        AddPass(scheduler, *bs, bs->VisibilityBufferScenePass->DeferredLightingStage());
                        AddPass(scheduler, *bs, bs->VisibilityBufferScenePass->CompositeStage());
                    }
                    if (bs->VGFeedbackPass && bs->SceneFrame && bs->SceneFrame->VGBindings.Active) {
                        AddPass(scheduler, *bs, *bs->VGFeedbackPass);
                    }
                    return;
                }

                if (phase == RenderFrameSchedulePhase::PostOpaqueSurfaceNormal) {
                    if (vis->UseDecals && vis->UseDecalEmissive && bs->DecalBufferPass) {
                        AddPass(scheduler, *bs, bs->DecalBufferPass->EmissiveCompositeStage());
                    }
                    return;
                }

                if (phase == RenderFrameSchedulePhase::NaniteVisualize) {
                    if (vis->UseVisibilityBuffer && bs->VisibilityBufferScenePass && vis->EnableNaniteVisualize) {
                        AddPass(scheduler, *bs, bs->VisibilityBufferScenePass->NaniteVisualizeStage());
                    }
                }
            }
            void PublishDiagnostics(RenderFeatureContext& ctx) override {
                if (!ctx.View || !ctx.Settings || !ctx.Blackboard) return;
                const auto* bs = ctx.Blackboard->Find<BlackboardSceneBindings>();
                const auto* vis = ctx.Blackboard->Find<BlackboardVisibility>();
                if (!bs || !vis) return;

                RenderNaniteDiagnostic naniteDiag{};
                naniteDiag.Active = vis->UseVisibilityBuffer && (bs->VisibilityBufferScenePass != nullptr);
                naniteDiag.TwoStageResolveActive = naniteDiag.Active && bs->VisibilityBufferScenePass->IsTwoStageResolveAvailable();
                naniteDiag.SWRasterActive = naniteDiag.Active && bs->VisibilityBufferScenePass->WasLastSWRasterActive();
                naniteDiag.SWUsesBufferFallback = naniteDiag.Active &&
                    bs->VisibilityBufferScenePass->WasLastSWRasterActive() &&
                    (bs->VisibilityBufferScenePass->UsesSWBufferFallback() ||
                     (ctx.Settings->ForceNaniteSWBufferFallback && bs->VisibilityBufferScenePass->SupportsSWBufferFallback()));
                naniteDiag.MeshShaderRouteActive = naniteDiag.Active && bs->VisibilityBufferScenePass->WasLastMeshShaderUsed();
                naniteDiag.VisualizeMode = NaniteVisualizeModeName(ctx.Settings->NaniteVisualize);
                if (bs->LastReceiverSurfaceStats) {
                    const auto& stats = *bs->LastReceiverSurfaceStats;
                    naniteDiag.EligibleVisDrawCount = stats.EligibleVisDrawCount;
                    naniteDiag.FallbackForwardDrawCount = stats.FallbackForwardDrawCount;
                    naniteDiag.SkeletalForwardDrawCount = stats.SkeletalForwardDrawCount;
                    naniteDiag.MaterialGraphBindlessDrawCount = stats.MaterialGraphBindlessDrawCount;
                    naniteDiag.VisBufferBytes = stats.VisBufferBytes;
                }
                naniteDiag.DAGCandidateInstances = naniteDiag.Active ? bs->VisibilityBufferScenePass->GetLastDAGCandidateCount() : 0u;
                naniteDiag.ActiveCullBucketMask = naniteDiag.Active ? bs->VisibilityBufferScenePass->GetLastActiveCullMask() : 0u;
                naniteDiag.ActiveWPOPassCount = naniteDiag.Active ? bs->VisibilityBufferScenePass->GetLastActiveWPOCount() : 0u;
                naniteDiag.PagePoolUsedBytes = MemoryTelemetryRegistry::Get().GetDomainStats(MemoryDomain::NaniteFixedSlotPagePool).CurrentBytes;
                naniteDiag.StreamingActive = (naniteDiag.PagePoolUsedBytes > 0ull);
                if (bs->SceneFrame && bs->SceneFrame->VGStreamer && bs->SceneFrame->VGStreamer->IsValid()) {
                    const auto vgStats = bs->SceneFrame->VGStreamer->GetStats();
                    naniteDiag.PagePoolBudgetBytes = vgStats.PoolStats.CapacityBytes;
                    naniteDiag.ResidentPages = vgStats.ResidentPageCount;
                    naniteDiag.TotalPagesEvicted = static_cast<uint32_t>(vgStats.TotalPagesEvicted);
                    naniteDiag.WaitingDependencyPages = vgStats.WaitingDependencyPageCount;
                    naniteDiag.TotalPagesRequested = vgStats.TotalPagesRequested;
                    naniteDiag.TotalPagesUploaded = vgStats.TotalPagesUploaded;
                    naniteDiag.RegisteredStreamingAssets = vgStats.RegisteredAssetCount;
                    naniteDiag.StreamingAsyncCopiesCompleted = vgStats.TotalAsyncCopySubmissions;
                    naniteDiag.StreamingActive = naniteDiag.StreamingActive || (vgStats.RegisteredAssetCount > 0u);
                }
                {
                    const auto splatStats = VirtualSplatPagePool::Get().GetStats();
                    naniteDiag.VirtualSplatResidentPages = splatStats.ResidentPageCount;
                    naniteDiag.VirtualSplatCapacityPages = splatStats.PhysicalSlotCapacity;
                    naniteDiag.VirtualSplatBytes = (splatStats.BackingBytes > 0ull)
                        ? splatStats.BackingBytes
                        : MemoryTelemetryRegistry::Get().GetDomainStats(MemoryDomain::VirtualSplatPool).CurrentBytes;
                    naniteDiag.VirtualSplatEvictions = splatStats.EvictionCount;
                }
                naniteDiag.TessellationActive = naniteDiag.Active && bs->VisibilityBufferScenePass->WasLastTessellationActive();
                naniteDiag.TessellatedInstanceCount = naniteDiag.Active ? bs->VisibilityBufferScenePass->GetLastTessellatedInstanceCount() : 0u;
                naniteDiag.TessellationDiceQueueBytes = naniteDiag.Active
                    ? bs->VisibilityBufferScenePass->GetTessDiceQueueBytes()
                    : MemoryTelemetryRegistry::Get().GetDomainStats(MemoryDomain::TessellationDiceQueue).CurrentBytes;
#if KITE_ENABLE_PROFILER
                {
                    auto& profiler = ProfilerSession::Get();
                    ProfilerNaniteTelemetrySnapshot profNanite{};
                    profNanite.PagePoolUsedBytes = naniteDiag.PagePoolUsedBytes;
                    profNanite.PagePoolBudgetBytes = naniteDiag.PagePoolBudgetBytes;
                    profNanite.TotalPagesRequested = naniteDiag.TotalPagesRequested;
                    profNanite.TotalPagesUploaded = naniteDiag.TotalPagesUploaded;
                    profNanite.TotalPagesEvicted = naniteDiag.TotalPagesEvicted;
                    profNanite.StreamingAsyncCopiesCompleted = naniteDiag.StreamingAsyncCopiesCompleted;
                    profNanite.VirtualSplatBytes = naniteDiag.VirtualSplatBytes;
                    profNanite.VirtualSplatEvictions = naniteDiag.VirtualSplatEvictions;
                    profNanite.TessellationDiceQueueBytes = naniteDiag.TessellationDiceQueueBytes;
                    profNanite.EligibleVisDrawCount = naniteDiag.EligibleVisDrawCount;
                    profNanite.DAGCandidateInstances = naniteDiag.DAGCandidateInstances;
                    profNanite.ResidentPages = naniteDiag.ResidentPages;
                    profNanite.WaitingDependencyPages = naniteDiag.WaitingDependencyPages;
                    profNanite.RegisteredStreamingAssets = naniteDiag.RegisteredStreamingAssets;
                    profNanite.VirtualSplatResidentPages = naniteDiag.VirtualSplatResidentPages;
                    profNanite.VirtualSplatCapacityPages = naniteDiag.VirtualSplatCapacityPages;
                    profNanite.TessellatedInstanceCount = naniteDiag.TessellatedInstanceCount;
                    profNanite.Active = naniteDiag.Active;
                    profNanite.StreamingActive = naniteDiag.StreamingActive;
                    profNanite.TessellationActive = naniteDiag.TessellationActive;
                    profNanite.Valid = true;
                    profiler.AttachNaniteTelemetry(profiler.GetCurrentFrameIndex(), profNanite);
                }
#endif
                ctx.View->Diagnostics().SetNaniteDiagnostic(std::move(naniteDiag));

                RenderSkeletalNaniteDiagnostic skelDiag{};
                skelDiag.DeformedArenaBudgetBytes = static_cast<uint64_t>(ctx.Settings->SkeletalDeformedArenaBudgetMB) * 1024ull * 1024ull;
                if (bs->ComputeSkinningArenaPtr && bs->ComputeSkinningArenaPtr->IsInitialized()) {
                    const auto st = bs->ComputeSkinningArenaPtr->GetTelemetry();
                    skelDiag.ActiveSkinCount = st.ActiveSkinCount;
                    skelDiag.DeformedVertexCount = st.DeformedVertexCount;
                    skelDiag.DeformedClusterCount = st.DeformedClusterCount;
                    skelDiag.FallbackToSpace6Count = st.FallbackToSpace6Count;
                    skelDiag.DeformedArenaUsedBytes = st.UsedBytes;
                    skelDiag.DeformedArenaCapacityBytes = st.CapacityBytes;
                    if (st.BudgetBytes > 0ull) {
                        skelDiag.DeformedArenaBudgetBytes = st.BudgetBytes;
                    }
                    skelDiag.Active = (st.ActiveSkinCount > 0u);
                }
                ctx.View->Diagnostics().SetSkeletalNaniteDiagnostic(std::move(skelDiag));

                RenderDeferredTileBinningDiagnostic defTileDiag{};
                defTileDiag.Active = naniteDiag.Active && bs->VisibilityBufferScenePass->WasLastDeferredTileBinningUsed();
                if (bs->VisibilityBufferScenePass) {
                    const auto& vp = bs->VisibilityBufferScenePass->GetPass();
                    defTileDiag.MaxTileCapacity = vp.GetPreparedDeferredTileCapacity();
                    VisDeferredTileTelemetry tileTelem{};
                    if (vp.GetLastResolvedDeferredTileTelemetry(tileTelem)) {
                        defTileDiag.TelemetryValid = true;
                        defTileDiag.TotalTiles = tileTelem.TotalTiles;
                        defTileDiag.SimpleTiles = tileTelem.SimpleTiles;
                        defTileDiag.ExtendedTiles = tileTelem.ExtendedTiles;
                        defTileDiag.CharacterTiles = vp.GetLastResolvedDeferredCharacterTileCount();
                        defTileDiag.SkippedTiles = tileTelem.SkippedTiles;
                        defTileDiag.OverflowTiles = tileTelem.OverflowTiles;
                        defTileDiag.Flags = tileTelem.Flags;
                        defTileDiag.FallbackToFullExtended = (tileTelem.Flags & kVisDeferredTelemFlagGlobalFallback) != 0u;
                    }
                }
                ctx.View->Diagnostics().SetDeferredTileBinningDiagnostic(std::move(defTileDiag));
            }
        };

        class LightingReflectionsFeature final : public IRenderFeature {
        public:
            const char* GetName() const override { return "LightingReflectionsFeature"; }
            RenderFeatureStage GetStage() const override { return RenderFeatureStage::LightingReflections; }
            bool IsEnabled(const RenderFeatureContext& ctx) const override {
                return ctx.Blackboard && ctx.Blackboard->Find<BlackboardSceneBindings>() != nullptr;
            }
            void DeclareTransients(RenderFeatureContext& ctx) override {
                if (!ctx.Blackboard || !ctx.View) return;
                auto* tp = ctx.Blackboard->Find<BlackboardTransientPlan>();
                const auto* lt = ctx.Blackboard->Find<BlackboardLighting>();
                if (!tp || !tp->Graph || !lt) return;

                if (lt->UseGTAO) {
                    auto gtaoDesc = RHI::RHITextureDesc::StorageTexture2D(
                        (std::max)(1u, tp->Width >> 1u), (std::max)(1u, tp->Height >> 1u),
                        RHI::RHITextureFormat::RGBA16_FLOAT, "Transient_GTAO");
                    gtaoDesc.Usage = BlackboardTransientPlan::AliasedHDRUsage();
                    tp->ResGTAO = tp->AddTexture("GTAO", std::move(gtaoDesc));

                    auto gtaoResolvedDesc = RHI::RHITextureDesc::StorageTexture2D(
                        tp->Width, tp->Height,
                        RHI::RHITextureFormat::RGBA16_FLOAT, "Transient_GTAOResolved");
                    gtaoResolvedDesc.Usage = BlackboardTransientPlan::AliasedHDRUsage();
                    tp->ResGTAOResolved = tp->AddTexture("GTAOResolved", std::move(gtaoResolvedDesc));
                }
                if (lt->UseReflectionMRTAtSetup) {
                    auto envDesc = RHI::RHITextureDesc::RenderTarget2D(
                        tp->Width, tp->Height, RHI::RHITextureFormat::RGBA16_FLOAT, "Transient_ReflectionEnvironment");
                    envDesc.Usage = BlackboardTransientPlan::AliasedHDRUsage();
                    tp->ResReflectionEnvironment = tp->AddTexture("ReflectionEnvironment", std::move(envDesc));

                    auto respDesc = RHI::RHITextureDesc::RenderTarget2D(
                        tp->Width, tp->Height, RHI::RHITextureFormat::RGBA16_FLOAT, "Transient_ReflectionResponse");
                    respDesc.Usage = BlackboardTransientPlan::AliasedHDRUsage();
                    tp->ResReflectionResponse = tp->AddTexture("ReflectionResponse", std::move(respDesc));
                }
                if (lt->UseSSS) {
                    auto diffDesc = RHI::RHITextureDesc::RenderTarget2D(
                        tp->Width, tp->Height, RHI::RHITextureFormat::RGBA16_FLOAT, "Transient_SSSDiffuse");
                    diffDesc.Usage = BlackboardTransientPlan::AliasedHDRUsage();
                    tp->ResSSSDiffuse = tp->AddTexture("SubsurfaceDiffuse", std::move(diffDesc));

                    auto ctrlDesc = RHI::RHITextureDesc::RenderTarget2D(
                        tp->Width, tp->Height, RHI::RHITextureFormat::RGBA16_FLOAT, "Transient_SSSControl");
                    ctrlDesc.Usage = BlackboardTransientPlan::AliasedHDRUsage();
                    tp->ResSSSControl = tp->AddTexture("SubsurfaceControl", std::move(ctrlDesc));

                    auto crispDesc = RHI::RHITextureDesc::RenderTarget2D(
                        tp->Width, tp->Height, RHI::RHITextureFormat::RGBA16_FLOAT, "Transient_SSSCrisp");
                    crispDesc.Usage = BlackboardTransientPlan::AliasedHDRUsage();
                    tp->ResSSSCrisp = tp->AddTexture("SubsurfaceCrisp", std::move(crispDesc));

                    auto desc = RHI::RHITextureDesc::RenderTarget2D(
                        tp->Width, tp->Height, RHI::RHITextureFormat::RGBA16_FLOAT, "Transient_SSSTemp");
                    desc.Usage = BlackboardTransientPlan::AliasedHDRUsage();
                    tp->ResSSSTemp = tp->AddTexture("SubsurfaceTemp", std::move(desc));
                }
                if (lt->UseSSR) {
                    auto desc = RHI::RHITextureDesc::StorageTexture2D(
                        tp->Width, tp->Height,
                        tp->UseHDRScreenStorage ? RHI::RHITextureFormat::RGBA16_FLOAT : tp->DisplayColorFormat,
                        "Transient_ScreenStorage");
                    desc.Usage = BlackboardTransientPlan::AliasedHDRUsage();
                    tp->ResScreenStorage = tp->AddTexture("ScreenStorage", std::move(desc));
                    for (uint32_t level = 0; level < 4u; ++level) {
                        const uint32_t lw = (std::max)(1u, tp->Width >> (level + 1u));
                        const uint32_t lh = (std::max)(1u, tp->Height >> (level + 1u));
                        auto cDesc = RHI::RHITextureDesc::StorageTexture2D(
                            lw, lh, RHI::RHITextureFormat::RGBA16_FLOAT, "Transient_SSRColor" + std::to_string(level));
                        cDesc.Usage = BlackboardTransientPlan::AliasedHDRUsage();
                        tp->ResSSRColors[level] = tp->AddTexture("SSRColor" + std::to_string(level), std::move(cDesc));
                    }
                }
            }
            void BindRealizedTransients(RenderFeatureContext& ctx) override {
                if (!ctx.Blackboard) return;
                const auto* tp = ctx.Blackboard->Find<BlackboardTransientPlan>();
                auto* lt = ctx.Blackboard->Find<BlackboardLighting>();
                if (!tp || !tp->Scope || !lt) return;

                if (tp->ResGTAO != UINT32_MAX) lt->GTAOTex = tp->Scope->GetTexture(tp->ResGTAO);
                if (tp->ResGTAOResolved != UINT32_MAX) lt->GTAOResolvedTex = tp->Scope->GetTexture(tp->ResGTAOResolved);
                if (tp->ResReflectionEnvironment != UINT32_MAX) {
                    lt->ReflectionEnvironmentTex = tp->Scope->GetTexture(tp->ResReflectionEnvironment);
                }
                if (tp->ResReflectionResponse != UINT32_MAX) {
                    lt->ReflectionResponseTex = tp->Scope->GetTexture(tp->ResReflectionResponse);
                }
                if (tp->ResSSSDiffuse != UINT32_MAX) lt->SubsurfaceDiffuseTex = tp->Scope->GetTexture(tp->ResSSSDiffuse);
                if (tp->ResSSSControl != UINT32_MAX) lt->SubsurfaceControlTex = tp->Scope->GetTexture(tp->ResSSSControl);
                if (tp->ResSSSCrisp != UINT32_MAX) lt->SubsurfaceCrispTex = tp->Scope->GetTexture(tp->ResSSSCrisp);
                if (tp->ResSSSTemp != UINT32_MAX) lt->SubsurfaceTempTex = tp->Scope->GetTexture(tp->ResSSSTemp);
                if (tp->ResScreenStorage != UINT32_MAX) lt->ScreenStorageTex = tp->Scope->GetTexture(tp->ResScreenStorage);
                for (uint32_t level = 0; level < 4u; ++level) {
                    if (tp->ResSSRColors[level] != UINT32_MAX) {
                        lt->SSRColorTargets[level] = tp->Scope->GetTexture(tp->ResSSRColors[level]);
                    }
                }
            }
            void Setup(RenderFeatureContext& ctx) override {
                auto* bs = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardSceneBindings>() : nullptr;
                const auto* base = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardBaseTargets>() : nullptr;
                const auto* vis = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardVisibility>() : nullptr;
                const auto* lt = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardLighting>() : nullptr;
                const auto* pp = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardPostProcess>() : nullptr;
                const auto* atmo = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardAtmosphere>() : nullptr;
                if (!bs || !base || !vis || !lt || !pp || !ctx.View || !ctx.Settings) return;

                const auto& camera = ctx.View->GetInput().Camera;
                const auto targets = ctx.View->GetTargets();
                auto* fs = bs->SceneFrame;
                uint32_t dummyDispatch = 0u;
                uint32_t* dispatchPtr = fs ? &fs->DispatchCount : &dummyDispatch;

                if (bs->GTAOPass) {
                    bs->GTAOPass->SetFrameInputs({
                        lt->UseGTAO, true,
                        { base->BaseSceneColorRes, base->Output, base->SceneDepth, lt->GTAODepth,
                          vis->UseDecals ? vis->Stage1GeomNormalRes : base->SceneNormal,
                          lt->GTAOStorage, lt->GTAOResolvedStorage, vis->UseDecals },
                        ctx.World, &camera, ctx.Settings, targets, bs->ProjZO,
                        base->BaseSceneTargetTexture, bs->SceneDepthTexture, base->BaseSceneTargetRTV, base->SceneTargetFormat,
                        base->Width, base->Height, dispatchPtr,
                        base->OpaqueSceneColorTex,
                        vis->FuseDepthNormalPrepass ? base->SceneDepthWrapper : base->OpaqueSceneDepthTex,
                        vis->UseDecals ? vis->Stage1GeomNormalTex : bs->OpaqueSceneNormal,
                        vis->UseDecals,
                        lt->GTAOTex, lt->GTAOResolvedTex
                    });
                }
                if (bs->DDGIPass && fs) {
                    if (fs->CurrentGIFrame.EffectiveBackend == DDGIBackendMode::RTDDGI) {
                        const bool rtReady = bs->DDGIPass->SupportsRayTracing() &&
                            bs->RayTracingASManagerPtr && bs->RayTracingASManagerPtr->IsInitialized() &&
                            bs->RayTracingASManagerPtr->GetTLAS().IsValid() &&
                            bs->RayTracingASManagerPtr->GetTelemetry().TLASInstanceCount > 0u;
                        if (!rtReady) {
                            fs->CurrentGIFrame.EffectiveBackend = DDGIBackendMode::RasterCapture;
                            fs->DDGIPlanData.EffectiveBackend = DDGIBackendMode::RasterCapture;
                            if (fs->LastGIFrame) {
                                fs->LastGIFrame->EffectiveBackend = DDGIBackendMode::RasterCapture;
                                fs->LastGIFrame->Diagnostic =
                                    "ddgi_experimental_update_scheduled; rt_ddgi_tlas_empty_fallback: RasterCapture";
                            }
                        }
                    }
                    Passes::DDGIRTInputs ddgiRT{};
                    if (lt->UseDDGI && fs->CurrentGIFrame.EffectiveBackend == DDGIBackendMode::RTDDGI) {
                        ddgiRT.ASManager = bs->RayTracingASManagerPtr;
                        ddgiRT.EnvCoordinator = bs->EnvCoordinator;
                        ddgiRT.Atmosphere = atmo;
                        ddgiRT.Camera = &camera;
                        ddgiRT.Settings = ctx.Settings;
                        ddgiRT.World = ctx.World;
                        ddgiRT.Lighting = &fs->Lighting.Scene;
                        ddgiRT.SkyViewLUT = (atmo && atmo->UsePhysicalAtmosphere && atmo->SkyViewLUT &&
                                             atmo->SkyViewLUT->IsValid() && atmo->SkyViewRes != UINT32_MAX)
                            ? atmo->SkyViewRes : UINT32_MAX;
                        ddgiRT.TransmittanceLUT = (atmo && atmo->UsePhysicalAtmosphere && atmo->TransmittanceLUT &&
                                                   atmo->TransmittanceLUT->IsValid() && atmo->TransmittanceRes != UINT32_MAX)
                            ? atmo->TransmittanceRes : UINT32_MAX;
                        ddgiRT.FrameIndex = ctx.View->GetFrameIndex();
                    }
                    bs->DDGIPass->SetFrameInputs({
                        lt->UseDDGI, &fs->DDGIPlanData,
                        lt->DDGICaptureColorRes, lt->DDGICaptureDepthRes, lt->DDGIOutput, lt->DDGIDistanceOutput,
                        base->Output, base->Output, false, false, {}, {},
                        ddgiRT,
                        bs->LastDrawCallCount, dispatchPtr, fs
                    });
                }
                if (bs->GeometrySurfacePass && fs) {
                    Passes::GeometrySurfaceFrameBinding mvBind{};
                    mvBind.Mode = Passes::GeometrySurfaceMode::MotionVectors;
                    mvBind.Enabled = pp->UseVelocity;
                    mvBind.SurfaceNormalPassName = "SurfaceNormal";
                    mvBind.SceneDepth = base->SceneDepth;
                    mvBind.TargetDepth = pp->MotionDepth;
                    mvBind.Velocity = pp->VelocityTarget;
                    mvBind.MotionPreviousDepth = pp->MotionDepth;
                    mvBind.DrawList = &fs->DrawList;
                    mvBind.Builder = bs->DrawListBuilder;
                    mvBind.VelocityTexture = pp->VelocityTex;
                    mvBind.MotionPreviousDepthTexture = pp->MotionPreviousDepth;
                    mvBind.SceneDepthDSV = bs->SceneDepthDSV;
                    mvBind.DepthFormat = base->DepthFormat;
                    mvBind.SampleCount = base->SampleCount;
                    mvBind.Width = base->Width;
                    mvBind.Height = base->Height;
                    mvBind.ReverseWinding = base->ReverseWinding;
                    mvBind.RenderParticles = ctx.Settings->EnableParticles;
                    mvBind.VFXPass = bs->VFXTranslucentPass;
                    mvBind.ViewProjectionZO = bs->ViewProjZO;
                    mvBind.UnjitteredViewProjectionZO = bs->UnjitteredViewProjZO;
                    mvBind.TemporalSelection = bs->TemporalSelection ? *bs->TemporalSelection : TemporalHistorySelection{};
                    mvBind.ForwardDescriptorPool = bs->ForwardOpaquePass ? &bs->ForwardOpaquePass->GetDescriptorPool() : nullptr;
                    mvBind.DefaultDescriptorSet = bs->ForwardOpaquePass ? bs->ForwardOpaquePass->GetDefaultDescriptorSet() : nullptr;
                    mvBind.DrawCallCount = bs->LastDrawCallCount;
                    mvBind.FrameState = fs;
                    mvBind.CurrDecalCorrespondenceHash = vis->DecalHashActiveThisFrame ? vis->DecalCorrespondenceTex : nullptr;
                    mvBind.PrevDecalCorrespondenceHash = (vis->DecalHashActiveThisFrame && vis->PrevDecalCorrespondenceTex) ? vis->PrevDecalCorrespondenceTex : nullptr;
                    mvBind.CurrDecalHashRes = vis->DecalHashActiveThisFrame ? vis->DecalCorrespondenceRes : UINT32_MAX;
                    mvBind.PrevDecalHashRes = (vis->DecalHashActiveThisFrame && vis->PrevDecalCorrespondenceTex) ? vis->DecalCorrespondenceRes : UINT32_MAX;
                    mvBind.EnableDecalCorrespondenceCheck = vis->DecalHashActiveThisFrame;
                    mvBind.SkipVisibilityBufferItems = vis->UseVisibilityBuffer && bs->VisBinding && bs->VisBinding->Enabled;
                    bs->GeometrySurfacePass->MotionVectorsStage().SetFrameInputs(mvBind);

                    Passes::GeometrySurfaceFrameBinding mvVisBind{};
                    mvVisBind.Mode = Passes::GeometrySurfaceMode::MotionVectorsVisComposite;
                    mvVisBind.Enabled = pp->UseVelocity && vis->UseVisibilityBuffer && bs->VisBinding && bs->VisBinding->Enabled;
                    mvVisBind.Velocity = pp->VelocityTarget;
                    mvVisBind.MotionPreviousDepth = pp->MotionDepth;
                    mvVisBind.DrawList = &fs->DrawList;
                    mvVisBind.Builder = bs->DrawListBuilder;
                    mvVisBind.VelocityTexture = pp->VelocityTex;
                    mvVisBind.MotionPreviousDepthTexture = pp->MotionPreviousDepth;
                    mvVisBind.Width = base->Width;
                    mvVisBind.Height = base->Height;
                    mvVisBind.ForwardDescriptorPool = bs->ForwardOpaquePass ? &bs->ForwardOpaquePass->GetDescriptorPool() : nullptr;
                    mvVisBind.DrawCallCount = bs->LastDrawCallCount;
                    mvVisBind.FrameState = fs;
                    mvVisBind.VisReceiverMotionValidity = vis->VisReceiverMotionRes;
                    mvVisBind.VisReceiverMotionValidityTex = vis->VisReceiverMotionTex;
                    bs->GeometrySurfacePass->MotionVectorsVisCompositeStage().SetFrameInputs(mvVisBind);
                }
                if (bs->SubsurfaceScatteringPass) {
                    bs->SubsurfaceScatteringPass->SetFrameInputs({
                        lt->UseSSS,
                        { lt->SSSOutSlot.Res, lt->SSSInSlot.Res, base->SceneDepth, lt->SSSDepthRes, base->SceneNormal,
                          lt->SSSDiffuseRes, lt->SSSControlRes, lt->SSSCrispRes, lt->SSSTempRes,
                          lt->SSSNeedsColorCopy, lt->SSSNeedsDepthCopy },
                        ctx.Settings, targets, bs->ProjZO, lt->SSSOutSlot.Native, bs->SceneDepthTexture, lt->SSSOutSlot.RTV,
                        base->SceneTargetFormat, base->Width, base->Height,
                        lt->SSSInSlot.Tex, lt->SSSDepthTex, bs->OpaqueSceneNormal,
                        lt->SSSNeedsColorCopy, lt->SSSNeedsDepthCopy, lt->SubsurfaceTempTex,
                        lt->SubsurfaceDiffuseTex, lt->SubsurfaceControlTex, lt->SubsurfaceCrispTex,
                        bs->SubsurfaceProfileAtlasSRV
                    });
                }
                if (bs->SSRPass) {
                    if (ctx.Settings->EnableSSR &&
                        ctx.Settings->SSRBackend == SSRBackendMode::RTReflection &&
                        !lt->UseRTReflections) {
                        ctx.View->Diagnostics().AddFallback("ssr_rt_unavailable:fallback_stochastic_hiz");
                    }
                    std::vector<RenderGraph::Resource> hizVec(
                        lt->HiZResources.begin(), lt->HiZResources.begin() + lt->HiZResourceCount);
                    std::vector<RenderGraph::Resource> ssrColVec(
                        lt->SSRColorResources.begin(), lt->SSRColorResources.begin() + lt->SSRColorResourceCount);
                    const RenderGraph::Resource hiZVisTex =
                        (lt->UseHiZVisual && lt->VisLevel < hizVec.size()) ? hizVec[lt->VisLevel] : base->Output;
                    const bool enableDepthCopyForHiZ = !lt->UseSSR && !lt->UseRTReflections && lt->SSRNeedsDepthCopy;
                    bs->SSRPass->SetFrameInputs({
                        lt->UseSSR, lt->UseHiZVisual, lt->VisLevel,
                        { lt->SSROutSlot.Res, lt->SSRInSlot.Res, base->SceneDepth, lt->SSRDepthRes, base->SceneNormal, lt->SSRStorage,
                          std::move(hizVec), std::move(ssrColVec), lt->ReflectionEnvironment, lt->ReflectionResponse,
                          lt->SSRNeedsColorCopy, lt->SSRNeedsDepthCopy, enableDepthCopyForHiZ },
                        { hiZVisTex, lt->SSROutSlot.Res },
                        &camera, ctx.Settings, targets, bs->ProjZO,
                        lt->SSROutSlot.Native, bs->SceneDepthTexture, lt->SSROutSlot.RTV, base->SceneTargetFormat,
                        base->Width, base->Height, dispatchPtr, bs->HiZPass,
                        lt->SSRInSlot.Tex, lt->SSRDepthTex, bs->OpaqueSceneNormal, lt->ScreenStorageTex,
                        bs->EnvCoordinator, std::nullopt,
                        lt->SSRNeedsColorCopy, lt->SSRNeedsDepthCopy, enableDepthCopyForHiZ, lt->SSRColorTargets,
                        base->ViewKey,
                        (bs->TemporalSelection && !bs->TemporalSelection->HistoryValid),
                        bs->UnjitteredViewProjZO,
                        lt->ReflectionEnvironmentTex,
                        lt->ReflectionResponseTex
                    });
                }
                if (bs->RayTracedReflectionPass) {
                    const bool resetHistory = ctx.View->GetInput().CameraCut ||
                        Any(ctx.View->GetResetReasons() &
                            (ViewResetReason::Initial | ViewResetReason::Resize |
                             ViewResetReason::ViewSwitch | ViewResetReason::CameraCut |
                             ViewResetReason::SceneRevision | ViewResetReason::TargetGeneration |
                             ViewResetReason::DeviceEpoch));
                    Passes::RayTracedReflectionBinding reflBind{};
                    reflBind.Enabled = lt->UseRTReflections;
                    reflBind.ViewKey = base->ViewKey;
                    reflBind.Width = base->Width;
                    reflBind.Height = base->Height;
                    reflBind.FrameIndex = ctx.View->GetFrameIndex();
                    reflBind.World = ctx.World;
                    reflBind.Camera = &camera;
                    reflBind.Settings = ctx.Settings;
                    reflBind.ASManager = bs->RayTracingASManagerPtr;
                    reflBind.EnvCoordinator = bs->EnvCoordinator;
                    reflBind.Atmosphere = atmo;
                    reflBind.Lighting = fs ? &fs->Lighting.Scene : nullptr;
                    reflBind.TargetOut = lt->SSROutSlot.Res;
                    reflBind.InputColor = lt->SSRInSlot.Res;
                    reflBind.SceneColor = base->BaseSceneColorRes;
                    reflBind.TargetDepth = lt->SSRDepthRes;
                    reflBind.SceneDepth = base->SceneDepth;
                    reflBind.SceneNormal = base->SceneNormal;
                    reflBind.Velocity = pp->UseVelocity ? pp->VelocityTarget : UINT32_MAX;
                    reflBind.ReflectionEnvironment = lt->ReflectionEnvironment;
                    reflBind.ReflectionResponse = lt->ReflectionResponse;
                    reflBind.SkyViewLUT = (atmo && atmo->UsePhysicalAtmosphere && atmo->SkyViewLUT &&
                                           atmo->SkyViewLUT->IsValid() && atmo->SkyViewRes != UINT32_MAX)
                        ? atmo->SkyViewRes : UINT32_MAX;
                    reflBind.TransmittanceLUT = (atmo && atmo->UsePhysicalAtmosphere && atmo->TransmittanceLUT &&
                                                 atmo->TransmittanceLUT->IsValid() && atmo->TransmittanceRes != UINT32_MAX)
                        ? atmo->TransmittanceRes : UINT32_MAX;
                    reflBind.NeedsColorCopy = lt->SSRNeedsColorCopy;
                    reflBind.NeedsDepthCopy = lt->SSRNeedsDepthCopy;
                    reflBind.HasVelocity = pp->UseVelocity && (pp->VelocityTex != nullptr) && pp->VelocityTex->IsValid();
                    reflBind.ResetHistory = resetHistory;
                    reflBind.TargetOutNative = lt->SSROutSlot.Native;
                    reflBind.TargetOutRTV = lt->SSROutSlot.RTV;
                    reflBind.InputColorNative = lt->SSRInSlot.Native;
                    reflBind.SceneDepthNative = bs->SceneDepthTexture;
                    reflBind.TargetFormat = base->SceneTargetFormat;
                    reflBind.InputColorTex = lt->SSRInSlot.Tex;
                    reflBind.TargetDepthTex = lt->SSRDepthTex;
                    reflBind.SceneNormalTex = bs->OpaqueSceneNormal;
                    reflBind.VelocityTex = pp->UseVelocity ? pp->VelocityTex : nullptr;
                    reflBind.ReflectionEnvironmentTex = lt->ReflectionEnvironmentTex;
                    reflBind.ReflectionResponseTex = lt->ReflectionResponseTex;
                    reflBind.InvViewProj = glm::inverse(bs->ViewProjZO);
                    reflBind.ProjectionZO = bs->ProjZO;
                    reflBind.CurrentUnjitteredViewProj = bs->UnjitteredViewProjZO;
                    reflBind.DispatchCount = dispatchPtr;
                    bs->RayTracedReflectionPass->SetFrameInputs(std::move(reflBind));
                }
                if (bs->PlanarReflectionPass && bs->CaptureCoordinator) {
                    const auto& planarResolve = bs->CaptureCoordinator->GetPlanarResolveState();
                    bs->PlanarReflectionPass->SetFrameInputs({
                        lt->UsePlanarResolve,
                        { lt->PlanarOutSlot.Res, lt->PlanarInSlot.Res, base->SceneDepth, lt->PlanarDepthRes, base->SceneNormal,
                          lt->ReflectionEnvironment, lt->ReflectionResponse, lt->PlanarColorResource,
                          lt->PlanarNeedsColorCopy, lt->PlanarNeedsDepthCopy },
                        &camera, ctx.Settings, planarResolve.Reflector, planarResolve.ReflectedViewProj, bs->ProjZO, targets,
                        lt->PlanarOutSlot.Native, bs->SceneDepthTexture, lt->PlanarOutSlot.RTV, base->SceneTargetFormat,
                        base->Width, base->Height, lt->PlanarNeedsColorCopy, lt->PlanarNeedsDepthCopy,
                        lt->PlanarInSlot.Tex, lt->PlanarDepthTex, bs->OpaqueSceneNormal, bs->LastDrawCallCount,
                        lt->ReflectionEnvironmentTex, lt->ReflectionResponseTex
                    });
                }
                if (bs->ReflectionCapturePass && bs->CaptureCoordinator) {
                    const auto& capSession = bs->CaptureCoordinator->GetCaptureSession();
                    bs->ReflectionCapturePass->SetFrameInputs({
                        base->CaptureActive,
                        { base->BaseSceneColorRes, base->CaptureOriented, base->CaptureCubemap, capSession.FlipHorizontal },
                        capSession.SourceFace, capSession.OrientedFace, capSession.CandidateCubemap.get(),
                        capSession.FaceIndex, capSession.Resolution, capSession.FlipHorizontal,
                        dispatchPtr
                    });
                }
            }
            void RegisterPhasePasses(RenderFrameSchedulePhase phase,
                                     RenderFeatureContext& ctx,
                                     RenderPassScheduler& scheduler) override {
                auto* bs = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardSceneBindings>() : nullptr;
                const auto* vis = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardVisibility>() : nullptr;
                const auto* lt = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardLighting>() : nullptr;
                const auto* pp = ctx.Blackboard ? ctx.Blackboard->Find<BlackboardPostProcess>() : nullptr;
                if (!bs || !vis || !lt || !pp) return;

                switch (phase) {
                    case RenderFrameSchedulePhase::PrePassAOAndGI:
                        if (!vis->UseDecals) {
                            if (vis->UseSurfaceNormalPrepass && bs->GeometrySurfacePass) {
                                AddPass(scheduler, *bs, bs->GeometrySurfacePass->SurfaceNormalStage());
                            }
                            if (bs->GTAOPass) {
                                AddPass(scheduler, *bs, *bs->GTAOPass);
                            }
                        }
                        if (bs->DDGIPass && (!bs->SceneFrame || bs->SceneFrame->CurrentGIFrame.EffectiveBackend != DDGIBackendMode::RTDDGI)) {
                            AddPass(scheduler, *bs, *bs->DDGIPass);
                        }
                        break;
                    case RenderFrameSchedulePhase::VirtualShadow:
                        if (bs->DDGIPass && bs->SceneFrame && bs->SceneFrame->CurrentGIFrame.EffectiveBackend == DDGIBackendMode::RTDDGI) {
                            AddPass(scheduler, *bs, *bs->DDGIPass);
                        }
                        break;
                    case RenderFrameSchedulePhase::CameraIndirectAndPreOpaque:
                        if (vis->UseDecals && bs->GTAOPass) {
                            AddPass(scheduler, *bs, *bs->GTAOPass);
                        }
                        break;
                    case RenderFrameSchedulePhase::LightingAndReflections:
                        if (bs->GeometrySurfacePass) {
                            AddPass(scheduler, *bs, bs->GeometrySurfacePass->MotionVectorsStage());
                            if (pp->UseVelocity && vis->UseVisibilityBuffer && bs->VisibilityBufferScenePass) {
                                AddPass(scheduler, *bs, bs->GeometrySurfacePass->MotionVectorsVisCompositeStage());
                            }
                        }
                        if (bs->SubsurfaceScatteringPass) {
                            AddPass(scheduler, *bs, *bs->SubsurfaceScatteringPass);
                        }
                        if (lt->UseRTReflections && bs->RayTracedReflectionPass) {
                            AddPass(scheduler, *bs, *bs->RayTracedReflectionPass);
                        } else if (bs->SSRPass) {
                            AddPass(scheduler, *bs, *bs->SSRPass);
                        }
                        if (bs->PlanarReflectionPass) {
                            AddPass(scheduler, *bs, *bs->PlanarReflectionPass);
                        }
                        break;
                    case RenderFrameSchedulePhase::PhysicsDebugAndCapture:
                        if (bs->ReflectionCapturePass) {
                            AddPass(scheduler, *bs, *bs->ReflectionCapturePass);
                        }
                        break;
                    default:
                        break;
                }
            }
        };

    } // namespace

    namespace Detail {
        std::unique_ptr<IRenderFeature> CreateVisibilityGeometryFeature() {
            return std::make_unique<VisibilityGeometryFeature>();
        }
        std::unique_ptr<IRenderFeature> CreateLightingReflectionsFeature() {
            return std::make_unique<LightingReflectionsFeature>();
        }
    } // namespace Detail

} // namespace Kite
