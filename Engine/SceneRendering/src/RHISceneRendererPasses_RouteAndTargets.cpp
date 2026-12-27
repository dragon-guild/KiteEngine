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
#include "Passes/CaptureCoordinator.hpp"
#include "Passes/DecalBufferPass.hpp"
#include "Passes/LightFunctionAtlasPass.hpp"
#include "Passes/ForwardOpaquePass.hpp"
#include "Passes/FroxelFogPass.hpp"
#include "Passes/PhysicalAtmospherePass.hpp"
#include "Passes/VolumetricCloudPass.hpp"
#include "Passes/WaterCausticsPass.hpp"
#include "Passes/WaterReflectionPass.hpp"
#include "Passes/WaterRenderPass.hpp"
#include "Passes/WaterSimulationPass.hpp"
#include "Passes/UnderwaterPass.hpp"
#include "Passes/TerrainDeformationPass.hpp"
#include "Passes/TerrainHeightfieldPass.hpp"
#include "Passes/TerrainShadowPass.hpp"
#include "Passes/GTAOPass.hpp"
#include <Kite/LightingComponents.hpp>
#include "Passes/GeometrySurfacePass.hpp"
#include "Passes/HiZGenerationPass.hpp"
#include "Passes/PlanarReflectionPass.hpp"
#include "Passes/CustomDepthPass.hpp"
#include "Passes/PostProcessMaterialExecutor.hpp"
#include "Passes/PostProcessPass.hpp"
#include "Passes/RayTracedReflectionPass.hpp"
#include "Passes/RayTracedShadowPass.hpp"
#include "Passes/SceneDrawListBuilder.hpp"
#include "Passes/ScreenSpaceReflectionPass.hpp"
#include "Passes/SubsurfaceScatteringPass.hpp"
#include "Passes/VisibilityBufferScenePass.hpp"
#include "Passes/VFXTranslucentPass.hpp"

#include <Kite/GeometryVisibilityPolicy.hpp>
#include <Kite/MaterialGraphRuntime.hpp>
#include <Kite/MemoryTelemetry.hpp>
#include <Kite/RayTracingASManager.hpp>
#include <Kite/RenderBackendPolicy.hpp>
#include <Kite/UnifiedGeometryArena.hpp>
#include <Kite/RHI/RHIBindless.hpp>

#include <algorithm>
#include <unordered_map>

namespace Kite {
    using namespace RHI;

    bool RHISceneRenderer::PrepareFrameRouteAndPolicies(FrameRecordState& s) {
        const auto& inputs = s.inputs;
        const auto& world = inputs.world;
        ViewContext& viewCtx = s.viewCtx;
        const auto& viewTargets = s.viewTargets;
        RenderGraph& graph = s.graph;
        const auto& view = viewCtx.GetInput();
        const auto& camera = view.Camera;
        const auto& settings = view.Settings;
        const uint32_t width = view.Width;
        const uint32_t height = view.Height;

        m_CustomProgramCache.SetActiveMaterialQuality(ResolveMaterialQualityTierName(settings));

        auto& base = s.base;
        auto& vis = s.vis;
        auto& lt = s.lighting;
        auto& pp = s.post;
        auto& sh = s.shadow;
        auto& atmo = s.atmosphere;

        base = {};
        vis = {};
        sh = {};
        lt = {};
        pp = {};
        atmo = {};

        base.Width = width;
        base.Height = height;
        base.SampleCount = inputs.activeSampleCount;
        base.SceneTargetFormat = inputs.sceneTargetFormat;
        base.DisplayColorFormat = m_CurrentColorFormat;
        base.DepthFormat = m_CurrentDepthFormat;
        base.UseMSAA = inputs.useMSAA;
        base.UseToneMap = inputs.useToneMap;
        base.UseFXAA = inputs.useFXAA;
        base.DeviceEpoch = m_Device->GetEpoch();

        base.PreserveColor = (inputs.clearMode != ViewClearMode::ClearColorAndDepth);
        base.PreserveDepth = (inputs.clearMode == ViewClearMode::DontClear) ||
            (inputs.clearMode == ViewClearMode::ClearDepthOnly && !inputs.viewportPixelRect.IsFullTarget(width, height));
        base.ClearDepthSubRect = (inputs.clearMode == ViewClearMode::ClearDepthOnly &&
            !inputs.viewportPixelRect.IsFullTarget(width, height));

        base.SceneColor = graph.Import("SceneColor", inputs.sceneTargetTexture, base.PreserveColor);
        base.SceneDepth = graph.Import("SceneDepth", inputs.sceneDepthTexture, base.PreserveDepth);
        base.Output = graph.Import("Output", inputs.colorTarget, base.PreserveColor);

        const auto& capSession = m_CaptureCoordinator->GetCaptureSession();
        const auto& planarSession = m_CaptureCoordinator->GetPlanarSession();
        base.CaptureActive = capSession.Active &&
            capSession.CandidateCubemap && capSession.CandidateCubemap->IsValid() &&
            capSession.SourceFace && capSession.SourceFace->IsValid();
        base.PlanarActive = planarSession.Active &&
            planarSession.TargetColor && planarSession.TargetColor->IsValid();
        base.IsSubCaptureView = base.CaptureActive || base.PlanarActive;
        base.ReverseWinding = planarSession.Active && planarSession.ReverseWinding;
        base.CaptureLinearHdr = base.IsSubCaptureView;
        base.AllowCaptureTransparent = (!base.CaptureActive || capSession.IncludeTransparent) &&
                                       (!base.PlanarActive || planarSession.IncludeTransparent);
        base.AllowCaptureParticlesAndOverlays =
            (!base.CaptureActive || capSession.IncludeParticles || capSession.IncludeEditorOverlays) &&
            (!base.PlanarActive || planarSession.IncludeParticles || planarSession.IncludeEditorOverlays);

        base.CaptureOriented = base.CaptureActive && capSession.FlipHorizontal &&
            capSession.OrientedFace && capSession.OrientedFace->IsValid()
            ? graph.Import("CaptureOriented", capSession.OrientedFace->GetNative()) : base.Output;
        base.CaptureCubemap = base.CaptureActive
            ? graph.Import("CaptureCubemap", capSession.CandidateCubemap->GetNative(), true) : base.Output;
        base.SceneNormal = base.Output;
        base.HDR = base.UseToneMap ? graph.Import("HDR", m_IntermediateHDRTarget->GetNative()) : base.Output;

        base.OpaqueSceneColorTex = m_OpaqueSceneColor;
        base.OpaqueSceneDepthTex = m_OpaqueSceneDepth;
        base.ScreenNormalTex = m_OpaqueSceneNormal;
        base.IntermediateFXAATex = m_IntermediateFXAATarget;
        lt.ScreenStorageTex = m_ScreenStorageTarget;
        lt.SubsurfaceTempTex = m_SubsurfaceTempTarget;
        lt.GTAOTex = m_GTAOTarget;
        lt.GTAOResolvedTex = m_GTAOResolvedTarget;
        lt.ReflectionEnvironmentTex = m_ReflectionEnvironmentTarget;
        lt.ReflectionResponseTex = m_ReflectionResponseTarget;
        lt.SubsurfaceDiffuseTex = m_SubsurfaceDiffuseTarget;
        lt.SubsurfaceControlTex = m_SubsurfaceControlTarget;
        lt.SubsurfaceCrispTex = m_SubsurfaceCrispTarget;

        m_LastStage1ReceiverNormal = nullptr;
        m_LastStage1ReceiverMask = nullptr;
        m_LastDecalDBufferBaseColor = nullptr;
        m_LastDecalDBufferNormal = nullptr;
        m_LastDecalDBufferRoughMetal = nullptr;
        m_LastDecalCorrespondence = nullptr;
        m_LastPrevDecalCorrespondence = nullptr;
        m_LastDecalDispatchWidth = 0u;
        m_LastDecalDispatchHeight = 0u;
        m_LastOpaqueSceneNormal = nullptr;

        const size_t transientViewIdx = static_cast<size_t>(view.Kind);
        if (!base.CaptureLinearHdr && viewTargets && transientViewIdx < m_TransientGenerationByView.size()) {
            const uint64_t curGen = viewTargets->GetGeneration();
            const uint64_t prevGen = m_TransientGenerationByView[transientViewIdx];
            if (prevGen != 0 && prevGen != curGen) {
                bool sharedElsewhere = false;
                for (size_t j = 0; j < m_TransientGenerationByView.size(); ++j) {
                    if (j != transientViewIdx && m_TransientGenerationByView[j] == prevGen) {
                        sharedElsewhere = true;
                        break;
                    }
                }
                if (!sharedElsewhere) m_TransientCache.RetireGeneration(prevGen);
            }
            m_TransientGenerationByView[transientViewIdx] = curGen;
        }
        base.UseTransientIntermediates = viewTargets->GetDesc().UseTransientIntermediates &&
            !base.CaptureActive && !base.PlanarActive && base.SampleCount == 1;

        if (inputs.sceneDepthTexture) {
            if (auto* vtInternalDepth = viewTargets->Get(RHIViewTarget::InternalDepth);
                vtInternalDepth && vtInternalDepth->IsValid() && vtInternalDepth->GetNative() == inputs.sceneDepthTexture) {
                base.SceneDepthWrapper = vtInternalDepth;
            } else if (auto* vtDepth = viewTargets->Get(RHIViewTarget::Depth);
                       vtDepth && vtDepth->IsValid() && vtDepth->GetNative() == inputs.sceneDepthTexture) {
                base.SceneDepthWrapper = vtDepth;
            } else if (m_ExternalDepthTarget && m_ExternalDepthTarget->IsValid() &&
                       m_ExternalDepthTarget->GetNative() == inputs.sceneDepthTexture) {
                base.SceneDepthWrapper = m_ExternalDepthTarget;
            }
        }
        base.SceneDepthHasSRV = base.SceneDepthWrapper && base.SceneDepthWrapper->GetSRV() != nullptr;
        const bool hasCommittedColor = m_OpaqueSceneColor && m_OpaqueSceneColor->IsValid();
        const bool hasCommittedDepth = m_OpaqueSceneDepth && m_OpaqueSceneDepth->IsValid();

        std::unordered_map<std::string, std::string> refractionGraphFingerprints;
        std::unordered_map<std::string, bool> refractionGraphDecision;
        auto materialRequiresRefraction = [&](const RenderMaterialData& mat) -> bool {
            if (mat.UseMaterialGraph) {
                if (m_ActiveViewOverrides && m_ActiveViewOverrides->MaterialGraphGenerationOverride) {
                    auto directGen = std::static_pointer_cast<const MaterialGraphReadyGeneration>(m_ActiveViewOverrides->MaterialGraphGenerationOverride);
                    if (directGen && directGen->DeviceEpoch == base.DeviceEpoch &&
                        ((directGen->Program.SurfaceType == "Transparent" &&
                          (directGen->Program.Graph.UsesRefraction || directGen->Program.Graph.UsesSceneDepth)) ||
                         directGen->Program.Graph.ShadingModel == "SingleLayerWater")) {
                        return true;
                    }
                }
                if (const auto it = refractionGraphDecision.find(mat.MaterialPath); it != refractionGraphDecision.end()) {
                    if (it->second) return true;
                } else {
                    const auto selected = m_CustomProgramCache.SelectMaterialGraph(mat.MaterialPath, *m_Device, refractionGraphFingerprints);
                    const bool needs = selected.Generation &&
                        ((selected.Generation->Program.SurfaceType == "Transparent" &&
                          (selected.Generation->Program.Graph.UsesRefraction || selected.Generation->Program.Graph.UsesSceneDepth)) ||
                         selected.Generation->Program.Graph.ShadingModel == "SingleLayerWater");
                    refractionGraphDecision.emplace(mat.MaterialPath, needs);
                    if (needs) return true;
                }
            }
            const auto& material = mat.RHIMaterialAsset;
            return material &&
                ((material->GetSurfaceType() == SurfaceType::Transparent && material->GetDesc().RefractionEnabled) ||
                 material->GetDesc().MaterialShadingModel == MaterialShadingModel::SingleLayerWater);
        };
        auto meshRequiresRefraction = [&](const RenderMeshInstance& mesh) -> bool {
            const auto* meshRec = world.FindMeshRecord(mesh);
            if (!meshRec || !meshRec->NativeView || !meshRec->NativeView->IsValid()) return false;
            if (materialRequiresRefraction(world.GetMaterialRecord(mesh))) return true;
            for (size_t sIdx = 0u; sIdx < mesh.SubmeshMaterialCount; ++sIdx) {
                if (materialRequiresRefraction(world.GetSubmeshMaterialRecord(mesh, sIdx))) return true;
            }
            return false;
        };
        base.TransparentNeedsRefraction =
            std::any_of(world.Meshes.begin(), world.Meshes.end(), meshRequiresRefraction) ||
            std::any_of(world.Skins.begin(), world.Skins.end(), [&](const auto& skin) {
                if (!skin.Visible || !skin.NativeView || !skin.NativeView->IsValid()) return false;
                return std::any_of(skin.SubmeshMaterials.begin(), skin.SubmeshMaterials.end(), materialRequiresRefraction);
            });
        auto materialRequiresAfterDOF = [](const RenderMaterialData& mat) -> bool {
            const auto& rhiMat = mat.RHIMaterialAsset;
            if (rhiMat) {
                const auto& desc = rhiMat->GetDesc();
                return IsTranslucentSurfaceType(desc.SurfaceType) && (desc.RenderAfterDOF || mat.RenderAfterDOF);
            }
            return false;
        };
        auto meshRequiresAfterDOF = [&](const RenderMeshInstance& mesh) -> bool {
            const auto* meshRec = world.FindMeshRecord(mesh);
            if (!meshRec || !meshRec->NativeView || !meshRec->NativeView->IsValid()) return false;
            if (materialRequiresAfterDOF(world.GetMaterialRecord(mesh))) return true;
            for (size_t sIdx = 0u; sIdx < mesh.SubmeshMaterialCount; ++sIdx) {
                if (materialRequiresAfterDOF(world.GetSubmeshMaterialRecord(mesh, sIdx))) return true;
            }
            return false;
        };
        pp.HasAfterDOFTranslucency =
            std::any_of(world.Meshes.begin(), world.Meshes.end(), meshRequiresAfterDOF) ||
            std::any_of(world.Skins.begin(), world.Skins.end(), [&](const auto& skin) {
                if (!skin.Visible || !skin.NativeView || !skin.NativeView->IsValid()) return false;
                return std::any_of(skin.SubmeshMaterials.begin(), skin.SubmeshMaterials.end(), materialRequiresAfterDOF);
            });
        const bool hasVisibleWaterBody = std::any_of(
            world.WaterBodies.begin(), world.WaterBodies.end(),
            [](const RenderWaterBody& wb) {
                return (wb.Flags & RenderWaterFlags::Visible) != 0u;
            });
        const bool hasHeatDistortionVFX = base.AllowCaptureParticlesAndOverlays && settings.EnableParticles &&
            m_VFXTranslucentPass && !world.VFX.IsEmpty() && world.VFX.AnyHeatDistortion();
        base.CopyRefraction = base.AllowCaptureTransparent && base.SampleCount == 1 &&
            inputs.sceneDepthDSV && inputs.sceneDepthTexture &&
            (base.UseTransientIntermediates || (hasCommittedColor && hasCommittedDepth)) &&
            (base.TransparentNeedsRefraction || hasVisibleWaterBody || hasHeatDistortionVFX);
        const bool hasSoftVFX = base.AllowCaptureParticlesAndOverlays && settings.EnableParticles &&
            m_VFXTranslucentPass && !world.VFX.IsEmpty() &&
            (world.VFX.AnySoftParticles() ||
             world.VFX.HasOffscreenTranslucent(true, VFXRenderResolution::Half) ||
             world.VFX.HasOffscreenTranslucent(true, VFXRenderResolution::Quarter) ||
             world.VFX.HasOffscreenTranslucent(false, VFXRenderResolution::Half) ||
             world.VFX.HasOffscreenTranslucent(false, VFXRenderResolution::Quarter));
        base.CopyVFXDepth = hasSoftVFX && base.SampleCount == 1 && inputs.sceneDepthDSV && inputs.sceneDepthTexture;

        s.activeDecalIndices.clear();
        s.decalTelemetry = {};
        if (settings.EnableDecals && settings.MaxDecalsPerView > 0u && !world.Decals.empty()) {
            const glm::mat4 decalFrustumVP = inputs.projZO * camera.GetViewMatrix();
            const glm::vec3 decalCamPos = camera.GetPosition();
            std::vector<DecalViewCandidateRank> decalCandidates;
            decalCandidates.reserve(world.Decals.size());
            for (uint32_t di = 0u; di < static_cast<uint32_t>(world.Decals.size()); ++di) {
                const auto& d = world.Decals[di];
                if (d.EditorOnly && ((base.CaptureActive && !capSession.IncludeEditorOverlays) ||
                                     (base.PlanarActive && !planarSession.IncludeEditorOverlays))) {
                    continue;
                }
                const glm::vec3 diff = d.BoundsCenter - decalCamPos;
                const float distSq = glm::dot(diff, diff);
                const float maxVisibleDist = d.FadeDistance + std::max(0.0f, d.FadeRange) + std::max(0.0f, d.BoundsRadius);
                if (d.FadeDistance > 0.0f && distSq > maxVisibleDist * maxVisibleDist) {
                    continue;
                }
                if (!FrustumIntersectsBounds(decalFrustumVP, d.WorldTransform, glm::vec3(-0.5f), glm::vec3(0.5f))) {
                    continue;
                }
                const uint32_t stableKey = d.StableUUID != 0
                    ? static_cast<uint32_t>((d.StableUUID ^ (d.StableUUID >> 32)) & 0xFFFFFFFFu)
                    : (d.EntityID != 0 ? d.EntityID : di);
                const int32_t rankOrder = ComputeEffectiveDecalSortOrder(d.Priority, d.SortOrder);
                decalCandidates.push_back({ di, rankOrder, distSq, stableKey });
            }
            if (!decalCandidates.empty()) {
                s.activeDecalIndices = SelectHighestPriorityViewDecals(
                    std::move(decalCandidates), settings.MaxDecalsPerView, &s.decalTelemetry);
                std::sort(s.activeDecalIndices.begin(), s.activeDecalIndices.end());
            }
        }

        const bool decalsRequestedForView = settings.EnableDecals && !s.activeDecalIndices.empty();
        vis.ExplicitVisRequested =
            (settings.GeometryRouteMode == GeometryVisibilityMode::VisibilityIndexed ||
             settings.GeometryRouteMode == GeometryVisibilityMode::VisibilityMeshShader);
        bool earlyHasAdmittedMeshlets = false;
        if (m_GeometryArena && m_GeometryArena->IsValid()) {
            for (const auto& meshInst : world.Meshes) {
                const auto* meshRec = world.FindMeshRecord(meshInst);
                if (meshRec &&
                    (m_GeometryArena->HasMeshletsForMeshView(meshRec->NativeView) ||
                     (meshRec->CBVHBlob && !meshRec->CBVHBlob->empty()))) {
                    earlyHasAdmittedMeshlets = true;
                    break;
                }
            }
        }
        vis.EarlyHasNaniteDeformOptIn = false;
        for (const auto& skin : world.Skins) {
            if (!skin.Visible || !skin.EnableNaniteDeformation || !skin.NativeView || !skin.NativeView->IsValid()) continue;
            vis.EarlyHasNaniteDeformOptIn = true;
            if (skin.NativeView->HasClusterMetadata()) {
                earlyHasAdmittedMeshlets = true;
            }
        }
        if (!earlyHasAdmittedMeshlets) {
            for (const auto& tc : world.TerrainClipmaps) {
                if ((tc.Flags & RenderTerrainClipmapFlagVisible) != 0u &&
                    tc.HeightmapAtlasTex && tc.HeightmapAtlasTex->IsValid()) {
                    earlyHasAdmittedMeshlets = true;
                    break;
                }
            }
        }
        bool hasLightProfilesOrCookies = false;
        if (world.DirectionalLight && (!world.DirectionalLight->CookieTexturePath.empty() ||
            world.DirectionalLight->CookieBindlessIndex != 0u ||
            !world.DirectionalLight->LightFunctionMaterialPath.empty())) {
            hasLightProfilesOrCookies = true;
        }
        if (!hasLightProfilesOrCookies) {
            for (const auto& ad : world.AdditionalDirectionalLights) {
                if (!ad.CookieTexturePath.empty() || ad.CookieBindlessIndex != 0u ||
                    !ad.LightFunctionMaterialPath.empty()) {
                    hasLightProfilesOrCookies = true; break;
                }
            }
        }
        if (!hasLightProfilesOrCookies) {
            for (const auto& pt : world.PointLights) {
                if (!pt.IESProfilePath.empty() || pt.IESBindlessIndex != 0u ||
                    !pt.CookieTexturePath.empty() || pt.CookieBindlessIndex != 0u ||
                    !pt.LightFunctionMaterialPath.empty()) {
                    hasLightProfilesOrCookies = true; break;
                }
            }
        }
        if (!hasLightProfilesOrCookies) {
            for (const auto& sp : world.SpotLights) {
                if (!sp.IESProfilePath.empty() || !sp.CookieTexturePath.empty() ||
                    sp.IESBindlessIndex != 0u || sp.CookieBindlessIndex != 0u ||
                    !sp.LightFunctionMaterialPath.empty()) {
                    hasLightProfilesOrCookies = true;
                    break;
                }
            }
        }
        if (!hasLightProfilesOrCookies) {
            for (const auto& rc : world.RectLights) {
                if (!rc.CookieTexturePath.empty() || rc.CookieBindlessIndex != 0u) { hasLightProfilesOrCookies = true; break; }
            }
        }
        if (m_Device && !m_SimulateBindlessTierZeroForTest &&
            (settings.EnableBindlessMaterials ||
             hasLightProfilesOrCookies ||
             decalsRequestedForView ||
             vis.ExplicitVisRequested ||
             (settings.GeometryRouteMode == GeometryVisibilityMode::Auto && earlyHasAdmittedMeshlets))) {
            auto& bindlessReg = RHI::RHIBindlessRegistry::Get();
            if (!bindlessReg.IsInitialized() ||
                bindlessReg.GetMaterialHeapBuffer().GetHandle().Epoch != base.DeviceEpoch) {
                bindlessReg.InitWithDesc({});
            }
        }
        vis.ActiveBindlessTier = m_SimulateBindlessTierZeroForTest
            ? 0u
            : (RHI::RHIBindlessRegistry::Get().IsInitialized()
                ? static_cast<uint32_t>(RHI::RHIBindlessRegistry::Get().GetTierBudget().Tier)
                : [&]() -> uint32_t {
                    const auto budget = RHI::RHIBindlessRegistry::EvaluateTierBudget(m_Device->GetCapabilities());
                    return budget.Supported ? static_cast<uint32_t>(budget.Tier) : 0u;
                }());
        s.backendPolicy = RenderBackendPolicy::FromDevice(m_Device->GetCapabilities());
        sh.HasIsolatedVSMState =
            (view.Kind == RenderViewKind::Main) ||
            ((view.Kind == RenderViewKind::SecondaryCamera || view.Kind == RenderViewKind::AssetPreview) &&
             m_ActiveViewOverrides && m_ActiveViewOverrides->ViewInstanceKey != 0u);
        ViewRoutePolicyInput earlyRouteInput{};
        earlyRouteInput.ViewKind = view.Kind;
        earlyRouteInput.EffectiveMSAASamples = base.SampleCount;
        earlyRouteInput.HasDepth = (inputs.sceneDepthTexture != nullptr);
        earlyRouteInput.IsSubCapture = base.CaptureActive || base.PlanarActive;
        earlyRouteInput.HasAdmittedMeshletProducts = vis.ExplicitVisRequested || earlyHasAdmittedMeshlets;
        earlyRouteInput.HasSkeletalMeshes = !world.Skins.empty();
        earlyRouteInput.HasNaniteDeformationOptInSkins = vis.EarlyHasNaniteDeformOptIn;
        earlyRouteInput.HasIsolatedVSMState = sh.HasIsolatedVSMState;
        earlyRouteInput.RequestClusteredLighting = settings.EnableClusteredLighting;
        earlyRouteInput.RequestBindlessMaterials = settings.EnableBindlessMaterials;
        earlyRouteInput.RequestRayTracing = inputs.requestRayTracing;
        earlyRouteInput.ActiveDecalCount = static_cast<uint32_t>(s.activeDecalIndices.size());
        earlyRouteInput.BindlessTier = vis.ActiveBindlessTier;
        s.earlyRoute = ResolveEffectiveViewRoute(s.backendPolicy, settings, earlyRouteInput);

        vis.UseDecals = decalsRequestedForView &&
            s.earlyRoute.DecalRoute == EffectiveDecalRoute::NativeDBuffer &&
            base.SampleCount == 1 && inputs.sceneDepthTexture != nullptr && inputs.sceneDepthDSV != nullptr &&
            base.SceneDepthHasSRV && m_DecalBufferPass && m_DecalBufferPass->IsInitialized() &&
            m_DecalBufferPass->SupportsComputeDecals();
        vis.UseDecalEmissive = false;
        if (vis.UseDecals) {
            (void)m_DecalBufferPass->PreResolveFrameDecals(
                world, s.activeDecalIndices, &m_MaterialTextures, vis.UseDecalEmissive);
        }
        if (m_LightFunctionAtlasPass && m_LightFunctionAtlasPass->IsInitialized()) {
            m_LightFunctionAtlasPass->PreResolveFrameLightFunctions(
                world, &m_MaterialTextures, &m_CustomProgramCache, world.SceneTime, &viewCtx.Diagnostics());
        }
        if (m_FroxelFogPass && m_FroxelFogPass->IsInitialized()) {
            m_FroxelFogPass->PreResolveLocalFogVolumes(
                world, &m_MaterialTextures, &m_CustomProgramCache, world.SceneTime, &viewCtx.Diagnostics());
        }

        vis.GeometrySurfaceReady = m_GeometrySurfacePass && m_GeometrySurfacePass->IsInitialized();
        const bool normalTargetAvailable = base.UseTransientIntermediates
            ? viewTargets->GetDesc().EnableNormal
            : (m_OpaqueSceneNormal && m_OpaqueSceneNormal->IsValid());
        const bool hasValidNormalTarget = normalTargetAvailable && vis.GeometrySurfaceReady;
        const bool reflectionTermsAvailable = base.UseTransientIntermediates
            ? viewTargets->GetDesc().EnableReflectionTerms
            : (viewTargets->Get(RHIViewTarget::ReflectionEnvironment) &&
               viewTargets->Get(RHIViewTarget::ReflectionResponse));

        lt.UseGTAO = (settings.EnableGTAO || settings.EnableContactShadows) &&
            base.SampleCount == 1 && inputs.sceneDepthTexture && inputs.sceneDepthDSV &&
            (vis.UseDecals || hasValidNormalTarget) &&
            (base.UseTransientIntermediates || (hasCommittedColor && hasCommittedDepth)) &&
            m_GTAOPass && m_GTAOPass->IsInitialized() &&
            (base.UseTransientIntermediates
                ? viewTargets->GetDesc().EnableGTAO
                : (viewTargets->GetGTAO() && viewTargets->GetGTAO()->IsValid() && viewTargets->GetGTAO()->GetUAV() != nullptr &&
                   viewTargets->GetGTAOResolved() && viewTargets->GetGTAOResolved()->IsValid() && viewTargets->GetGTAOResolved()->GetUAV() != nullptr));

        lt.HiZLevelCount = viewTargets->GetHiZLevelCount();
        lt.UseSSR = settings.EnableSSR && base.SampleCount == 1 && inputs.sceneDepthTexture && inputs.sceneDepthDSV &&
            m_SSRPass && m_SSRPass->IsInitialized() && m_HiZPass && m_HiZPass->IsInitialized() &&
            (base.UseTransientIntermediates
                ? (viewTargets->GetDesc().EnableScreenStorage && viewTargets->GetDesc().EnableReflectionTerms)
                : (hasCommittedColor && hasCommittedDepth &&
                   m_ScreenStorageTarget && m_ScreenStorageTarget->IsValid() && m_ScreenStorageTarget->GetUAV() != nullptr)) &&
            lt.HiZLevelCount >= RHIViewTargets::MinSSRHiZLevels &&
            reflectionTermsAvailable;
        if (lt.UseSSR && !base.UseTransientIntermediates) {
            for (uint32_t level = 0; level < SSRRaymarchContract::ColorPyramidLevels; ++level) {
                auto* ssrColor = viewTargets->GetSSRColor(level);
                if (!ssrColor || !ssrColor->IsValid()) {
                    lt.UseSSR = false;
                    break;
                }
            }
        }
        lt.UseHiZVisual = settings.HiZVisualizationLevel >= 0 && base.SampleCount == 1 &&
            inputs.sceneDepthTexture && inputs.sceneDepthDSV &&
            m_HiZPass && m_HiZPass->IsInitialized() &&
            m_HiZPass->IsVisualizeReady(base.SceneTargetFormat) &&
            (base.UseTransientIntermediates || hasCommittedDepth) && lt.HiZLevelCount > 0;
        lt.NeedHiZ = lt.UseSSR || lt.UseHiZVisual;
        lt.VisLevel = lt.UseHiZVisual
            ? std::clamp<uint32_t>(static_cast<uint32_t>(settings.HiZVisualizationLevel), 0u, lt.HiZLevelCount - 1u)
            : 0u;
        if (settings.HiZVisualizationLevel >= 0 && !lt.UseHiZVisual) {
            viewCtx.Diagnostics().AddFallback("hiz_visualization_unavailable: single-sample depth and Hi-Z targets required");
        } else if (lt.UseHiZVisual && static_cast<uint32_t>(settings.HiZVisualizationLevel) >= viewTargets->GetHiZUsefulLevelCount()) {
            viewCtx.Diagnostics().AddFallback("hiz_visualization_clamped_or_tail: requested level exceeds useful pyramid depth");
        }

        const auto& planarResolve = m_CaptureCoordinator->GetPlanarResolveState();
        lt.PlanarColorTex = (settings.EnablePlanarReflections && !base.CaptureActive && !base.PlanarActive && viewTargets)
            ? viewTargets->GetPlanarColor() : nullptr;
        lt.UsePlanarResolve = settings.EnablePlanarReflections && !base.CaptureActive && !base.PlanarActive &&
            !planarResolve.WaterOnlyCapture &&
            base.SampleCount == 1 && inputs.sceneDepthTexture && inputs.sceneDepthDSV &&
            m_PlanarReflectionPass && m_PlanarReflectionPass->IsInitialized() &&
            (base.UseTransientIntermediates || (hasCommittedColor && hasCommittedDepth)) &&
            normalTargetAvailable &&
            reflectionTermsAvailable &&
            lt.PlanarColorTex && lt.PlanarColorTex->IsValid() &&
            planarResolve.ValidForResolve &&
            planarResolve.PublishedColorHandle == lt.PlanarColorTex->GetHandle();
        if (settings.EnablePlanarReflections && !base.CaptureActive && !base.PlanarActive && base.SampleCount > 1) {
            viewCtx.Diagnostics().AddFallback("planar_reflection_unavailable: single-sample depth, normal, and reflection terms required");
        }

        // Physical Water routing (M48 Wave 1)
        {
            auto isWaterBodyPotentiallyVisible = [](const RenderWaterBody& wb,
                                                    const glm::mat4& viewProjZO,
                                                    const glm::vec3& relCamPos) -> bool {
                const float nearSurfaceMargin = (std::max)(2.0f, wb.SwellAmplitude * 2.0f + 1.0f);
                if (relCamPos.y <= wb.Position.y + nearSurfaceMargin) {
                    return true;
                }
                glm::vec3 bMin{};
                glm::vec3 bMax{};
                if (wb.Kind == RenderWaterBodyKind::Ocean ||
                    !std::isfinite(wb.BoundsMin.x) || !std::isfinite(wb.BoundsMax.x) ||
                    wb.BoundsMin.x > wb.BoundsMax.x ||
                    wb.BoundsMin.y > wb.BoundsMax.y ||
                    wb.BoundsMin.z > wb.BoundsMax.z) {
                    const float r = std::clamp(wb.ClipmapRadiusMeters, 64.0f, 32768.0f);
                    const float depth = (std::max)(wb.DepthMeters, 16.0f);
                    bMin = glm::vec3(relCamPos.x - r, wb.Position.y - depth, relCamPos.z - r);
                    bMax = glm::vec3(relCamPos.x + r, wb.Position.y + wb.SwellAmplitude + 2.0f, relCamPos.z + r);
                } else {
                    bMin = wb.BoundsMin - glm::vec3(2.0f, 2.0f, 2.0f);
                    bMax = wb.BoundsMax + glm::vec3(2.0f, wb.SwellAmplitude + 2.0f, 2.0f);
                }
                glm::vec4 clips[8]{};
                for (uint32_t i = 0u; i < 8u; ++i) {
                    clips[i] = viewProjZO * glm::vec4(
                        (i & 1u) ? bMax.x : bMin.x,
                        (i & 2u) ? bMax.y : bMin.y,
                        (i & 4u) ? bMax.z : bMin.z,
                        1.0f);
                    for (int c = 0; c < 4; ++c) {
                        if (!std::isfinite(clips[i][c])) return true;
                    }
                }
                for (int plane = 0; plane < 6; ++plane) {
                    bool allOutside = true;
                    for (const auto& p : clips) {
                        const float v = (plane == 0) ? (p.x + p.w) :
                                        (plane == 1) ? (p.w - p.x) :
                                        (plane == 2) ? (p.y + p.w) :
                                        (plane == 3) ? (p.w - p.y) :
                                        (plane == 4) ? p.z : (p.w - p.z);
                        if (v >= 0.0f) {
                            allOutside = false;
                            break;
                        }
                    }
                    if (allOutside) return false;
                }
                return true;
            };

            auto& water = s.water;
            water = {};
            const RenderWaterBody* primaryWater = nullptr;
            float bestWaterDistSq = std::numeric_limits<float>::max();
            const glm::vec3 relCamPos = world.HasViewOrigin
                ? camera.MakeRelativeToOrigin(world.ViewOriginD).GetPosition()
                : camera.GetPosition();
            const bool frustumSkipWater = !base.CaptureActive && !base.PlanarActive &&
                settings.WaterDebugView == WaterDebugViewMode::None;
            for (const auto& wb : world.WaterBodies) {
                if ((wb.Flags & RenderWaterFlags::Visible) == 0u) continue;
                if (frustumSkipWater && !isWaterBodyPotentiallyVisible(wb, inputs.viewProjZO, relCamPos)) {
                    continue;
                }
                const glm::vec3 d = wb.Position - relCamPos;
                const float dSq = glm::dot(d, d);
                if (!primaryWater || dSq < bestWaterDistSq) {
                    primaryWater = &wb;
                    bestWaterDistSq = dSq;
                }
            }
            water.UseWater = settings.EnableWater &&
                (primaryWater != nullptr) &&
                !base.PlanarActive &&
                m_WaterReflectionPass && m_WaterReflectionPass->IsInitialized() &&
                m_WaterRenderPass && m_WaterRenderPass->IsInitialized();
            if (water.UseWater && primaryWater) {
                switch (settings.WaterQuality) {
                    case WaterQualityTier::Low:
                        water.FFTResolution = 128u;
                        water.WakeGridResolution = 256u;
                        break;
                    case WaterQualityTier::Medium:
                        water.FFTResolution = 128u;
                        water.WakeGridResolution = 256u;
                        break;
                    case WaterQualityTier::Ultra:
                        water.FFTResolution = 512u;
                        water.WakeGridResolution = 1024u;
                        break;
                    case WaterQualityTier::High:
                    default:
                        water.FFTResolution = 256u;
                        water.WakeGridResolution = 512u;
                        break;
                }
                water.Width = width;
                water.Height = height;
                water.PrimaryWaterSurfaceY = primaryWater->Position.y;
                water.PrimaryWaterSwellAmp = primaryWater->SwellAmplitude;
                water.PrimaryWaterWetnessHeight = primaryWater->ShorelineWetnessHeight;
                water.PrimaryWaterTurbidity = primaryWater->Turbidity;
                water.PrimaryAbsorptionRGB = primaryWater->AbsorptionRGB;
                water.PrimaryScatterRGB = primaryWater->ScatterRGB;
                water.UseOceanClipmap = (primaryWater->Kind == RenderWaterBodyKind::Ocean);
                water.ActiveAsyncCompute = settings.EnableAsyncCompute && m_Device && m_Device->HasHardwareComputeQueue();
                water.UseFFT = !base.PlanarActive &&
                    (settings.WaterQuality != WaterQualityTier::Low) &&
                    (primaryWater->Flags & RenderWaterFlags::EnableFFT) != 0u &&
                    m_WaterSimulationPass && m_WaterSimulationPass->IsInitialized();
                water.UseWakeSim = !base.PlanarActive &&
                    m_WaterSimulationPass && m_WaterSimulationPass->IsInitialized();
                water.UseCaustics = !base.CaptureActive && !base.PlanarActive && base.SampleCount == 1 &&
                    (settings.WaterQuality >= WaterQualityTier::High) &&
                    (primaryWater->Flags & RenderWaterFlags::EnableCaustics) != 0u &&
                    primaryWater->CausticsIntensity > 0.001f &&
                    inputs.sceneDepthTexture && inputs.sceneDepthDSV &&
                    (base.UseTransientIntermediates || (hasCommittedColor && hasCommittedDepth)) &&
                    m_WaterCausticsPass && m_WaterCausticsPass->IsInitialized();
                const float maxUnderwaterY = primaryWater->Position.y +
                    (std::max)(0.45f, primaryWater->SwellAmplitude * 1.6f + 0.35f);
                water.CameraSubmerged = (primaryWater->Flags & RenderWaterFlags::AffectsCameraUnderwater) != 0u &&
                    (relCamPos.y < primaryWater->Position.y);
                const bool uwDebugMask = (settings.WaterDebugView == WaterDebugViewMode::UnderwaterMask);
                water.UseUnderwater = !base.CaptureActive && !base.PlanarActive && base.SampleCount == 1 &&
                    ((primaryWater->Flags & RenderWaterFlags::AffectsCameraUnderwater) != 0u && (relCamPos.y <= maxUnderwaterY) || uwDebugMask) &&
                    inputs.sceneDepthTexture && inputs.sceneDepthDSV &&
                    (base.UseTransientIntermediates || (hasCommittedColor && hasCommittedDepth)) &&
                    m_UnderwaterPass && m_UnderwaterPass->IsInitialized();
                water.UsePlanarReflection = !base.CaptureActive && !base.PlanarActive &&
                    (settings.WaterQuality >= WaterQualityTier::High) &&
                    settings.EnablePlanarReflections &&
                    (primaryWater->Flags & RenderWaterFlags::EnableReflections) != 0u &&
                    lt.PlanarColorTex && lt.PlanarColorTex->IsValid() &&
                    planarResolve.ValidForResolve &&
                    planarResolve.PublishedColorHandle == lt.PlanarColorTex->GetHandle();
                water.PlanarColorTex = water.UsePlanarReflection ? lt.PlanarColorTex : nullptr;
                water.PlanarReflectedViewProj = water.UsePlanarReflection ? planarResolve.ReflectedViewProj : glm::mat4(1.0f);
                water.UseWaterRTReflection = !base.CaptureActive && !base.PlanarActive &&
                    (settings.WaterQuality >= WaterQualityTier::High) &&
                    settings.EnableSSR && settings.SSRBackend == SSRBackendMode::RTReflection &&
                    settings.EnableRayTracing && settings.EnableRTReflections &&
                    s.earlyRoute.RayTracingMode == RayTracingIntegrationMode::ActiveM16RT &&
                    m_RayTracingASManager && m_RayTracingASManager->IsInitialized() &&
                    m_WaterReflectionPass->SupportsRayQuery();
                water.UseWaterSSR = !water.UseWaterRTReflection && !base.CaptureActive && !base.PlanarActive &&
                    base.SampleCount == 1 && (primaryWater->Flags & RenderWaterFlags::EnableReflections) != 0u;
                water.HasSkyViewLUT = s.atmosphere.UsePhysicalAtmosphere &&
                    s.atmosphere.SkyViewLUT && s.atmosphere.SkyViewLUT->IsValid() &&
                    s.atmosphere.TransmittanceLUT && s.atmosphere.TransmittanceLUT->IsValid();
            }
        }

        // GPU Heightfield Terrain Clipmap routing (M49-B1)
        {
            auto& terrain = s.terrain;
            terrain = {};
            uint32_t visClipmaps = 0u;
            uint32_t maxRings = 8u;
            float minBaseCell = 0.5f;
            bool anyShadowCaster = false;
            bool anyRTProxy = false;
            bool anyAsyncDeform = false;
            uint32_t deformRes = 1024u;
            float deformMeters = 128.0f;
            for (const auto& tc : world.TerrainClipmaps) {
                if ((tc.Flags & RenderTerrainClipmapFlagVisible) == 0u ||
                    !tc.HeightmapAtlasTex || !tc.HeightmapAtlasTex->IsValid()) {
                    continue;
                }
                if (visClipmaps == 0u) {
                    maxRings = tc.ClipmapRings;
                    minBaseCell = tc.BaseCellMeters;
                    deformRes = (tc.DeformResolution > 0u) ? tc.DeformResolution : 1024u;
                    deformMeters = (tc.DeformGridMeters > 0.0f) ? tc.DeformGridMeters : 128.0f;
                } else {
                    maxRings = (std::max)(maxRings, tc.ClipmapRings);
                    minBaseCell = (std::min)(minBaseCell, tc.BaseCellMeters);
                    deformRes = (std::max)(deformRes, tc.DeformResolution);
                    deformMeters = (std::max)(deformMeters, tc.DeformGridMeters);
                }
                if ((tc.Flags & RenderTerrainClipmapFlagCastsShadows) != 0u) {
                    anyShadowCaster = true;
                }
                if ((tc.Flags & RenderTerrainClipmapFlagEnableRTProxy) != 0u && tc.RTProxyRadiusMeters > 0.0f) {
                    anyRTProxy = true;
                }
                if ((tc.Flags & RenderTerrainClipmapFlagEnableAsyncDeform) != 0u) {
                    anyAsyncDeform = true;
                }
                ++visClipmaps;
            }
            if (!world.TerrainDeformStamps.empty() && visClipmaps > 0u) {
                anyAsyncDeform = true;
            }
            terrain.UseTerrainClipmap = (visClipmaps > 0u) &&
                !base.PlanarActive &&
                m_TerrainHeightfieldPass && m_TerrainHeightfieldPass->IsInitialized();
            if (terrain.UseTerrainClipmap) {
                switch (settings.TerrainQuality) {
                    case TerrainQualityTier::Low:
                        maxRings = (std::min)(maxRings, 5u);
                        deformRes = (std::min)(deformRes, 256u);
                        anyRTProxy = false;
                        break;
                    case TerrainQualityTier::Medium:
                        maxRings = (std::min)(maxRings, 6u);
                        deformRes = (std::min)(deformRes, 512u);
                        break;
                    case TerrainQualityTier::Ultra:
                        maxRings = std::clamp((std::max)(maxRings, 8u), 1u, 10u);
                        deformRes = std::clamp((std::max)(deformRes, 1024u), 256u, 2048u);
                        break;
                    case TerrainQualityTier::High:
                    default:
                        maxRings = (std::min)(maxRings, 8u);
                        deformRes = (std::min)(deformRes, 1024u);
                        break;
                }
                terrain.ClipmapCount = visClipmaps;
                terrain.ClipmapRings = maxRings;
                terrain.BaseCellMeters = minBaseCell;
                terrain.UseAsyncDeform = anyAsyncDeform &&
                    m_TerrainDeformationPass && m_TerrainDeformationPass->IsInitialized();
                terrain.ActiveAsyncCompute = terrain.UseAsyncDeform &&
                    settings.EnableAsyncCompute && m_Device && m_Device->HasHardwareComputeQueue();
                terrain.DeformResolution = deformRes;
                terrain.DeformGridMeters = deformMeters;
                terrain.DebugViewMode = static_cast<uint32_t>(settings.TerrainDebugView);
                {
                    const uint32_t stagingId = MemoryTelemetryRegistry::Get().RegisterCustomDomain(
                        "TerrainStagingRing", MemoryDomainKind::LogicalBreakdown);
                    const uint32_t frameId = MemoryTelemetryRegistry::Get().RegisterCustomDomain(
                        "TerrainStagingFrameUpload", MemoryDomainKind::LogicalBreakdown);
                    const auto stagingStats = MemoryTelemetryRegistry::Get().GetDomainStats(stagingId);
                    const auto frameStats = MemoryTelemetryRegistry::Get().GetDomainStats(frameId);
                    constexpr double kReferenceStagingWindowBytes = 4.0 * 1024.0 * 1024.0;
                    const uint64_t busyBytes = (std::max)(stagingStats.CurrentBytes, frameStats.CurrentBytes);
                    terrain.StagingRingUtilization = static_cast<float>(
                        std::clamp(static_cast<double>(busyBytes) / kReferenceStagingWindowBytes, 0.0, 1.0));
                }
                terrain.UpdateVSMShadows = anyShadowCaster &&
                    m_TerrainShadowPass && m_TerrainShadowPass->IsInitialized();
                terrain.EnableRTProxy = anyRTProxy &&
                    !base.CaptureActive && !base.PlanarActive &&
                    (s.earlyRoute.RayTracingMode == RayTracingIntegrationMode::ActiveM16RT) &&
                    m_TerrainShadowPass && m_TerrainShadowPass->IsInitialized();
            }
        }

        const bool wantsSSS = !base.CaptureActive && !base.PlanarActive &&
            Passes::SubsurfaceScatteringPass::SceneRequiresSubsurfacePass(world, settings, base.SampleCount);
        auto* sssCompositePipeline = wantsSSS && m_SubsurfaceScatteringPass && m_SubsurfaceScatteringPass->IsInitialized()
            ? m_SubsurfaceScatteringPass->GetOrCreateCompositePipeline(base.SceneTargetFormat) : nullptr;
        lt.UseSSS = wantsSSS && inputs.sceneDepthTexture && inputs.sceneDepthDSV &&
            sssCompositePipeline != nullptr &&
            m_ForwardOpaquePass && m_ForwardOpaquePass->HasValidSSSPixelShaders() &&
            normalTargetAvailable &&
            (base.UseTransientIntermediates
                ? viewTargets->GetDesc().EnableSubsurface
                : (hasCommittedColor && hasCommittedDepth &&
                   viewTargets->GetSubsurfaceDiffuse() && viewTargets->GetSubsurfaceDiffuse()->IsValid() &&
                   viewTargets->GetSubsurfaceControl() && viewTargets->GetSubsurfaceControl()->IsValid() &&
                   viewTargets->GetSubsurfaceCrisp() && viewTargets->GetSubsurfaceCrisp()->IsValid() &&
                   viewTargets->GetSubsurfaceTemp() && viewTargets->GetSubsurfaceTemp()->IsValid()));
        if (wantsSSS && !lt.UseSSS) {
            viewCtx.Diagnostics().AddFallback("sss_targets_unavailable: single-sample depth, normal, and subsurface targets required");
        }

        const bool wantRTReflections = settings.EnableSSR &&
            settings.SSRBackend == SSRBackendMode::RTReflection &&
            settings.EnableRayTracing && settings.EnableRTReflections &&
            inputs.requestRayTracing;
        lt.UseRTReflections = wantRTReflections &&
            !base.CaptureActive && !base.PlanarActive && base.SampleCount == 1 &&
            inputs.sceneDepthTexture && inputs.sceneDepthDSV &&
            s.earlyRoute.RayTracingMode == RayTracingIntegrationMode::ActiveM16RT &&
            m_RayTracingASManager && m_RayTracingASManager->IsInitialized() &&
            m_RayTracedReflectionPass && m_RayTracedReflectionPass->IsInitialized() &&
            hasValidNormalTarget &&
            (base.UseTransientIntermediates || (m_OpaqueSceneNormal->GetSRV() != nullptr && hasCommittedColor && hasCommittedDepth)) &&
            reflectionTermsAvailable;
        if (lt.UseRTReflections) {
            lt.UseSSR = false;
            lt.NeedHiZ = lt.UseHiZVisual;
        }
        const bool wantRTShadows = settings.EnableRayTracing && settings.EnableRTShadows && inputs.requestRayTracing;
        lt.UseRTShadows = wantRTShadows &&
            !base.CaptureActive && !base.PlanarActive && base.SampleCount == 1 &&
            s.earlyRoute.RayTracingMode == RayTracingIntegrationMode::ActiveM16RT &&
            inputs.sceneDepthTexture != nullptr && inputs.sceneDepthDSV != nullptr && base.SceneDepthHasSRV &&
            base.SceneDepthWrapper != nullptr && base.SceneDepthWrapper->IsValid() && base.SceneDepthWrapper->GetSRV() != nullptr &&
            m_RayTracingASManager && m_RayTracingASManager->IsInitialized() &&
            m_RayTracedShadowPass && m_RayTracedShadowPass->IsInitialized() &&
            (base.UseTransientIntermediates || (hasCommittedColor && hasCommittedDepth));
        vis.UseSurfaceNormalPrepass = !vis.UseDecals &&
            (lt.UseGTAO || (lt.UseRTShadows && !s.earlyRoute.VisibilityBufferActive)) &&
            hasValidNormalTarget;
        vis.UsePostOpaqueSurfaceNormal = (lt.UseSSR || lt.UseRTReflections || lt.UsePlanarResolve || lt.UseSSS) &&
            hasValidNormalTarget && (vis.UseDecals || !vis.UseSurfaceNormalPrepass);
        vis.UseSurfaceNormal = vis.UseSurfaceNormalPrepass || vis.UsePostOpaqueSurfaceNormal;
        bool useScreenReflectionMRT = lt.UseSSR || lt.UseRTReflections;
        m_DrawListBuilder->FilterCustomCapabilities(
            world, m_CustomProgramCache, *m_Device,
            useScreenReflectionMRT, lt.UsePlanarResolve, lt.UseSSS, vis.UseSurfaceNormal,
            hasValidNormalTarget, viewCtx, m_ActiveViewOverrides);
        if (!useScreenReflectionMRT) {
            lt.UseSSR = false;
            lt.UseRTReflections = false;
            lt.NeedHiZ = lt.UseHiZVisual;
        }
        if (vis.UseSurfaceNormalPrepass) {
            vis.UseSurfaceNormal = true;
        }
        base.NeedsTransientScreenNormal = base.UseTransientIntermediates && vis.UseSurfaceNormal;
        lt.UseReflectionMRTAtSetup = lt.UseSSR || lt.UseRTReflections || lt.UsePlanarResolve;
        vis.NormalPassName = vis.UseSurfaceNormalPrepass ? "SurfaceNormalPrepass" : "SurfaceNormal";

        pp.UseBloom = settings.EnableBloom && base.SampleCount == 1 &&
            m_PostProcessPass && m_PostProcessPass->IsBloomReady() &&
            (base.UseTransientIntermediates ? viewTargets->GetDesc().EnableBloom
                                            : (hasCommittedColor && m_OpaqueSceneColor->GetSRV()));
        if (pp.UseBloom && !base.UseTransientIntermediates) {
            for (uint32_t level = 0; level < 6u; ++level) {
                auto* bloom = viewTargets->GetBloom(level);
                if (!bloom || !bloom->IsValid() || !bloom->GetSRV() || !bloom->GetUAV() || !bloom->GetRTV()) {
                    pp.UseBloom = false;
                    break;
                }
            }
        }
        pp.UseAutoExposure = settings.EnableAutoExposure && base.SampleCount == 1 &&
            m_PostProcessPass && m_PostProcessPass->IsAutoExposureReady() &&
            (base.UseToneMap ? (m_IntermediateHDRTarget && m_IntermediateHDRTarget->IsValid())
                             : (base.UseTransientIntermediates || hasCommittedColor)) &&
            viewTargets->GetExposure() && viewTargets->GetExposure()->IsValid() &&
            viewTargets->GetExposure()->GetUAV() && viewTargets->GetExposure()->GetSRV();
        const ExposureHistoryFrame prevExposureHistory = viewCtx.GetExposureHistory();
        pp.ResetAutoExposure = pp.UseAutoExposure && (!prevExposureHistory.Valid || !prevExposureHistory.AutoExposureEnabled);

        atmo.UsePhysicalAtmosphere = settings.EnableSkybox && settings.EnablePhysicalAtmosphere &&
            world.Skybox.Authored && world.Skybox.Enabled &&
            (world.Skybox.Type == static_cast<int>(SkyboxType::PhysicalAtmosphere)) &&
            m_PhysicalAtmospherePass && m_PhysicalAtmospherePass->IsInitialized();
        if (atmo.UsePhysicalAtmosphere) {
            atmo.AerialPerspectiveMaxDistMeters = (std::max)(0.5f, world.Skybox.AerialPerspectiveDistanceKm) * 1000.0f;
            atmo.AerialPerspectiveStartDistMeters = (std::max)(0.0f, world.Skybox.AerialPerspectiveStartDistanceKm) * 1000.0f;
            atmo.AerialPerspectiveIntensity = (std::max)(0.0f, world.Skybox.AerialPerspectiveIntensity);
            atmo.CrepuscularRayIntensity = (atmo.AerialPerspectiveIntensity > 0.0f) ? 0.65f : 0.0f;
            atmo.UseDynamicSkyIBL = settings.EnableDynamicSkyIBL;
        }
        atmo.UseVolumetricClouds = settings.EnableSkybox && settings.EnableVolumetricClouds &&
            world.Skybox.Authored && world.Skybox.Enabled &&
            world.VolumetricClouds.Authored && world.VolumetricClouds.Enabled &&
            base.SampleCount == 1 && !base.CaptureActive && !base.PlanarActive &&
            inputs.sceneDepthTexture && inputs.sceneDepthDSV &&
            (base.UseTransientIntermediates || (hasCommittedColor && hasCommittedDepth)) &&
            m_VolumetricCloudPass && m_VolumetricCloudPass->IsInitialized();

        const LightProfileResolver lightProfileResolver{
            [](void* u, const std::string& p) { return static_cast<LightTextureCache*>(u)->ResolveIESFile(p); },
            [](void* u, const std::string& p) { return static_cast<LightTextureCache*>(u)->ResolveCookieFile(p); },
            &m_LightTextures,
            [](void* u, uint32_t kind, uint64_t key, const std::string&) -> uint32_t {
                return u ? static_cast<Passes::LightFunctionAtlasPass*>(u)->ResolveFrameCookie(kind, key) : 0u;
            },
            m_LightFunctionAtlasPass.get()
        };
        s.lightingFrame = m_LightingService.BuildFrame(
            world, settings, {}, &lightProfileResolver, camera.GetPosition().y);
        if (m_PhysicalAtmospherePass) {
            const bool allowIBLCycleAdvance =
                !base.IsSubCaptureView &&
                view.Kind != RenderViewKind::AssetPreview &&
                view.Kind != RenderViewKind::Thumbnail;
            m_PhysicalAtmospherePass->PrepareFramePlan(
                world, s.lightingFrame.Scene, settings,
                atmo.UsePhysicalAtmosphere, allowIBLCycleAdvance, base.DeviceEpoch);
        }
        const bool hasLocalFogVolumes = m_FroxelFogPass && m_FroxelFogPass->HasActiveLocalFogVolumes();
        const bool wantsLocalOrAerialOnlyFogPass = !settings.EnableVolumetricFog &&
            (hasLocalFogVolumes || (atmo.UsePhysicalAtmosphere && atmo.AerialPerspectiveIntensity > 0.0f));
        if (settings.EnableVolumetricFog) {
            s.froxelMedia = FroxelFogContract::ResolveMediaState(world, settings, s.lightingFrame);
        } else if (wantsLocalOrAerialOnlyFogPass) {
            SceneRenderSettings aerialFogSettings = settings;
            aerialFogSettings.EnableVolumetricFog = true;
            s.froxelMedia = FroxelFogContract::ResolveMediaState(world, aerialFogSettings, s.lightingFrame);
            s.froxelMedia.EffectiveBaseDensity = 0.0f;
        } else {
            s.froxelMedia = FroxelFogContract::FroxelMediaState{};
        }
        pp.FroxelScatteringTex = viewTargets ? viewTargets->GetFroxelScattering() : nullptr;
        pp.FroxelIntegratedTex = viewTargets ? viewTargets->GetFroxelIntegrated() : nullptr;
        const bool froxelTargetsReady = pp.FroxelScatteringTex && pp.FroxelScatteringTex->IsValid() &&
            pp.FroxelScatteringTex->GetUAV() != nullptr && pp.FroxelScatteringTex->GetSRV() != nullptr &&
            pp.FroxelIntegratedTex && pp.FroxelIntegratedTex->IsValid() &&
            pp.FroxelIntegratedTex->GetUAV() != nullptr && pp.FroxelIntegratedTex->GetSRV() != nullptr;
        const bool fogPipelinesReady = m_FroxelFogPass && m_FroxelFogPass->IsInitialized() &&
            m_ForwardOpaquePass->GetLightBuffer().IsValid() && m_ForwardOpaquePass->GetLightBuffer().GetCBV() != nullptr;
        pp.InjectFogShadows = m_FroxelFogPass && m_FroxelFogPass->SupportsShadowInjection();
        const bool wantsFogOrAerial = settings.EnableVolumetricFog || wantsLocalOrAerialOnlyFogPass;
        pp.UseFog = wantsFogOrAerial && s.froxelMedia.Valid && base.SampleCount == 1 &&
            inputs.sceneDepthTexture && inputs.sceneDepthDSV &&
            (base.UseTransientIntermediates || (hasCommittedColor && hasCommittedDepth)) &&
            froxelTargetsReady && fogPipelinesReady && m_FroxelFogPass->EnsureDescriptorSets();

        pp.History0 = viewTargets ? viewTargets->Get(RHIViewTarget::History0) : nullptr;
        pp.History1 = viewTargets ? viewTargets->Get(RHIViewTarget::History1) : nullptr;
        pp.HistoryDepth = viewTargets ? viewTargets->Get(RHIViewTarget::TAAHistoryDepth) : nullptr;
        pp.UseTAA = settings.EnableTAA && base.SampleCount == 1 && inputs.sceneDepthTexture && inputs.sceneDepthDSV &&
            (base.UseTransientIntermediates || (hasCommittedColor && hasCommittedDepth)) &&
            m_PostProcessPass && m_PostProcessPass->IsTAAReady() &&
            pp.History0 && pp.History0->IsValid() && pp.History1 && pp.History1->IsValid() &&
            pp.HistoryDepth && pp.HistoryDepth->IsValid() && pp.HistoryDepth->GetSRV();
        pp.UseDOF = settings.EnableDepthOfField && base.UseToneMap &&
            base.SampleCount == 1 && !base.CaptureActive && !base.PlanarActive &&
            inputs.sceneDepthTexture && inputs.sceneDepthDSV &&
            (base.UseTransientIntermediates || (hasCommittedColor && hasCommittedDepth)) &&
            m_PostProcessPass && m_PostProcessPass->IsDOFReady() &&
            m_IntermediateHDRTarget && m_IntermediateHDRTarget->IsValid();
        pp.UseSeparateTranslucency = pp.UseDOF && pp.HasAfterDOFTranslucency &&
            base.AllowCaptureTransparent && m_PostProcessPass &&
            m_PostProcessPass->IsSeparateTranslucencyReady();
        uint32_t taggedCustomDepth = 0u;
        for (const auto& inst : world.Meshes) {
            if (inst.RenderCustomDepth) {
                ++taggedCustomDepth;
            }
        }
        for (const auto& skin : world.Skins) {
            if (skin.Visible && skin.RenderCustomDepth) {
                ++taggedCustomDepth;
            }
        }
        pp.CustomDepthTaggedCount = taggedCustomDepth;
        pp.UseCustomDepth = (taggedCustomDepth > 0u) &&
            !base.CaptureActive && !base.PlanarActive &&
            m_CustomDepthPass && m_CustomDepthPass->IsInitialized();
        pp.UseMotionBlur = settings.EnableMotionBlur && base.UseToneMap &&
            base.SampleCount == 1 && !base.CaptureActive && !base.PlanarActive &&
            inputs.sceneDepthTexture && inputs.sceneDepthDSV &&
            (base.UseTransientIntermediates || (hasCommittedColor && hasCommittedDepth)) &&
            m_PostProcessPass && m_PostProcessPass->IsMotionBlurReady() &&
            m_IntermediateHDRTarget && m_IntermediateHDRTarget->IsValid();

        const bool anyPostOpaqueDepthConsumer = lt.UseSSS || lt.NeedHiZ || lt.UseRTReflections || lt.UsePlanarResolve ||
            atmo.UseVolumetricClouds || pp.UseFog || base.CopyRefraction || base.CopyVFXDepth ||
            pp.UseTAA || pp.UseDOF || pp.UseMotionBlur;
        base.PostOpaqueNeedsOwnDepth = anyPostOpaqueDepthConsumer &&
            (!base.SceneDepthHasSRV || base.CopyRefraction || base.CopyVFXDepth);
        base.NeedsTransientOpaqueDepth = base.UseTransientIntermediates &&
            (vis.UseSurfaceNormalPrepass || (vis.UseDecals && lt.UseGTAO) || base.PostOpaqueNeedsOwnDepth);
        base.PreTransparentSwaps = (lt.UseSSS ? 1u : 0u) + ((lt.UseSSR || lt.UseRTReflections) ? 1u : 0u) + (pp.UseFog ? 1u : 0u);
        base.NeedsTransientOpaqueColor = base.UseTransientIntermediates &&
            (base.PreTransparentSwaps > 0u || lt.UsePlanarResolve || base.CopyRefraction || pp.UseBloom ||
             (!base.UseToneMap && (pp.UseAutoExposure || pp.UseTAA)));
        base.NeedsTransientFXAA = base.UseTransientIntermediates && base.UseFXAA;

        if (!base.UseTransientIntermediates) {
            if (!base.CaptureLinearHdr) {
                m_SubsurfaceTempTarget = viewTargets->GetSubsurfaceTemp();
                lt.SubsurfaceTempTex = m_SubsurfaceTempTarget;
            }
            for (uint32_t level = 0; level < 4u; ++level) lt.SSRColorTargets[level] = viewTargets->GetSSRColor(level);
            for (uint32_t level = 0; level < 6u; ++level) pp.BloomTargets[level] = viewTargets->GetBloom(level);
        }

        base.ViewKey = (!base.CaptureLinearHdr && m_ActiveViewOverrides && m_ActiveViewOverrides->ViewInstanceKey != 0u)
            ? ((static_cast<uint64_t>(view.Kind) << 56u) ^ m_ActiveViewOverrides->ViewInstanceKey)
            : static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&viewCtx));
        if (!base.IsSubCaptureView) {
            m_LastViewKey = base.ViewKey;
        }
        const DecalViewHistoryKey decalViewKey{ base.ViewKey, width, height };
        ViewDecalCorrespondenceHistory* decalHist = nullptr;
        if (!base.IsSubCaptureView) {
            if (auto it = m_DecalViewHistories.find(decalViewKey); it != m_DecalViewHistories.end()) {
                decalHist = &it->second;
                const bool sizeOrEpochMismatch =
                    decalHist->Width != width || decalHist->Height != height || decalHist->DeviceEpoch != base.DeviceEpoch ||
                    !decalHist->Hashes[0].IsValid() || !decalHist->Hashes[1].IsValid();
                const bool hardViewReset = view.CameraCut ||
                    Any(viewCtx.GetResetReasons() & (ViewResetReason::Initial | ViewResetReason::Resize |
                                                     ViewResetReason::ViewSwitch | ViewResetReason::CameraCut |
                                                     ViewResetReason::SceneRevision | ViewResetReason::TargetGeneration |
                                                     ViewResetReason::DeviceEpoch));
                if (sizeOrEpochMismatch || hardViewReset) {
                    if (sizeOrEpochMismatch) {
                        decalHist->Hashes[0].Shutdown();
                        decalHist->Hashes[1].Shutdown();
                    }
                    decalHist->HasPrevValid = false;
                    decalHist->PrevHadActiveDecals = false;
                    decalHist->CurrSlot = 0u;
                }
            }
        }
        s.decalHist = decalHist;
        vis.NeedDecalZeroClear = !base.IsSubCaptureView && !vis.UseDecals && (decalHist != nullptr) &&
            decalHist->PrevHadActiveDecals && (base.SampleCount == 1) &&
            m_DecalBufferPass && m_DecalBufferPass->IsInitialized();
        vis.DecalHashActiveThisFrame = vis.UseDecals || vis.NeedDecalZeroClear;

        if (vis.DecalHashActiveThisFrame) {
            auto ensureHashTex = [&](RHITexture& tex, const char* name) -> bool {
                tex.Shutdown();
                auto desc = RHITextureDesc::StorageTexture2D(width, height, kDecalCorrespondenceHashFormat, name);
                desc.Usage = RHITextureUsage::ShaderResource | RHITextureUsage::Storage |
                             RHITextureUsage::CopySource | RHITextureUsage::CopyDest;
                return tex.Init(desc);
            };
            if (base.IsSubCaptureView) {
                if (!m_SubCaptureDecalHash.IsValid() ||
                    m_SubCaptureDecalHash.GetWidth() != width ||
                    m_SubCaptureDecalHash.GetHeight() != height ||
                    m_SubCaptureDecalHash.GetHandle().Epoch != base.DeviceEpoch) {
                    if (!ensureHashTex(m_SubCaptureDecalHash, "SubCaptureDecalCorrHash")) {
                        return false;
                    }
                }
                vis.DecalCorrespondenceTex = &m_SubCaptureDecalHash;
                vis.PrevDecalCorrespondenceTex = nullptr;
            } else {
                if (!decalHist) {
                    decalHist = &m_DecalViewHistories[decalViewKey];
                    s.decalHist = decalHist;
                }
                if (!decalHist->Hashes[0].IsValid() || !decalHist->Hashes[1].IsValid() ||
                    decalHist->Width != width || decalHist->Height != height || decalHist->DeviceEpoch != base.DeviceEpoch) {
                    if (!ensureHashTex(decalHist->Hashes[0], "ViewDecalCorrHash0") ||
                        !ensureHashTex(decalHist->Hashes[1], "ViewDecalCorrHash1")) {
                        return false;
                    }
                    decalHist->Width = width;
                    decalHist->Height = height;
                    decalHist->DeviceEpoch = base.DeviceEpoch;
                    decalHist->CurrSlot = 0u;
                    decalHist->HasPrevValid = false;
                    decalHist->PrevHadActiveDecals = false;
                }
                const uint32_t currSlot = decalHist->CurrSlot & 1u;
                const uint32_t prevSlot = currSlot ^ 1u;
                vis.DecalCorrespondenceTex = &decalHist->Hashes[currSlot];
                vis.PrevDecalCorrespondenceTex = decalHist->HasPrevValid ? &decalHist->Hashes[prevSlot] : nullptr;
            }
        }
        vis.WantVisBufferGBuffer = s.earlyRoute.VisibilityBufferActive &&
            (settings.GeometryRouteMode == GeometryVisibilityMode::Auto ||
             settings.GeometryRouteMode == GeometryVisibilityMode::VisibilityIndexed ||
             settings.GeometryRouteMode == GeometryVisibilityMode::VisibilityMeshShader) &&
            !base.CaptureActive && !base.PlanarActive && base.SampleCount == 1 &&
            inputs.sceneDepthTexture != nullptr && inputs.sceneDepthDSV != nullptr && base.SceneDepthHasSRV &&
            base.SceneDepthWrapper != nullptr && base.SceneDepthWrapper->IsValid() && base.SceneDepthWrapper->GetSRV() != nullptr &&
            inputs.viewportPixelRect.IsFullTarget(width, height) &&
            m_VisibilityBufferScenePass && m_VisibilityBufferScenePass->IsValid() &&
            m_GeometryArena && m_GeometryArena->IsValid();
        vis.WantVisBufferSW = vis.WantVisBufferGBuffer &&
            m_VisibilityBufferScenePass->IsSWRasterAvailable() &&
            settings.NaniteSWThresholdPx > 0.0f;
        vis.SWUsesBufferFallback = vis.WantVisBufferSW &&
            (m_VisibilityBufferScenePass->UsesSWBufferFallback() ||
             (settings.ForceNaniteSWBufferFallback && m_VisibilityBufferScenePass->SupportsSWBufferFallback()));

        if (m_ActivePostProcessMaterialPlan) {
            m_ActivePostProcessMaterialPlan->Clear();
        }
        pp.PostProcessMaterialPlanPtr = nullptr;
        pp.UsePostProcessPing = false;
        pp.UsePostProcessOutputPing0 = false;
        pp.UsePostProcessOutputPing1 = false;

        if (m_ActivePostProcessMaterialPlan && m_PostProcessMaterialExecutor &&
            m_PostProcessMaterialExecutor->IsInitialized() &&
            !base.CaptureActive && !base.PlanarActive && !world.PostProcessVolumes.empty()) {
            const bool screenNormalPossible = vis.WantVisBufferGBuffer || vis.UseSurfaceNormal || hasValidNormalTarget;
            m_PostProcessMaterialExecutor->BuildFramePlan(
                world,
                vis.WantVisBufferGBuffer,
                screenNormalPossible,
                pp.UseVelocity,
                pp.UseCustomDepth,
                *m_ActivePostProcessMaterialPlan);

            if (m_ActivePostProcessMaterialPlan->HasAny()) {
                if (!vis.WantVisBufferGBuffer && m_ActivePostProcessMaterialPlan->NeedsScreenNormal &&
                    hasValidNormalTarget && !vis.UseSurfaceNormal) {
                    vis.UsePostOpaqueSurfaceNormal = true;
                    vis.UseSurfaceNormal = true;
                    base.NeedsTransientScreenNormal = base.UseTransientIntermediates;
                    vis.NormalPassName = vis.UseSurfaceNormalPrepass ? "SurfaceNormalPrepass" : "SurfaceNormal";
                }
                if (m_ActivePostProcessMaterialPlan->NeedsSceneDepth &&
                    (!base.SceneDepthHasSRV || base.CopyRefraction || base.CopyVFXDepth) &&
                    !base.PostOpaqueNeedsOwnDepth) {
                    base.PostOpaqueNeedsOwnDepth = true;
                    base.NeedsTransientOpaqueDepth = base.UseTransientIntermediates;
                }
                m_ActivePostProcessMaterialPlan->GBufferLifetimeExtended =
                    m_ActivePostProcessMaterialPlan->NeedsGBuffer && vis.WantVisBufferGBuffer;
                m_ActivePostProcessMaterialPlan->ScreenNormalLifetimeExtended =
                    m_ActivePostProcessMaterialPlan->NeedsScreenNormal && !vis.WantVisBufferGBuffer && vis.UseSurfaceNormal;
                m_ActivePostProcessMaterialPlan->CustomDepthLifetimeExtended =
                    m_ActivePostProcessMaterialPlan->NeedsCustomDepth && pp.UseCustomDepth;

                pp.PostProcessMaterialPlanPtr = m_ActivePostProcessMaterialPlan.get();
                pp.UsePostProcessPing = m_ActivePostProcessMaterialPlan->NeedsInternalPing;
                pp.UsePostProcessOutputPing0 = m_ActivePostProcessMaterialPlan->NeedsOutputPing0;
                pp.UsePostProcessOutputPing1 = m_ActivePostProcessMaterialPlan->NeedsOutputPing1;
            }
        }
        return true;
    }

}
