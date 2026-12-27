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

#include "RHISceneRendererPasses.hpp"
#include "Passes/PostProcessMaterialExecutor.hpp"
#include <Kite/Log.hpp>
#include <Kite/Profiler.hpp>

namespace Kite {
    using namespace RHI;

    bool RHISceneRenderer::ScheduleTransientLifetimes(FrameRecordState& s, RenderTransientGraph& tgraph) {
        KITE_PROFILE_SCOPE_CAT("RenderGraph::ScheduleTransientLifetimes", "Render");
        using TGraph = RenderTransientGraph;
        using TUsage = TGraph::Usage;
        using TAccess = TGraph::Access;
        using TLoad = TGraph::Load;

        const auto& tp = s.transient;
        const auto& base = s.base;
        const auto& vis = s.vis;
        const auto& lt = s.lighting;
        const auto& pp = s.post;
        constexpr TGraph::Resource kInvalidTRes = UINT32_MAX;

        TGraph::PassId lastPass = UINT32_MAX;
        auto addSeqPass = [&](std::string name, std::vector<TGraph::Use> uses) {
            if (uses.empty()) return;
            std::vector<TGraph::PassId> deps;
            if (lastPass != UINT32_MAX) deps.push_back(lastPass);
            lastPass = tgraph.AddPass({ std::move(name), std::move(uses), std::move(deps) });
        };

        const bool canPingPongPreTransp = base.UseToneMap ||
            (base.UseFXAA && base.NeedsTransientFXAA && !pp.UseBloom && !pp.UseTAA && !pp.UseAutoExposure);
        const bool forwardWritesOpaqueColor = base.NeedsTransientOpaqueColor &&
            (canPingPongPreTransp ? (base.PreTransparentSwaps % 2u == 1u) : (base.PreTransparentSwaps >= 1u));

        if (vis.WantVisBufferSW && tp.ResVisBuffer64 != kInvalidTRes) {
            addSeqPass("VisBufferSWRaster", {
                { tp.ResVisBuffer64, TUsage::Storage, TAccess::Write, TLoad::None }
            });
            addSeqPass("VisBufferDepthExport", {
                { tp.ResVisBuffer64,
                  vis.SWUsesBufferFallback ? TUsage::ShaderResource : TUsage::Storage,
                  vis.SWUsesBufferFallback ? TAccess::Read : TAccess::ReadWrite,
                  TLoad::None }
            });
        }

        if (vis.UseDecals && tp.ResStage1GeomNormal != kInvalidTRes && tp.ResStage1LayerMask != kInvalidTRes) {
            addSeqPass("Stage1Write", {
                { tp.ResStage1GeomNormal, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear },
                { tp.ResStage1LayerMask, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear }
            });
            if (lt.UseGTAO) {
                if (tp.ResOpaqueDepth != kInvalidTRes) {
                    addSeqPass("Stage1GTAODepthCopy", {
                        { tp.ResOpaqueDepth, TUsage::CopyDest, TAccess::Write, TLoad::None }
                    });
                }
                std::vector<TGraph::Use> gtaoReadUses{
                    { tp.ResStage1GeomNormal, TUsage::ShaderResource, TAccess::Read }
                };
                if (tp.ResOpaqueDepth != kInvalidTRes) {
                    gtaoReadUses.push_back({ tp.ResOpaqueDepth, TUsage::ShaderResource, TAccess::Read });
                }
                if (tp.ResGTAO != kInvalidTRes) {
                    gtaoReadUses.push_back({ tp.ResGTAO, TUsage::Storage, TAccess::Write, TLoad::None });
                }
                addSeqPass("Stage1GTAORead", std::move(gtaoReadUses));
                if (tp.ResGTAO != kInvalidTRes && tp.ResGTAOResolved != kInvalidTRes) {
                    std::vector<TGraph::Use> upsampleUses{
                        { tp.ResStage1GeomNormal, TUsage::ShaderResource, TAccess::Read },
                        { tp.ResGTAO, TUsage::ShaderResource, TAccess::Read },
                        { tp.ResGTAOResolved, TUsage::Storage, TAccess::Write, TLoad::None }
                    };
                    if (tp.ResOpaqueDepth != kInvalidTRes) {
                        upsampleUses.push_back({ tp.ResOpaqueDepth, TUsage::ShaderResource, TAccess::Read });
                    }
                    addSeqPass("Stage1GTAOUpsample", std::move(upsampleUses));
                }
            }
            if (tp.ResDBufferBaseColor != kInvalidTRes && tp.ResDBufferNormal != kInvalidTRes &&
                tp.ResDBufferRoughMetal != kInvalidTRes) {
                std::vector<TGraph::Use> s2Uses{
                    { tp.ResStage1GeomNormal, TUsage::ShaderResource, TAccess::Read },
                    { tp.ResStage1LayerMask, TUsage::ShaderResource, TAccess::Read },
                    { tp.ResDBufferBaseColor, TUsage::Storage, TAccess::Write, TLoad::None },
                    { tp.ResDBufferNormal, TUsage::Storage, TAccess::Write, TLoad::None },
                    { tp.ResDBufferRoughMetal, TUsage::Storage, TAccess::Write, TLoad::None }
                };
                if (vis.UseDecalEmissive && tp.ResDBufferEmissive != kInvalidTRes) {
                    s2Uses.push_back({ tp.ResDBufferEmissive, TUsage::Storage, TAccess::Write, TLoad::None });
                }
                if (lt.UseGTAO && tp.ResOpaqueDepth != kInvalidTRes) {
                    s2Uses.push_back({ tp.ResOpaqueDepth, TUsage::ShaderResource, TAccess::Read });
                }
                addSeqPass("Stage2DecalProject", std::move(s2Uses));
            }
        }
        if (vis.UseSurfaceNormalPrepass) {
            std::vector<TGraph::Use> preNormUses;
            if (tp.ResOpaqueDepth != kInvalidTRes) {
                preNormUses.push_back({ tp.ResOpaqueDepth, TUsage::DepthAttachment, TAccess::Write, TLoad::Clear });
            }
            if (tp.ResScreenNormal != kInvalidTRes) {
                preNormUses.push_back({ tp.ResScreenNormal, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
            }
            addSeqPass("PreOpaqueSurfaceNormal", std::move(preNormUses));
            if (tp.ResOpaqueDepth != kInvalidTRes) {
                addSeqPass("PreOpaqueDepthRead", { { tp.ResOpaqueDepth, TUsage::ShaderResource, TAccess::Read } });
            }
            if (lt.UseGTAO) {
                std::vector<TGraph::Use> gtaoCompUses;
                if (tp.ResScreenNormal != kInvalidTRes) gtaoCompUses.push_back({ tp.ResScreenNormal, TUsage::ShaderResource, TAccess::Read });
                if (tp.ResOpaqueDepth != kInvalidTRes) gtaoCompUses.push_back({ tp.ResOpaqueDepth, TUsage::ShaderResource, TAccess::Read });
                if (tp.ResGTAO != kInvalidTRes) gtaoCompUses.push_back({ tp.ResGTAO, TUsage::Storage, TAccess::Write, TLoad::None });
                addSeqPass("PreOpaqueGTAOCompute", std::move(gtaoCompUses));
                if (tp.ResGTAO != kInvalidTRes && tp.ResGTAOResolved != kInvalidTRes) {
                    std::vector<TGraph::Use> upsampleUses{
                        { tp.ResGTAO, TUsage::ShaderResource, TAccess::Read },
                        { tp.ResGTAOResolved, TUsage::Storage, TAccess::Write, TLoad::None }
                    };
                    if (tp.ResScreenNormal != kInvalidTRes) {
                        upsampleUses.push_back({ tp.ResScreenNormal, TUsage::ShaderResource, TAccess::Read });
                    }
                    if (tp.ResOpaqueDepth != kInvalidTRes) {
                        upsampleUses.push_back({ tp.ResOpaqueDepth, TUsage::ShaderResource, TAccess::Read });
                    }
                    addSeqPass("PreOpaqueGTAOUpsample", std::move(upsampleUses));
                }
            }
        }

        bool simFXAAWritten = false;
        {
            std::vector<TGraph::Use> opqUses;
            if ((vis.UseSurfaceNormalPrepass || (vis.UseDecals && lt.UseGTAO)) && tp.ResOpaqueDepth != kInvalidTRes) {
                opqUses.push_back({ tp.ResOpaqueDepth, TUsage::ShaderResource, TAccess::Read });
            }
            if (tp.ResGTAOResolved != kInvalidTRes) {
                opqUses.push_back({ tp.ResGTAOResolved, TUsage::ShaderResource, TAccess::Read });
            }
            if (vis.UseDecals && tp.ResStage1GeomNormal != kInvalidTRes && tp.ResStage1LayerMask != kInvalidTRes) {
                opqUses.push_back({ tp.ResStage1GeomNormal, TUsage::ShaderResource, TAccess::Read });
                opqUses.push_back({ tp.ResStage1LayerMask, TUsage::ShaderResource, TAccess::Read });
                if (tp.ResDBufferBaseColor != kInvalidTRes && tp.ResDBufferNormal != kInvalidTRes &&
                    tp.ResDBufferRoughMetal != kInvalidTRes) {
                    opqUses.push_back({ tp.ResDBufferBaseColor, TUsage::ShaderResource, TAccess::Read });
                    opqUses.push_back({ tp.ResDBufferNormal, TUsage::ShaderResource, TAccess::Read });
                    opqUses.push_back({ tp.ResDBufferRoughMetal, TUsage::ShaderResource, TAccess::Read });
                }
            }
            if (forwardWritesOpaqueColor && tp.ResOpaqueColor != kInvalidTRes) {
                opqUses.push_back({ tp.ResOpaqueColor, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
            } else if (!base.UseToneMap && tp.ResFXAA != kInvalidTRes) {
                opqUses.push_back({ tp.ResFXAA, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
                simFXAAWritten = true;
            }
            if (tp.ResReflectionEnvironment != kInvalidTRes && tp.ResReflectionResponse != kInvalidTRes) {
                opqUses.push_back({ tp.ResReflectionEnvironment, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
                opqUses.push_back({ tp.ResReflectionResponse, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
            }
            if (tp.ResSSSDiffuse != kInvalidTRes && tp.ResSSSControl != kInvalidTRes && tp.ResSSSCrisp != kInvalidTRes) {
                opqUses.push_back({ tp.ResSSSDiffuse, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
                opqUses.push_back({ tp.ResSSSControl, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
                opqUses.push_back({ tp.ResSSSCrisp, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
            }
            addSeqPass("Opaque", std::move(opqUses));
        }

        if (vis.WantVisBufferGBuffer && tp.ResVisGBuffers[0] != kInvalidTRes) {
            addSeqPass("VisBinClassify", {
                { tp.ResVisGBuffers[2], TUsage::Storage, TAccess::Write, TLoad::None }
            });
            std::vector<TGraph::Use> matUses = {
                { tp.ResVisGBuffers[0], TUsage::Storage, TAccess::Write, TLoad::None },
                { tp.ResVisGBuffers[1], TUsage::Storage, TAccess::Write, TLoad::None },
                { tp.ResVisGBuffers[2], TUsage::Storage, TAccess::ReadWrite, TLoad::None },
                { tp.ResVisGBuffers[3], TUsage::Storage, TAccess::Write, TLoad::None }
            };
            if (vis.UseDecals && tp.ResDBufferBaseColor != kInvalidTRes && tp.ResDBufferNormal != kInvalidTRes &&
                tp.ResDBufferRoughMetal != kInvalidTRes) {
                matUses.push_back({ tp.ResDBufferBaseColor, TUsage::ShaderResource, TAccess::Read });
                matUses.push_back({ tp.ResDBufferNormal, TUsage::ShaderResource, TAccess::Read });
                matUses.push_back({ tp.ResDBufferRoughMetal, TUsage::ShaderResource, TAccess::Read });
            }
            addSeqPass("VisMaterialEvaluate", std::move(matUses));
            addSeqPass("VisDeferredTileClassify", {
                { tp.ResVisGBuffers[2], TUsage::ShaderResource, TAccess::Read }
            });

            std::vector<TGraph::Use> lightUses;
            for (size_t gi = 0u; gi < 4u; ++gi) {
                lightUses.push_back({ tp.ResVisGBuffers[gi], TUsage::ShaderResource, TAccess::Read });
            }
            if (tp.ResGTAOResolved != kInvalidTRes) {
                lightUses.push_back({ tp.ResGTAOResolved, TUsage::ShaderResource, TAccess::Read });
            }
            if (lt.UseGTAO && tp.ResOpaqueDepth != kInvalidTRes) {
                lightUses.push_back({ tp.ResOpaqueDepth, TUsage::ShaderResource, TAccess::Read });
            }
            if (tp.ResReflectionEnvironment != kInvalidTRes && tp.ResReflectionResponse != kInvalidTRes) {
                lightUses.push_back({ tp.ResReflectionEnvironment, TUsage::Storage, TAccess::ReadWrite, TLoad::None });
                lightUses.push_back({ tp.ResReflectionResponse, TUsage::Storage, TAccess::ReadWrite, TLoad::None });
            }
            if (lt.UseSSS && tp.ResSSSDiffuse != kInvalidTRes && tp.ResSSSControl != kInvalidTRes && tp.ResSSSCrisp != kInvalidTRes) {
                lightUses.push_back({ tp.ResSSSDiffuse, TUsage::Storage, TAccess::ReadWrite, TLoad::None });
                lightUses.push_back({ tp.ResSSSControl, TUsage::Storage, TAccess::ReadWrite, TLoad::None });
                lightUses.push_back({ tp.ResSSSCrisp, TUsage::Storage, TAccess::ReadWrite, TLoad::None });
            }
            addSeqPass("VisDeferredLighting", std::move(lightUses));
        }
        if (vis.UsePostOpaqueSurfaceNormal && tp.ResScreenNormal != kInvalidTRes) {
            std::vector<TGraph::Use> normUses{
                { tp.ResScreenNormal, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear }
            };
            if (vis.UseDecals &&
                tp.ResDBufferBaseColor != kInvalidTRes && tp.ResDBufferNormal != kInvalidTRes &&
                tp.ResDBufferRoughMetal != kInvalidTRes) {
                normUses.push_back({ tp.ResDBufferBaseColor, TUsage::ShaderResource, TAccess::Read });
                normUses.push_back({ tp.ResDBufferNormal, TUsage::ShaderResource, TAccess::Read });
                normUses.push_back({ tp.ResDBufferRoughMetal, TUsage::ShaderResource, TAccess::Read });
            }
            addSeqPass("SurfaceNormalPostOpaque", std::move(normUses));
        }
        if (vis.UseDecals && vis.UseDecalEmissive && tp.ResDBufferEmissive != kInvalidTRes) {
            addSeqPass("DecalEmissiveComposite", {
                { tp.ResDBufferEmissive, TUsage::ShaderResource, TAccess::Read }
            });
        }

        bool depthPopulatedAfterOpaque = false;
        auto ensurePostOpaqueDepthReady = [&](const char* tag) {
            if (tp.ResOpaqueDepth == kInvalidTRes || !base.PostOpaqueNeedsOwnDepth || depthPopulatedAfterOpaque) return;
            depthPopulatedAfterOpaque = true;
            addSeqPass(std::string(tag) + "_DepthCopy", { { tp.ResOpaqueDepth, TUsage::CopyDest, TAccess::Write, TLoad::None } });
        };
        auto pushPostOpaqueDepthRead = [&](std::vector<TGraph::Use>& uses) {
            if (tp.ResOpaqueDepth != kInvalidTRes && base.PostOpaqueNeedsOwnDepth) {
                uses.push_back({ tp.ResOpaqueDepth, TUsage::ShaderResource, TAccess::Read });
            }
        };

        bool simInSlotB = forwardWritesOpaqueColor;
        bool simSSROpaqueInputWasB = false;

        if (lt.UseSSS) {
            ensurePostOpaqueDepthReady("SSS");
            bool readsOpaque = false;
            bool writesOpaque = false;
            if (tp.ResOpaqueColor != kInvalidTRes) {
                if (simInSlotB) {
                    readsOpaque = true;
                } else if (canPingPongPreTransp) {
                    writesOpaque = true;
                } else {
                    addSeqPass("SSS_ColorCopy", { { tp.ResOpaqueColor, TUsage::CopyDest, TAccess::Write, TLoad::None } });
                    readsOpaque = true;
                }
            }
            if (canPingPongPreTransp) simInSlotB = !simInSlotB;

            std::vector<TGraph::Use> blurHUses{ { tp.ResSSSTemp, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear } };
            if (readsOpaque) blurHUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
            if (tp.ResScreenNormal != kInvalidTRes) blurHUses.push_back({ tp.ResScreenNormal, TUsage::ShaderResource, TAccess::Read });
            if (tp.ResSSSDiffuse != kInvalidTRes) blurHUses.push_back({ tp.ResSSSDiffuse, TUsage::ShaderResource, TAccess::Read });
            if (tp.ResSSSControl != kInvalidTRes) blurHUses.push_back({ tp.ResSSSControl, TUsage::ShaderResource, TAccess::Read });
            if (tp.ResSSSCrisp != kInvalidTRes) blurHUses.push_back({ tp.ResSSSCrisp, TUsage::ShaderResource, TAccess::Read });
            pushPostOpaqueDepthRead(blurHUses);
            addSeqPass("SSSBlurH", std::move(blurHUses));

            std::vector<TGraph::Use> blurVUses{ { tp.ResSSSTemp, TUsage::ShaderResource, TAccess::Read } };
            if (tp.ResScreenNormal != kInvalidTRes) blurVUses.push_back({ tp.ResScreenNormal, TUsage::ShaderResource, TAccess::Read });
            if (tp.ResSSSDiffuse != kInvalidTRes) blurVUses.push_back({ tp.ResSSSDiffuse, TUsage::ShaderResource, TAccess::Read });
            if (tp.ResSSSControl != kInvalidTRes) blurVUses.push_back({ tp.ResSSSControl, TUsage::ShaderResource, TAccess::Read });
            if (tp.ResSSSCrisp != kInvalidTRes) blurVUses.push_back({ tp.ResSSSCrisp, TUsage::ShaderResource, TAccess::Read });
            if (writesOpaque) blurVUses.push_back({ tp.ResOpaqueColor, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
            else if (readsOpaque) blurVUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
            else if (!base.UseToneMap && !simFXAAWritten && tp.ResFXAA != kInvalidTRes) {
                blurVUses.push_back({ tp.ResFXAA, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
                simFXAAWritten = true;
            }
            pushPostOpaqueDepthRead(blurVUses);
            addSeqPass("SSSBlurV", std::move(blurVUses));
        }

        if (lt.UseSSR || lt.UseRTReflections || lt.UseHiZVisual) {
            ensurePostOpaqueDepthReady(lt.UseRTReflections ? "RTRefl" : "SSR");
            if (lt.UseSSR || lt.UseRTReflections) {
                bool readsOpaque = false;
                bool writesOpaque = false;
                if (tp.ResOpaqueColor != kInvalidTRes) {
                    if (simInSlotB) {
                        readsOpaque = true;
                        simSSROpaqueInputWasB = true;
                    } else if (canPingPongPreTransp) {
                        writesOpaque = true;
                        simSSROpaqueInputWasB = false;
                    } else {
                        addSeqPass(lt.UseRTReflections ? "RTRefl_ColorCopy" : "SSR_ColorCopy",
                                   { { tp.ResOpaqueColor, TUsage::CopyDest, TAccess::Write, TLoad::None } });
                        readsOpaque = true;
                        simSSROpaqueInputWasB = true;
                    }
                }
                if (canPingPongPreTransp) simInSlotB = !simInSlotB;

                if (lt.UseSSR) {
                    std::vector<TGraph::Use> ssrGenUses;
                    for (uint32_t level = 0; level < 4u; ++level) {
                        ssrGenUses.push_back({ tp.ResSSRColors[level], TUsage::Storage, TAccess::Write, TLoad::None });
                    }
                    if (readsOpaque) ssrGenUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
                    addSeqPass("SSRColorPyramid", std::move(ssrGenUses));

                    std::vector<TGraph::Use> ssrCompUses{ { tp.ResScreenStorage, TUsage::Storage, TAccess::Write, TLoad::None } };
                    if (readsOpaque) ssrCompUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
                    if (tp.ResScreenNormal != kInvalidTRes) ssrCompUses.push_back({ tp.ResScreenNormal, TUsage::ShaderResource, TAccess::Read });
                    if (tp.ResReflectionEnvironment != kInvalidTRes) ssrCompUses.push_back({ tp.ResReflectionEnvironment, TUsage::ShaderResource, TAccess::Read });
                    if (tp.ResReflectionResponse != kInvalidTRes) ssrCompUses.push_back({ tp.ResReflectionResponse, TUsage::ShaderResource, TAccess::Read });
                    pushPostOpaqueDepthRead(ssrCompUses);
                    addSeqPass("SSRCompute", std::move(ssrCompUses));
                } else {
                    std::vector<TGraph::Use> rtReflTraceUses;
                    if (tp.ResScreenNormal != kInvalidTRes) rtReflTraceUses.push_back({ tp.ResScreenNormal, TUsage::ShaderResource, TAccess::Read });
                    if (tp.ResReflectionEnvironment != kInvalidTRes) rtReflTraceUses.push_back({ tp.ResReflectionEnvironment, TUsage::ShaderResource, TAccess::Read });
                    if (tp.ResReflectionResponse != kInvalidTRes) rtReflTraceUses.push_back({ tp.ResReflectionResponse, TUsage::ShaderResource, TAccess::Read });
                    pushPostOpaqueDepthRead(rtReflTraceUses);
                    addSeqPass("RTReflTrace", std::move(rtReflTraceUses));
                }

                std::vector<TGraph::Use> ssrApplyUses;
                if (tp.ResReflectionEnvironment != kInvalidTRes) ssrApplyUses.push_back({ tp.ResReflectionEnvironment, TUsage::ShaderResource, TAccess::Read });
                if (tp.ResReflectionResponse != kInvalidTRes) ssrApplyUses.push_back({ tp.ResReflectionResponse, TUsage::ShaderResource, TAccess::Read });
                if (lt.UseSSR) {
                    ssrApplyUses.push_back({ tp.ResScreenStorage, TUsage::ShaderResource, TAccess::Read });
                    for (uint32_t level = 0; level < 4u; ++level) {
                        ssrApplyUses.push_back({ tp.ResSSRColors[level], TUsage::ShaderResource, TAccess::Read });
                    }
                }
                if (writesOpaque) ssrApplyUses.push_back({ tp.ResOpaqueColor, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
                else if (readsOpaque) ssrApplyUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
                else if (!base.UseToneMap && !simFXAAWritten && tp.ResFXAA != kInvalidTRes) {
                    ssrApplyUses.push_back({ tp.ResFXAA, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
                    simFXAAWritten = true;
                }
                pushPostOpaqueDepthRead(ssrApplyUses);
                addSeqPass(lt.UseSSR ? "SSRApply" : "RTReflApply", std::move(ssrApplyUses));
            } else {
                std::vector<TGraph::Use> hizUses;
                pushPostOpaqueDepthRead(hizUses);
                addSeqPass("HiZVis", std::move(hizUses));
            }
        }

        if (lt.UsePlanarResolve) {
            ensurePostOpaqueDepthReady("Planar");
            std::vector<TGraph::Use> planarUses;
            if (tp.ResOpaqueColor != kInvalidTRes) {
                if (lt.UseSSR || lt.UseRTReflections) {
                    if (simSSROpaqueInputWasB) planarUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
                } else {
                    addSeqPass("Planar_ColorCopy", { { tp.ResOpaqueColor, TUsage::CopyDest, TAccess::Write, TLoad::None } });
                    planarUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
                }
            }
            if (tp.ResScreenNormal != kInvalidTRes) planarUses.push_back({ tp.ResScreenNormal, TUsage::ShaderResource, TAccess::Read });
            if (tp.ResReflectionEnvironment != kInvalidTRes) planarUses.push_back({ tp.ResReflectionEnvironment, TUsage::ShaderResource, TAccess::Read });
            if (tp.ResReflectionResponse != kInvalidTRes) planarUses.push_back({ tp.ResReflectionResponse, TUsage::ShaderResource, TAccess::Read });
            pushPostOpaqueDepthRead(planarUses);
            addSeqPass("PlanarResolve", std::move(planarUses));
        }

        if (pp.UseFog) {
            ensurePostOpaqueDepthReady("Fog");
            bool readsOpaque = false;
            bool writesOpaque = false;
            if (tp.ResOpaqueColor != kInvalidTRes) {
                if (simInSlotB) {
                    readsOpaque = true;
                } else if (canPingPongPreTransp) {
                    writesOpaque = true;
                } else {
                    addSeqPass("Fog_ColorCopy", { { tp.ResOpaqueColor, TUsage::CopyDest, TAccess::Write, TLoad::None } });
                    readsOpaque = true;
                }
            }
            if (canPingPongPreTransp) simInSlotB = !simInSlotB;

            std::vector<TGraph::Use> fogUses;
            if (writesOpaque) fogUses.push_back({ tp.ResOpaqueColor, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
            else if (readsOpaque) fogUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
            pushPostOpaqueDepthRead(fogUses);
            addSeqPass("FogApply", std::move(fogUses));
        }

        const auto& water = s.water;
        if (water.UseWater) {
            ensurePostOpaqueDepthReady("Water");
            if (water.UseCaustics && tp.ResOpaqueDepth != kInvalidTRes) {
                addSeqPass("WaterCaustics", { { tp.ResOpaqueDepth, TUsage::ShaderResource, TAccess::Read } });
            }
            if (tp.ResOpaqueColor != kInvalidTRes) {
                addSeqPass("WaterBackdropCopy", { { tp.ResOpaqueColor, TUsage::CopyDest, TAccess::Write, TLoad::None } });
            }
            std::vector<TGraph::Use> waterUses;
            if (tp.ResOpaqueColor != kInvalidTRes) waterUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
            pushPostOpaqueDepthRead(waterUses);
            addSeqPass("WaterRender", std::move(waterUses));
        }

        if (base.CopyRefraction && base.TransparentNeedsRefraction) {
            ensurePostOpaqueDepthReady("Refraction");
            if (tp.ResOpaqueColor != kInvalidTRes) {
                addSeqPass("RefractionCopy", { { tp.ResOpaqueColor, TUsage::CopyDest, TAccess::Write, TLoad::None } });
            }
            std::vector<TGraph::Use> refrUses;
            if (tp.ResOpaqueColor != kInvalidTRes) refrUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
            pushPostOpaqueDepthRead(refrUses);
            addSeqPass("TransparentRefraction", std::move(refrUses));
        }

        if (base.CopyVFXDepth) {
            ensurePostOpaqueDepthReady("VFX");
            std::vector<TGraph::Use> vfxUses;
            if (base.CopyRefraction && s.inputs.world.VFX.AnyHeatDistortion() && tp.ResOpaqueColor != kInvalidTRes) {
                addSeqPass("VFXOpaqueColorCopy", { { tp.ResOpaqueColor, TUsage::CopyDest, TAccess::Write, TLoad::None } });
                vfxUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
            }
            pushPostOpaqueDepthRead(vfxUses);
            addSeqPass("VFXTranslucent", std::move(vfxUses));
        }

        if (pp.UseSeparateTranslucency && tp.ResSeparateTranslucency != kInvalidTRes) {
            addSeqPass("SeparateTranslucency", {
                { tp.ResSeparateTranslucency, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear }
            });
        }

        if (pp.UseCustomDepth && tp.ResCustomDepth != kInvalidTRes && tp.ResCustomStencil != kInvalidTRes) {
            addSeqPass("CustomDepth", {
                { tp.ResCustomDepth, TUsage::DepthAttachment, TAccess::Write, TLoad::Clear },
                { tp.ResCustomStencil, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear }
            });
        }

        if (water.UseWater && water.UseUnderwater && tp.ResOpaqueColor != kInvalidTRes) {
            addSeqPass("UnderwaterCopy", { { tp.ResOpaqueColor, TUsage::CopyDest, TAccess::Write, TLoad::None } });
            std::vector<TGraph::Use> uwUses{
                { tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read }
            };
            pushPostOpaqueDepthRead(uwUses);
            addSeqPass("UnderwaterPost", std::move(uwUses));
        }

        if (pp.UseAutoExposure && !base.UseToneMap && !base.UseFXAA && tp.ResOpaqueColor != kInvalidTRes) {
            addSeqPass("AutoExposureCopy", { { tp.ResOpaqueColor, TUsage::CopyDest, TAccess::Write, TLoad::None } });
            addSeqPass("AutoExposureHistogram", { { tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read } });
        }

        if (pp.UseBloom) {
            if (!base.UseToneMap && tp.ResOpaqueColor != kInvalidTRes) {
                addSeqPass("BloomCopy", { { tp.ResOpaqueColor, TUsage::CopyDest, TAccess::Write, TLoad::None } });
            }
            std::vector<TGraph::Use> bloomDownUses;
            for (uint32_t level = 0; level < 6u; ++level) {
                bloomDownUses.push_back({ tp.ResBloomLevels[level], TUsage::Storage, TAccess::Write, TLoad::None });
            }
            if (!base.UseToneMap && tp.ResOpaqueColor != kInvalidTRes) {
                bloomDownUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
            }
            addSeqPass("BloomDown", std::move(bloomDownUses));

            std::vector<TGraph::Use> bloomApplyUses;
            for (uint32_t level = 0; level < 6u; ++level) {
                bloomApplyUses.push_back({ tp.ResBloomLevels[level], TUsage::ShaderResource, TAccess::Read });
            }
            if (base.UseToneMap && tp.ResOpaqueColor != kInvalidTRes) {
                bloomApplyUses.push_back({ tp.ResOpaqueColor, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
            } else if (!base.UseToneMap && tp.ResOpaqueColor != kInvalidTRes) {
                bloomApplyUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
            }
            addSeqPass("BloomApply", std::move(bloomApplyUses));
        }

        if (pp.UseTAA) {
            ensurePostOpaqueDepthReady("Post");
            if (!base.UseToneMap && !base.UseFXAA && tp.ResOpaqueColor != kInvalidTRes) {
                addSeqPass("TAASourceCopy", { { tp.ResOpaqueColor, TUsage::CopyDest, TAccess::Write, TLoad::None } });
            }
            std::vector<TGraph::Use> taaUses;
            if ((!base.UseToneMap && !base.UseFXAA && tp.ResOpaqueColor != kInvalidTRes) ||
                (base.UseToneMap && pp.UseBloom && tp.ResOpaqueColor != kInvalidTRes)) {
                taaUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
            }
            pushPostOpaqueDepthRead(taaUses);
            addSeqPass("TAAResolve", std::move(taaUses));
        }

        if (pp.UseDOF) {
            ensurePostOpaqueDepthReady("Post");
            std::vector<TGraph::Use> dofUses;
            if (!pp.UseTAA && pp.UseBloom && tp.ResOpaqueColor != kInvalidTRes) {
                dofUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
            }
            pushPostOpaqueDepthRead(dofUses);
            if (tp.ResDOFColor != kInvalidTRes) {
                dofUses.push_back({ tp.ResDOFColor, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
            }
            addSeqPass("DepthOfField", std::move(dofUses));
            if (pp.UseSeparateTranslucency && tp.ResSeparateTranslucency != kInvalidTRes) {
                std::vector<TGraph::Use> sepCompUses{
                    { tp.ResSeparateTranslucency, TUsage::ShaderResource, TAccess::Read }
                };
                if (tp.ResDOFColor != kInvalidTRes) {
                    sepCompUses.push_back({ tp.ResDOFColor, TUsage::ColorAttachment, TAccess::ReadWrite, TLoad::Load });
                }
                addSeqPass("SeparateTranslucencyComposite", std::move(sepCompUses));
            }
        }

        if (pp.UseMotionBlur) {
            ensurePostOpaqueDepthReady("Post");
            std::vector<TGraph::Use> mbUses;
            if (pp.UseDOF && tp.ResDOFColor != kInvalidTRes) {
                mbUses.push_back({ tp.ResDOFColor, TUsage::ShaderResource, TAccess::Read });
            } else if (!pp.UseTAA && pp.UseBloom && tp.ResOpaqueColor != kInvalidTRes) {
                mbUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
            }
            pushPostOpaqueDepthRead(mbUses);
            if (tp.ResMotionBlurColor != kInvalidTRes) {
                mbUses.push_back({ tp.ResMotionBlurColor, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
            }
            addSeqPass("MotionBlur", std::move(mbUses));
        }

        if (base.UseToneMap) {
            std::vector<TGraph::Use> toneUses;
            if (pp.UseMotionBlur && tp.ResMotionBlurColor != kInvalidTRes) {
                toneUses.push_back({ tp.ResMotionBlurColor, TUsage::ShaderResource, TAccess::Read });
            } else if (pp.UseDOF && tp.ResDOFColor != kInvalidTRes) {
                toneUses.push_back({ tp.ResDOFColor, TUsage::ShaderResource, TAccess::Read });
            } else if (!pp.UseTAA && pp.UseBloom && tp.ResOpaqueColor != kInvalidTRes) {
                toneUses.push_back({ tp.ResOpaqueColor, TUsage::ShaderResource, TAccess::Read });
            }
            if (tp.ResFXAA != kInvalidTRes) {
                toneUses.push_back({ tp.ResFXAA, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear });
                simFXAAWritten = true;
            }
            addSeqPass("ToneMapping", std::move(toneUses));
        }

        if (base.UseFXAA && !pp.UseTAA && tp.ResFXAA != kInvalidTRes) {
            if (!simFXAAWritten) {
                addSeqPass("PreFXAA", { { tp.ResFXAA, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear } });
            }
            addSeqPass("FXAA", { { tp.ResFXAA, TUsage::ShaderResource, TAccess::Read } });
        }

        if (pp.UseCustomDepth && tp.ResCustomDepth != kInvalidTRes && tp.ResCustomStencil != kInvalidTRes) {
            addSeqPass("CustomDepthPostRead", {
                { tp.ResCustomDepth, TUsage::ShaderResource, TAccess::Read },
                { tp.ResCustomStencil, TUsage::ShaderResource, TAccess::Read }
            });
        }

        const auto* ppMatPlan = static_cast<const Passes::PostProcessMaterialPlan*>(pp.PostProcessMaterialPlanPtr);
        if (ppMatPlan && ppMatPlan->HasAny()) {
            if (ppMatPlan->GBufferLifetimeExtended && tp.ResVisGBuffers[0] != kInvalidTRes &&
                tp.ResVisGBuffers[1] != kInvalidTRes && tp.ResVisGBuffers[2] != kInvalidTRes) {
                addSeqPass("PostProcessMaterialGBufferRead", {
                    { tp.ResVisGBuffers[0], TUsage::ShaderResource, TAccess::Read },
                    { tp.ResVisGBuffers[1], TUsage::ShaderResource, TAccess::Read },
                    { tp.ResVisGBuffers[2], TUsage::ShaderResource, TAccess::Read }
                });
            }
            if (ppMatPlan->ScreenNormalLifetimeExtended && tp.ResScreenNormal != kInvalidTRes) {
                addSeqPass("PostProcessMaterialNormalRead", {
                    { tp.ResScreenNormal, TUsage::ShaderResource, TAccess::Read }
                });
            }
            if (pp.UsePostProcessPing && tp.ResPostProcessPing != kInvalidTRes) {
                addSeqPass("PostProcessInternalPingWrite", {
                    { tp.ResPostProcessPing, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear }
                });
                addSeqPass("PostProcessInternalPingRead", {
                    { tp.ResPostProcessPing, TUsage::ShaderResource, TAccess::Read }
                });
            }
            if (pp.UsePostProcessOutputPing0 && tp.ResPostProcessOutputPing0 != kInvalidTRes) {
                addSeqPass("PostProcessOutputPing0Write", {
                    { tp.ResPostProcessOutputPing0, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear }
                });
                addSeqPass("PostProcessOutputPing0Read", {
                    { tp.ResPostProcessOutputPing0, TUsage::ShaderResource, TAccess::Read }
                });
            }
            if (pp.UsePostProcessOutputPing1 && tp.ResPostProcessOutputPing1 != kInvalidTRes) {
                addSeqPass("PostProcessOutputPing1Write", {
                    { tp.ResPostProcessOutputPing1, TUsage::ColorAttachment, TAccess::Write, TLoad::Clear }
                });
                addSeqPass("PostProcessOutputPing1Read", {
                    { tp.ResPostProcessOutputPing1, TUsage::ShaderResource, TAccess::Read }
                });
            }
        }

        if (tp.AnyDeclared) {
            TGraph::Plan transientPlan;
            std::string transientCompileError;
            if (!tgraph.Compile(transientPlan, TGraph::Options{ true, m_Device->GetCapabilities().MemoryHeapTier }, &transientCompileError)) {
                KITE_CORE_ERROR("Transient frame graph compile failed: {0}", transientCompileError);
                return false;
            }
            uint64_t sig = 0x5511d200ull;
            auto mixFlag = [&](bool b, uint32_t bit) { if (b) sig |= (1ull << bit); };
            mixFlag(lt.UseGTAO, 0); mixFlag(lt.UseSSS, 1); mixFlag(lt.UseSSR, 2);
            mixFlag(lt.UsePlanarResolve, 3); mixFlag(pp.UseFog, 4); mixFlag(base.CopyRefraction, 5);
            mixFlag(pp.UseBloom, 6); mixFlag(pp.UseAutoExposure, 7); mixFlag(pp.UseTAA, 8);
            mixFlag(base.UseToneMap, 9); mixFlag(base.UseFXAA, 10); mixFlag(lt.UseHiZVisual, 11);
            mixFlag(base.PostOpaqueNeedsOwnDepth, 12); mixFlag(vis.UseDecals, 13); mixFlag(vis.UseSurfaceNormalPrepass, 14);
            mixFlag(vis.WantVisBufferGBuffer, 15); mixFlag(vis.WantVisBufferSW, 16); mixFlag(vis.SWUsesBufferFallback, 17);
            mixFlag(pp.UseDOF, 18); mixFlag(pp.UseMotionBlur, 19); mixFlag(lt.UseRTReflections, 20);
            mixFlag(water.UseWater, 21); mixFlag(base.TransparentNeedsRefraction, 22);
            mixFlag(base.NeedsTransientScreenNormal, 23); mixFlag(vis.UsePostOpaqueSurfaceNormal, 48);
            mixFlag(pp.UseSeparateTranslucency, 49);
            if (pp.UseCustomDepth) sig ^= 0x9e3779b97f4a7c15ull;
            if (ppMatPlan && ppMatPlan->HasAny()) {
                sig ^= 0x6a09e667f3bcc909ull;
                if (ppMatPlan->GBufferLifetimeExtended) sig ^= 0xbb67ae8584caa73bull;
                if (ppMatPlan->ScreenNormalLifetimeExtended) sig ^= 0x3c6ef372fe94f82bull;
                if (pp.UsePostProcessPing) sig ^= 0xa54ff53a5f1d36f1ull;
                if (pp.UsePostProcessOutputPing0) sig ^= 0x510e527fade682d1ull;
                if (pp.UsePostProcessOutputPing1) sig ^= 0x9b05688c2b3e6c1full;
            }
            sig ^= static_cast<uint64_t>(s.inputs.sceneTargetFormat) << 24;
            sig ^= static_cast<uint64_t>(m_CurrentColorFormat) << 32;
            sig ^= static_cast<uint64_t>(m_CurrentDepthFormat) << 40;
            sig ^= static_cast<uint64_t>(s.transient.NormalFormat) << 50;

            if (!m_TransientScope.Prepare(
                    m_TransientCache, s.viewTargets->GetDesc(), s.viewTargets->GetGeneration(),
                    transientPlan, RenderTransientFrame::AllocationMode::AliasingIfValidated, sig) ||
                !m_TransientScope.KeepAliveAll(Commands())) {
                KITE_CORE_ERROR("Transient frame graph preparation failed: {0}", m_TransientScope.GetError());
                return false;
            }
            s.activeTransientScope = &m_TransientScope;
            s.transientGuard.Scope = s.activeTransientScope;

            if (const auto* realizedPlan = m_TransientScope.GetPlan()) {
                for (const auto& ev : realizedPlan->AliasEvents) {
                    auto handleFor = [&](TGraph::Resource resId) -> RHIResourceHandle {
                        if (auto* tex = m_TransientScope.GetTexture(resId)) return tex->GetHandle();
                        if (auto* buf = m_TransientScope.GetBuffer(resId)) return buf->GetHandle();
                        return {};
                    };
                    const auto prevHandle = handleFor(ev.Previous);
                    const auto nextHandle = handleFor(ev.Next);
                    if (prevHandle && nextHandle && prevHandle != nextHandle) {
                        s.graph.RegisterExternalAlias(prevHandle, nextHandle);
                    }
                }
            }

            m_FeatureRegistry.BindAllTransients(s.featureCtx);

            if (s.base.OpaqueSceneColorTex) m_OpaqueSceneColor = s.base.OpaqueSceneColorTex;
            if (s.base.OpaqueSceneDepthTex) m_OpaqueSceneDepth = s.base.OpaqueSceneDepthTex;
            if (s.base.ScreenNormalTex) m_OpaqueSceneNormal = s.base.ScreenNormalTex;
            if (s.lighting.SubsurfaceTempTex) m_SubsurfaceTempTarget = s.lighting.SubsurfaceTempTex;
            if (s.lighting.ScreenStorageTex) m_ScreenStorageTarget = s.lighting.ScreenStorageTex;
            if (s.lighting.GTAOTex) m_GTAOTarget = s.lighting.GTAOTex;
            if (s.lighting.GTAOResolvedTex) m_GTAOResolvedTarget = s.lighting.GTAOResolvedTex;
            if (s.lighting.ReflectionEnvironmentTex) m_ReflectionEnvironmentTarget = s.lighting.ReflectionEnvironmentTex;
            if (s.lighting.ReflectionResponseTex) m_ReflectionResponseTarget = s.lighting.ReflectionResponseTex;
            if (s.lighting.SubsurfaceDiffuseTex) m_SubsurfaceDiffuseTarget = s.lighting.SubsurfaceDiffuseTex;
            if (s.lighting.SubsurfaceControlTex) m_SubsurfaceControlTarget = s.lighting.SubsurfaceControlTex;
            if (s.lighting.SubsurfaceCrispTex) m_SubsurfaceCrispTarget = s.lighting.SubsurfaceCrispTex;
            if (s.base.IntermediateFXAATex) m_IntermediateFXAATarget = s.base.IntermediateFXAATex;

            s.graph.SetPrePassAliasHook([this](std::string_view,
                                               const std::vector<nri::Texture*>& textures,
                                               const std::vector<RHIResourceLayout>& layouts,
                                               RHICommandBuffer& cmds) {
                return m_TransientScope.EmitAliasesForTextures(cmds, textures, layouts);
            });
            s.graph.SetPrePassBufferAliasHook([this](std::string_view,
                                                     const std::vector<nri::Buffer*>& buffers,
                                                     const std::vector<RHIAccess>& accesses,
                                                     RHICommandBuffer& cmds) {
                return m_TransientScope.EmitAliasesForBuffers(cmds, buffers, accesses);
            });
        }
        return true;
    }

}
