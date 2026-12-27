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

#include "VisibilityBufferScenePassInternal.hpp"
#include "GraphDisplacementMaps.hpp"
#include "../DAGAdmission.hpp"
#include <Kite/MaterialTextureCache.hpp>
#include <Kite/SubsurfaceProfileAtlas.hpp>
#include "VisibilityDetailNormal.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <unordered_set>

namespace Kite::Passes {
    using namespace Kite::RHI;
    using namespace Kite::Passes::Detail;

    namespace {
        constexpr float kInstancedWPODisableDistanceM = 52.0f;

        CullMode ResolveGraphCullMode(const MaterialGraphReadyGeneration& gen,
                                      std::span<const RenderGraphTextureOverride> texOverrides,
                                      std::span<const RenderProceduralTextureOverride> procOverrides) {
            if (!gen.Program.Graph.Warnings.empty() ||
                HasUnresolvedGraphResourceWarnings(gen, texOverrides, procOverrides)) {
                return CullMode::None;
            }
            if (gen.Program.CullMode == "Back") return CullMode::Back;
            if (gen.Program.CullMode == "Front") return CullMode::Front;
            return CullMode::None;
        }

        SurfaceType ResolveGraphSurfaceType(const MaterialGraphReadyGeneration& gen) {
            const std::string_view effectiveSurfName = !gen.Program.BlendMode.empty()
                ? std::string_view(gen.Program.BlendMode)
                : std::string_view(gen.Program.SurfaceType);
            return StringToSurfaceType(effectiveSurfName);
        }
    } // namespace

    RenderPassResult VisibilityBufferScenePass::ConfigureDeformedAndSplineMeshes(const RenderPassContext& context) {
        if (!m_Binding.has_value() || !context.World || !m_Binding->FrameState) {
            return {};
        }
        const auto& fs = *m_Binding->FrameState;
        auto& dev = RHIDevice::Get();
        std::unordered_map<std::string, std::string> tmpGraphFingerprints;

        auto configureDeformedMat = [&](const RenderMaterialData& matDesc) -> RenderPassResult {
            if (matDesc.UseCustomShader && !matDesc.UseMaterialGraph) return {};
            SurfaceType surf = SurfaceType::Opaque;
            CullMode cull = CullMode::None;
            if (matDesc.UseMaterialGraph) {
                std::shared_ptr<const MaterialGraphReadyGeneration> mgGen;
                if (fs.ViewOverrides && fs.ViewOverrides->MaterialGraphGenerationOverride) {
                    mgGen = std::static_pointer_cast<const MaterialGraphReadyGeneration>(
                        fs.ViewOverrides->MaterialGraphGenerationOverride);
                } else if (fs.ProgramCache && !matDesc.MaterialPath.empty()) {
                    mgGen = fs.ProgramCache->SelectMaterialGraph(
                        matDesc.MaterialPath, dev, tmpGraphFingerprints, matDesc.GraphPermutationKey).Generation;
                }
                if (mgGen && mgGen->DeviceEpoch == dev.GetEpoch() && mgGen->Native) {
                    surf = ResolveGraphSurfaceType(*mgGen);
                    cull = ResolveGraphCullMode(*mgGen, matDesc.GraphTextureOverrides, matDesc.ProceduralTextureOverrides);
                }
            } else if (const auto& rhiMat = matDesc.RHIMaterialAsset) {
                surf = rhiMat->GetSurfaceType();
                cull = rhiMat->GetDesc().CullMode;
            }
            if (surf != SurfaceType::Opaque && surf != SurfaceType::Cutout) return {};
            const uint32_t cullIdx = BucketIndexForSurfaceAndCull(surf, cull);
            if (cullIdx < m_DeformedCullers.size()) {
                if (!EnsureDeformedCullerInitialized(cullIdx)) {
                    return RenderPassResult::Failed("VisBufferDAGSelect: failed initializing deformed cluster culler");
                }
                m_DeclaredDeformedCullMask |= (1u << cullIdx);
            }
            return {};
        };

        for (size_t skinIdx = 0u; skinIdx < context.World->Skins.size(); ++skinIdx) {
            if (skinIdx >= fs.DeformedSkinSlice.SkinAllocations.size() ||
                !fs.DeformedSkinSlice.SkinAllocations[skinIdx].Valid) {
                continue;
            }
            const auto& skin = context.World->Skins[skinIdx];
            if (!skin.Visible || !skin.NativeView || !skin.NativeView->IsValid()) continue;
            if (skin.SubmeshMaterials.empty()) {
                if (const auto r = configureDeformedMat(RenderMaterialData{}); !r) return r;
            } else {
                for (const auto& subMat : skin.SubmeshMaterials) {
                    if (const auto r = configureDeformedMat(subMat); !r) return r;
                }
            }
        }

        for (size_t mi = 0u; mi < context.World->Meshes.size(); ++mi) {
            if (mi >= fs.DeformedSkinSlice.SplineMeshAllocations.size() ||
                !fs.DeformedSkinSlice.SplineMeshAllocations[mi].Valid) {
                continue;
            }
            const auto& matDesc = context.World->GetMaterialRecord(context.World->Meshes[mi]);
            if (const auto r = configureDeformedMat(matDesc); !r) return r;
        }
        return {};
    }

    RenderPassResult VisibilityBufferScenePass::ConfigureInstancedBatches(const RenderPassContext& context) {
        if (!m_Binding.has_value() || !context.World || !m_Binding->FrameState) {
            return {};
        }
        auto& b = *m_Binding;
        auto& dev = RHIDevice::Get();
        m_ScratchGraphFingerprints.clear();
        auto& tmpGraphFingerprints = m_ScratchGraphFingerprints;
        const glm::vec3 camPos = context.Camera ? context.Camera->GetPosition() : glm::vec3(0.0f);
        const bool disableBatchCull = b.FrameState->CaptureActive || b.FrameState->PlanarActive || !context.Camera;
        struct SeenInstancedMat {
            const RenderMaterialData* Ptr = nullptr;
            bool DisableWPO = false;
        };
        std::unordered_map<uint64_t, std::vector<SeenInstancedMat>> seenMats;
        seenMats.reserve(16u);

        for (const auto& batch : context.World->InstancedBatches) {
            if (!batch.Visible || !batch.EnableNanite || !batch.NativeView || !batch.NativeView->IsValid() ||
                !batch.Instances || batch.Instances->empty()) {
                continue;
            }
            const auto& matRec = batch.Material;
            if (matRec.UseCustomShader && !matRec.UseMaterialGraph) continue;

            const bool disableWPO = !disableBatchCull &&
                !IsInstancedBatchWithinDistance(batch, camPos, b.ViewOriginD, kInstancedWPODisableDistanceM);
            const uint64_t matKeyHash = HashRenderMaterialDataKey(matRec) ^
                (disableWPO ? 0x9E3779B97F4A7C15ull : 0ull);
            auto& seenBucket = seenMats[matKeyHash];
            bool alreadyConfigured = false;
            for (const auto& prev : seenBucket) {
                if (prev.DisableWPO == disableWPO && RenderMaterialDataKeyEquals(*prev.Ptr, matRec)) {
                    alreadyConfigured = true;
                    break;
                }
            }
            if (alreadyConfigured) continue;
            seenBucket.push_back({ &matRec, disableWPO });

            SurfaceType surf = SurfaceType::Opaque;
            CullMode cull = CullMode::None;
            std::shared_ptr<const MaterialGraphReadyGeneration> mgGen;
            if (matRec.UseMaterialGraph) {
                if (b.FrameState->ViewOverrides && b.FrameState->ViewOverrides->MaterialGraphGenerationOverride) {
                    mgGen = std::static_pointer_cast<const MaterialGraphReadyGeneration>(
                        b.FrameState->ViewOverrides->MaterialGraphGenerationOverride);
                } else if (b.FrameState->ProgramCache && !matRec.MaterialPath.empty()) {
                    mgGen = b.FrameState->ProgramCache->SelectMaterialGraph(
                        matRec.MaterialPath, dev, tmpGraphFingerprints, matRec.GraphPermutationKey).Generation;
                }
                if (mgGen && mgGen->DeviceEpoch == dev.GetEpoch() && mgGen->Native) {
                    surf = ResolveGraphSurfaceType(*mgGen);
                    cull = ResolveGraphCullMode(*mgGen, matRec.GraphTextureOverrides, matRec.ProceduralTextureOverrides);
                }
            } else {
                const ResolvedSurface resolved = MaterialResolver::Resolve(matRec);
                surf = resolved.Surface;
                cull = resolved.Cull;
            }

            if (surf != SurfaceType::Opaque && surf != SurfaceType::Cutout) continue;

            const bool useWPO = !disableWPO &&
                mgGen && mgGen->DeviceEpoch == dev.GetEpoch() && mgGen->Native &&
                mgGen->Native->HasVisWPOPass && mgGen->Native->VisWPORasterVSBytecode.IsValid();
            const bool isSpecializedGraphSlot =
                matRec.UseMaterialGraph &&
                mgGen && mgGen->DeviceEpoch == dev.GetEpoch() && mgGen->Native &&
                mgGen->Native->HasVisMaterialEvalPass &&
                (useWPO ||
                 (surf == SurfaceType::Cutout && mgGen->Native->HasVisCutoutPass &&
                  mgGen->Native->VisCutoutGraphPSBytecode.IsValid())) &&
                mgGen->Program.Graph.Warnings.empty() &&
                !HasUnresolvedGraphResourceWarnings(*mgGen, matRec.GraphTextureOverrides, matRec.ProceduralTextureOverrides);

            if (isSpecializedGraphSlot) {
                const uint32_t h32 = mgGen->Native->VisMaterialEvalLayoutHash32;
                uint32_t slot = UINT32_MAX;
                for (uint32_t w = 0u; w < kMaxActiveWPOPassSlots; ++w) {
                    if ((m_DeclaredWPOMask & (1u << w)) != 0u) {
                        if (m_ActiveWPOSlots[w].LayoutHash32 == h32 &&
                            m_ActiveWPOSlots[w].Cull == cull &&
                            m_ActiveWPOSlots[w].EnableWPO == useWPO) {
                            slot = w;
                            break;
                        }
                    } else if (slot == UINT32_MAX) {
                        slot = w;
                    }
                }
                if (slot != UINT32_MAX) {
                    if (!EnsureWPOCullerInitialized(slot)) {
                        return RenderPassResult::Failed(
                            "VisBufferDAGSelect: failed initializing specialized MaterialGraph culler for instanced batch");
                    }
                    m_ActiveWPOSlots[slot] = {
                        h32,
                        cull,
                        useWPO,
                        useWPO ? mgGen->Native->VisWPORasterVSBytecode : RHI::RHIShaderBytecode{},
                        useWPO ? mgGen->Native->VisWPOMeshMSBytecode : RHI::RHIShaderBytecode{},
                        (surf == SurfaceType::Cutout) ? mgGen->Native->VisCutoutGraphPSBytecode : RHI::RHIShaderBytecode{},
                        (surf == SurfaceType::Cutout) ? mgGen->Native->VisCutoutMeshGraphPSBytecode : RHI::RHIShaderBytecode{}
                    };
                    m_DeclaredWPOMask |= (1u << slot);
                }
                continue;
            }

            if (surf == SurfaceType::Cutout && matRec.UseMaterialGraph) continue;
            const uint32_t cullIdx = BucketIndexForSurfaceAndCull(surf, cull);
            if (!EnsureCullerInitialized(cullIdx)) {
                return RenderPassResult::Failed(
                    "VisBufferDAGSelect: failed initializing cluster culler for instanced batch");
            }
            m_DeclaredCullMask |= (1u << cullIdx);
        }
        return {};
    }

    RenderPassResult VisibilityBufferScenePass::PrepareInstancedBatches(
        const RenderPassContext& context,
        bool useMeshShaderForFrame,
        bool cutoutRasterReady,
        Kite::Detail::DAGAdmission& capacity,
        std::vector<DAGInstanceInput>& dagInputs,
        std::vector<GPUInstanceBucketPatch>& bucketPatches,
        uint32_t& eligibleCount,
        uint32_t& fallbackCount,
        uint32_t& visBindlessGraphCount) {
        if (!m_Binding.has_value() || !context.World || !m_Binding->FrameState) {
            return {};
        }
        auto& b = *m_Binding;
        auto& fs = *b.FrameState;
        auto& reg = RHIBindlessRegistry::Get();
        auto& dev = RHIDevice::Get();

        fs.HandledInstancedBatches.assign(context.World->InstancedBatches.size(), 0u);
        if (context.World->InstancedBatches.empty() || !b.EffectiveRoute) {
            return {};
        }

        m_ScratchGraphFingerprints.clear();
        auto& tmpGraphFingerprints = m_ScratchGraphFingerprints;
        const glm::vec3 camPos = context.Camera ? context.Camera->GetPosition() : glm::vec3(0.0f);
        const bool disableBatchCull = fs.CaptureActive || fs.PlanarActive || !context.Camera;

        struct PreparedInstancedMatCacheEntry {
            const RenderMaterialData* KeyPtr = nullptr;
            bool DisableWPO = false;
            bool Eligible = false;
            bool IsVisBindlessGraph = false;
            uint32_t WpoSlot = UINT32_MAX;
            uint32_t CullIdx = 0u;
            uint32_t MatIndex = 0u;
            uint32_t DagMatFlags = 0u;
            GPUInstanceBucketPatch Patch{};
        };
        std::unordered_map<uint64_t, std::vector<PreparedInstancedMatCacheEntry>> preparedMatCache;
        preparedMatCache.reserve(16u);

        for (size_t bi = 0u; bi < context.World->InstancedBatches.size(); ++bi) {
            if (bi >= fs.InstanceSlice.WorldInstancedBatchRanges.size()) break;
            const auto& batch = context.World->InstancedBatches[bi];
            const auto& range = fs.InstanceSlice.WorldInstancedBatchRanges[bi];
            if (!batch.Visible || !batch.EnableNanite || !batch.NativeView || !batch.NativeView->IsValid() ||
                range.InstanceCount == 0u || !range.ArenaHandle.Valid || range.ArenaHandle.IndexCount == 0u ||
                range.FirstInstance + range.InstanceCount > fs.InstanceSlice.InstanceCount) {
                continue;
            }
            if (!IsInstancedBatchBoundsVisible(batch, b.ViewProjectionZO, camPos, b.ViewOriginD, disableBatchCull)) {
                fs.HandledInstancedBatches[bi] = 1u;
                continue;
            }

            const auto& matRec = batch.Material;
            if (matRec.UseCustomShader && !matRec.UseMaterialGraph) {
                ++fallbackCount;
                continue;
            }

            const bool disableWPO = !disableBatchCull &&
                !IsInstancedBatchWithinDistance(batch, camPos, b.ViewOriginD, kInstancedWPODisableDistanceM);
            const uint64_t matKeyHash = HashRenderMaterialDataKey(matRec) ^
                (disableWPO ? 0x9E3779B97F4A7C15ull : 0ull);
            auto& matBucket = preparedMatCache[matKeyHash];
            const PreparedInstancedMatCacheEntry* cachedMat = nullptr;
            for (const auto& entry : matBucket) {
                if (entry.DisableWPO == disableWPO && RenderMaterialDataKeyEquals(*entry.KeyPtr, matRec)) {
                    cachedMat = &entry;
                    break;
                }
            }

            if (cachedMat != nullptr) {
                if (!cachedMat->Eligible ||
                    !capacity.ReserveInstanced(range.InstanceCount, range.ArenaHandle.HierarchyByteSize, range.ArenaHandle.IndexCount)) {
                    ++fallbackCount;
                    continue;
                }
                if (cachedMat->IsVisBindlessGraph) {
                    visBindlessGraphCount += range.InstanceCount;
                }
                for (uint32_t ii = 0u; ii < range.InstanceCount; ++ii) {
                    const uint32_t instIdx = range.FirstInstance + ii;
                    if (instIdx >= bucketPatches.size()) break;
                    DAGInstanceInput dagIn{};
                    dagIn.InstanceIndex = instIdx;
                    dagIn.MaterialIndex = cachedMat->MatIndex;
                    dagIn.MaterialFlags = cachedMat->DagMatFlags;
                    dagIn.PartitionBase = 1u + static_cast<uint32_t>(dagInputs.size());
                    dagIn.Reserved0 = 0x80000000u;
                    dagIn.Reserved1 = 0u;
                    dagInputs.push_back(dagIn);
                    bucketPatches[instIdx] = cachedMat->Patch;
                }
                if (cachedMat->WpoSlot != UINT32_MAX) {
                    m_ActiveWPOMask |= (1u << cachedMat->WpoSlot);
                } else {
                    m_ActiveCullMask |= (1u << cachedMat->CullIdx);
                }
                fs.HandledInstancedBatches[bi] = 1u;
                eligibleCount += range.InstanceCount;
                continue;
            }

            std::shared_ptr<const MaterialGraphReadyGeneration> mgGen;
            ResolvedShaderSurface resolvedGraph{};
            bool hasGraphSurface = false;
            ResolvedSurface resolvedBuiltin{};

            SurfaceType batchSurfType = SurfaceType::Opaque;
            CullMode batchCull = CullMode::None;
            bool isSupportedBindlessGraph = false;
            bool isSSS = false;

            if (matRec.UseMaterialGraph) {
                if (fs.ViewOverrides && fs.ViewOverrides->MaterialGraphGenerationOverride) {
                    mgGen = std::static_pointer_cast<const MaterialGraphReadyGeneration>(
                        fs.ViewOverrides->MaterialGraphGenerationOverride);
                } else if (fs.ProgramCache && !matRec.MaterialPath.empty()) {
                    mgGen = fs.ProgramCache->SelectMaterialGraph(
                        matRec.MaterialPath, dev, tmpGraphFingerprints, matRec.GraphPermutationKey).Generation;
                }
                if (mgGen && mgGen->DeviceEpoch == dev.GetEpoch() && mgGen->Native) {
                    ResolvedSurface baseSurface{};
                    baseSurface.Surface = ResolveGraphSurfaceType(*mgGen);
                    baseSurface.Cull = ResolveGraphCullMode(*mgGen, matRec.GraphTextureOverrides, matRec.ProceduralTextureOverrides);
                    baseSurface.SortPriority = mgGen->Program.SortPriority;
                    baseSurface.RenderQueue = IsTranslucentSurfaceType(baseSurface.Surface)
                        ? ((baseSurface.Surface == SurfaceType::Additive) ? 3100 : 3000)
                        : (baseSurface.Surface == SurfaceType::Cutout ? 2450 : 2000);

                    MaterialGraphInstance mgInst{};
                    for (const auto& ov : matRec.GraphOverrides) {
                        MaterialValue mv{};
                        mv.Type = static_cast<MaterialValueType>(ov.Type);
                        const size_t count = static_cast<size_t>(ov.Type) + 1u;
                        mv.Components.assign(ov.Value.begin(), ov.Value.begin() + count);
                        mgInst.Overrides.emplace(ov.Name, std::move(mv));
                    }
                    EngineMaterialValues engineVals{};
                    engineVals.Time = b.TimeParams.x;
                    engineVals.PrevTime = b.TimeParams.y;
                    auto variant = MaterialGraphRuntime::ResolveSurface(
                        *mgGen, baseSurface, mgInst, engineVals,
                        matRec.ProceduralTextureOverrides, matRec.GraphTextureOverrides);
                    if (auto* gSurf = std::get_if<ResolvedShaderSurface>(&variant); gSurf && !gSurf->Surface.Fallback) {
                        resolvedGraph = std::move(*gSurf);
                        if (fs.SubsurfaceProfiles &&
                            (resolvedGraph.Surface.ShadingModelUE == MaterialShadingModel::SubsurfaceProfile ||
                             StringToMaterialShadingModel(mgGen->Program.Graph.ShadingModel) == MaterialShadingModel::SubsurfaceProfile ||
                             !matRec.SubsurfaceProfilePath.empty() ||
                             !mgGen->Program.Graph.SubsurfaceProfilePath.empty())) {
                            const std::string_view effectiveProf = !matRec.SubsurfaceProfilePath.empty()
                                ? std::string_view(matRec.SubsurfaceProfilePath)
                                : std::string_view(mgGen->Program.Graph.SubsurfaceProfilePath);
                            resolvedGraph.Surface.SubsurfaceProfileIndex = fs.SubsurfaceProfiles->ResolveOrRegisterPath(effectiveProf);
                            if (resolvedGraph.Surface.ShadingModelUE == MaterialShadingModel::DefaultLit && !effectiveProf.empty()) {
                                resolvedGraph.Surface.ShadingModelUE = MaterialShadingModel::SubsurfaceProfile;
                            }
                        }
                        hasGraphSurface = true;
                        batchSurfType = resolvedGraph.Surface.Surface;
                        batchCull = resolvedGraph.Surface.Cull;
                        isSSS = fs.UseSSS && resolvedGraph.Surface.SubsurfaceEnabled && resolvedGraph.Surface.SubsurfaceRadius > 0.0f &&
                                (resolvedGraph.Surface.ShadingModelUE != MaterialShadingModel::TwoSidedFoliage) &&
                                (resolvedGraph.Surface.ShadingModelUE != MaterialShadingModel::SubsurfaceProfile) &&
                                (resolvedGraph.Surface.ShadingModelUE != MaterialShadingModel::FromExpression);
                        isSupportedBindlessGraph =
                            mgGen->Native->HasVisMaterialEvalPass &&
                            mgGen->Native->VisMaterialEvalCSBytecode.IsValid() &&
                            mgGen->Native->VisMaterialEvalLayoutHash32 != 0u &&
                            mgGen->Native->BindlessMinRequiredTier <= reg.GetTierBudget().Tier &&
                            m_Pass.IsTwoStageResolveAvailable();
                    }
                }
            } else {
                resolvedBuiltin = MaterialResolver::Resolve(matRec);
                if (fs.SubsurfaceProfiles &&
                    (resolvedBuiltin.ShadingModelUE == MaterialShadingModel::SubsurfaceProfile || !matRec.SubsurfaceProfilePath.empty())) {
                    resolvedBuiltin.SubsurfaceProfileIndex = fs.SubsurfaceProfiles->ResolveOrRegisterPath(matRec.SubsurfaceProfilePath);
                }
                batchSurfType = resolvedBuiltin.Surface;
                batchCull = resolvedBuiltin.Cull;
                isSSS = fs.UseSSS && resolvedBuiltin.SubsurfaceEnabled && resolvedBuiltin.SubsurfaceRadius > 0.0f &&
                        (resolvedBuiltin.ShadingModelUE != MaterialShadingModel::TwoSidedFoliage) &&
                        (resolvedBuiltin.ShadingModelUE != MaterialShadingModel::SubsurfaceProfile);
            }

            const bool itemDualCoatAndSheen = !matRec.UseMaterialGraph &&
                ((resolvedBuiltin.ClearcoatStrength > 0.001f) || (std::abs(resolvedBuiltin.AnisotropyStrength) > 0.001f)) &&
                resolvedBuiltin.SheenEnabled;

            const auto elig = ClassifyMaterialVisibilityEligibility(
                *b.EffectiveRoute, batchSurfType, false,
                matRec.UseCustomShader, matRec.UseMaterialGraph, isSupportedBindlessGraph, isSSS, false);
            const bool isCutoutEligible = (elig == MaterialVisibilityEligibility::EligibleBuiltInCutout) && cutoutRasterReady;

            uint32_t wpoSlot = UINT32_MAX;
            const bool itemHasWPO = !disableWPO &&
                (elig == MaterialVisibilityEligibility::EligibleSupportedMaterialGraph) &&
                mgGen && mgGen->Native && mgGen->Native->HasVisWPOPass;
            const bool itemIsCutoutGraph =
                (elig == MaterialVisibilityEligibility::EligibleSupportedMaterialGraph) &&
                (batchSurfType == SurfaceType::Cutout) &&
                mgGen && mgGen->Native && mgGen->Native->HasVisCutoutPass &&
                mgGen->Native->VisCutoutGraphPSBytecode.IsValid();
            const bool itemNeedsSpecializedSlot = itemHasWPO || itemIsCutoutGraph;
            if (itemNeedsSpecializedSlot) {
                const uint32_t h32 = mgGen->Native->VisMaterialEvalLayoutHash32;
                const bool wpoReady = (!itemHasWPO || (m_Pass.HasWPORasterPipelines() &&
                    (!useMeshShaderForFrame || (m_Pass.HasWPOMeshRasterPipelines() &&
                                                mgGen->Native->VisWPOMeshMSBytecode.IsValid()))));
                const bool cutoutReady = (!itemIsCutoutGraph || (m_Pass.HasCutoutGraphRasterPipelines() &&
                    (!useMeshShaderForFrame || (m_Pass.HasCutoutGraphMeshPipelines() &&
                                                mgGen->Native->VisCutoutMeshGraphPSBytecode.IsValid()))));
                if (wpoReady && cutoutReady) {
                    for (uint32_t w = 0u; w < kMaxActiveWPOPassSlots; ++w) {
                        if ((m_DeclaredWPOMask & (1u << w)) != 0u &&
                            m_ActiveWPOSlots[w].LayoutHash32 == h32 &&
                            m_ActiveWPOSlots[w].Cull == batchCull &&
                            m_ActiveWPOSlots[w].EnableWPO == itemHasWPO) {
                            wpoSlot = w;
                            break;
                        }
                    }
                }
            }

            const uint32_t cullIdx = BucketIndexForSurfaceAndCull(batchSurfType, batchCull);
            const bool matEligible =
                !((elig != MaterialVisibilityEligibility::EligibleBuiltInOpaque &&
                   elig != MaterialVisibilityEligibility::EligibleSupportedMaterialGraph &&
                   !isCutoutEligible) ||
                  itemDualCoatAndSheen ||
                  (itemNeedsSpecializedSlot && wpoSlot == UINT32_MAX) ||
                  (elig == MaterialVisibilityEligibility::EligibleSupportedMaterialGraph &&
                   batchSurfType == SurfaceType::Cutout && !itemIsCutoutGraph) ||
                  (wpoSlot == UINT32_MAX && (m_DeclaredCullMask & (1u << cullIdx)) == 0u));
            if (!matEligible) {
                matBucket.push_back({ &matRec, disableWPO, false });
                ++fallbackCount;
                continue;
            }

            BindlessResourceHandle matHandle{};
            uint32_t texFlags = (batchCull == CullMode::None) ? kVisMaterialFlagTwoSided : 0u;
            uint32_t dagMatFlags = texFlags;

            if (elig == MaterialVisibilityEligibility::EligibleSupportedMaterialGraph && hasGraphSurface && mgGen && mgGen->Native) {
                const auto& native = *mgGen->Native;
                const uint32_t headerBytes = (native.VisMaterialEvalParamHeaderBytes >= 128u) ? 128u : 64u;
                const uint32_t payloadBytes = std::max(headerBytes, native.VisMaterialEvalParamPayloadBytes);
                const uint32_t slotCount = (headerBytes >= 128u) ? 16u : 8u;
                const uint32_t maxSlot = slotCount - 1u;
                std::vector<uint8_t> paramBlock(payloadBytes, 0u);
                auto* header = reinterpret_cast<uint32_t*>(paramBlock.data());
                Detail::InitBindlessParamHeader(header, headerBytes,
                    reg.GetFallbackWhiteIndex(), RHIBindlessRegistry::SamplerAniso16xIndex);
                for (size_t ti = 0u; ti < resolvedGraph.Textures.size() && ti < slotCount; ++ti) {
                    auto& req = resolvedGraph.Textures[ti];
                    const uint32_t slot = std::min<uint32_t>(req.Address.RegisterIndex, maxSlot);
                    if ((!req.Native || !req.Native->IsValid()) && !req.ResolvedPath.empty() && fs.MaterialTextures) {
                        std::string diag;
                        auto tex = fs.MaterialTextures->Get(req.ResolvedPath, req.Role == TextureRole::Color, &diag);
                        if (tex && tex->IsValid()) req.Native = std::move(tex);
                    }
                    if ((!req.Native || !req.Native->IsValid()) && req.FallbackNative && req.FallbackNative->IsValid()) {
                        req.Native = req.FallbackNative;
                    }
                    uint32_t texIdx = reg.GetFallbackWhiteIndex();
                    if (!TryRegisterCachedBindlessTexture(reg, req.Native.get(), texIdx)) {
                        texIdx = reg.GetFallbackWhiteIndex();
                    }
                    uint32_t smpIdx = RHIBindlessRegistry::SamplerAniso16xIndex;
                    for (const auto& sp : mgGen->Program.BindingPlan.Samplers) {
                        if (sp.Address == ShaderAddress{ 1u, req.Address.RegisterIndex }) {
                            smpIdx = Detail::ResolveBindlessSamplerIndexForPolicy(sp.Policy);
                            break;
                        }
                    }
                    Detail::PackBindlessParamHeaderSlot(header, slot, texIdx, smpIdx);
                }
                if (!native.VisMaterialEvalParamLayout.empty()) {
                    PackVisMaterialEvalScalarParams(
                        native,
                        batch.Material.GraphOverrides.empty() ? nullptr : batch.Material.GraphOverrides.data(),
                        batch.Material.GraphOverrides.size(),
                        paramBlock);
                } else {
                    for (const auto& cb : resolvedGraph.Constants.Buffers) {
                        if (cb.Address == ShaderAddress{ 0u, 2u } && !cb.Bytes.empty() && payloadBytes > headerBytes) {
                            const size_t copyBytes = std::min<size_t>(cb.Bytes.size(), payloadBytes - headerBytes);
                            std::memcpy(paramBlock.data() + headerBytes, cb.Bytes.data(), copyBytes);
                            break;
                        }
                    }
                }
                if (batchSurfType == SurfaceType::Cutout) {
                    texFlags |= kVisMaterialFlagCutout;
                }
                const float graphAlphaCutoff = (batchSurfType == SurfaceType::Cutout)
                    ? std::clamp(resolvedGraph.Surface.AlphaCutoff, 0.0f, 1.0f)
                    : 0.0f;
                uint32_t candHeightIdx = Detail::FindGraphCandidateHeightTexIdx(resolvedGraph.Textures, header, slotCount);
                if (auto height = Detail::GraphHeightOverride(batch.Material, fs.MaterialTextures))
                    candHeightIdx = RegisterCachedBindlessTexture(reg, height.get());
                GPUBindlessMaterialRecord gpRec{};
                if (resolvedGraph.Surface.ShadingModelUE == MaterialShadingModel::SubsurfaceProfile ||
                    resolvedGraph.Surface.SubsurfaceProfileIndex > 0u) {
                    gpRec.SheenAndSSS.x = static_cast<float>(resolvedGraph.Surface.SubsurfaceProfileIndex & 0x3Fu);
                }
                const GPUMaterialReliefRecord reliefRec = BuildGraphReliefRecord(
                    reg, resolvedGraph.Surface, candHeightIdx, &batch.Material, gpRec);
                matHandle = RegisterCachedBindlessGraphMaterial(
                    reg, native.VisMaterialEvalLayoutHash32, graphAlphaCutoff, texFlags,
                    std::move(paramBlock), reliefRec, gpRec);
                if (!matHandle.IsValid()) {
                    matBucket.push_back({ &matRec, disableWPO, false });
                    ++fallbackCount;
                    continue;
                }
                const bool alreadyReg = std::any_of(
                    m_ActiveGraphEvaluators.begin(),
                    m_ActiveGraphEvaluators.end(),
                    [&](const auto& ev) { return ev.LayoutHash == native.VisMaterialEvalLayoutHash; });
                if (!alreadyReg) {
                    m_ActiveGraphEvaluators.push_back({
                        native.VisMaterialEvalLayoutHash,
                        native.VisMaterialEvalLayoutHash32,
                        native.VisMaterialEvalCSBytecode,
                        native.HasVisWPOPass ? native.VisStage1ExtractWPOCSBytecode : RHI::RHIShaderBytecode{}
                    });
                }
                dagMatFlags = kVisMaterialFlagMaterialGraph | texFlags;
            } else {
                RHIObjectPushConstants pushConsts{};
                resolvedBuiltin.ApplyToPushConstants(pushConsts);
                const uint32_t shadingMode = static_cast<uint32_t>(
                    std::clamp(static_cast<int>(std::lround(pushConsts.Params.y)), 0, 6));
                auto regSlot = [&](RHITextureSlot slot, uint32_t flagBit, uint32_t fbIdx) -> uint32_t {
                    const size_t idx = static_cast<size_t>(slot);
                    std::shared_ptr<const RHITexture> texPtr = resolvedBuiltin.Textures[idx].Native;
                    if ((!texPtr || !texPtr->IsValid()) && !resolvedBuiltin.Textures[idx].Path.empty() && fs.MaterialTextures) {
                        texPtr = fs.MaterialTextures->Get(
                            resolvedBuiltin.Textures[idx].Path,
                            slot == RHITextureSlot::Albedo || slot == RHITextureSlot::Emissive);
                    }
                    uint32_t texIdx = 0u;
                    if (TryRegisterCachedBindlessTexture(reg, texPtr.get(), texIdx)) {
                        texFlags |= flagBit;
                        return texIdx;
                    }
                    return fbIdx;
                };

                const uint32_t albedoIdx   = regSlot(RHITextureSlot::Albedo,    kVisMaterialFlagHasAlbedoTex,   reg.GetFallbackWhiteIndex());
                const uint32_t normalIdx   = regSlot(RHITextureSlot::Normal,    kVisMaterialFlagHasNormalTex,   reg.GetFallbackFlatNormalIndex());
                const uint32_t roughIdx    = regSlot(RHITextureSlot::Roughness, kVisMaterialFlagHasRoughTex,    reg.GetFallbackHalfRoughnessIndex());
                const uint32_t metalIdx    = regSlot(RHITextureSlot::Metallic,  kVisMaterialFlagHasMetalTex,    reg.GetFallbackBlackIndex());
                const uint32_t aoIdx       = regSlot(RHITextureSlot::AO,        kVisMaterialFlagHasAOTex,       reg.GetFallbackWhiteIndex());
                const uint32_t emissiveIdx = regSlot(RHITextureSlot::Emissive,  kVisMaterialFlagHasEmissiveTex, reg.GetFallbackBlackIndex());
                const uint32_t heightIdx   = regSlot(RHITextureSlot::Height,    0u,                             reg.GetFallbackHalfRoughnessIndex());
                const bool hasHeightTex    = ((resolvedBuiltin.TextureFlags & (1u << static_cast<uint32_t>(RHITextureSlot::Height))) != 0u) &&
                                             (heightIdx >= 4u);
                if (shadingMode == 6u && (texFlags & kVisMaterialFlagHasRoughTex) != 0u) {
                    texFlags |= kVisMaterialFlagPackedORM;
                }
                if (batchSurfType == SurfaceType::Cutout) {
                    texFlags |= kVisMaterialFlagCutout;
                }

                GPUBindlessMaterialRecord gpRec{};
                gpRec.BaseColor = pushConsts.ColorPrimary;
                gpRec.SecondaryColor = (shadingMode == 3u || shadingMode >= 5u)
                    ? glm::vec4(resolvedBuiltin.EmissionColor, resolvedBuiltin.EmissionIntensity)
                    : pushConsts.ColorSecondary;
                gpRec.PBRParams = {
                    pushConsts.Params.z,
                    pushConsts.Params.w,
                    resolvedBuiltin.AO,
                    resolvedBuiltin.NormalStrength
                };
                gpRec.UVAndCoat = (shadingMode < 5u)
                    ? glm::vec4(pushConsts.Params.x, pushConsts.Params.x, 0.0f, 0.0f)
                    : glm::vec4(resolvedBuiltin.UVScale.x, resolvedBuiltin.UVScale.y,
                                resolvedBuiltin.UVOffset.x, resolvedBuiltin.UVOffset.y);
                gpRec.ExtraMaterial = {
                    resolvedBuiltin.ClearcoatStrength,
                    resolvedBuiltin.ClearcoatRoughness,
                    resolvedBuiltin.AnisotropyStrength,
                    resolvedBuiltin.SheenEnabled ? resolvedBuiltin.SheenRoughness : -1.0f
                };
                gpRec.SheenAndSSS = resolvedBuiltin.SheenEnabled
                    ? glm::vec4(resolvedBuiltin.SheenColor, 0.0f)
                    : ((resolvedBuiltin.ShadingModelUE == MaterialShadingModel::SubsurfaceProfile)
                        ? glm::vec4(static_cast<float>(resolvedBuiltin.SubsurfaceProfileIndex & 0x3Fu),
                                    std::clamp(resolvedBuiltin.SubsurfaceOpacity, 0.0f, 1.0f),
                                    0.5f,
                                    std::clamp(resolvedBuiltin.SubsurfaceThickness, 0.0f, 1.0f))
                        : ((resolvedBuiltin.ShadingModelUE == MaterialShadingModel::TwoSidedFoliage)
                            ? glm::vec4(resolvedBuiltin.SubsurfaceColor, 0.0f)
                            : glm::vec4(0.0f)));
                if (batchSurfType == SurfaceType::Cutout) {
                    gpRec.SheenAndSSS.w = std::clamp(resolvedBuiltin.AlphaCutoff, 0.0f, 1.0f);
                }
                Detail::BindDetailNormal(resolvedBuiltin, shadingMode, regSlot, reg.GetFallbackWhiteIndex(), texFlags, gpRec);
                gpRec.TextureIndices0 = { albedoIdx, normalIdx, roughIdx, metalIdx };
                gpRec.TextureIndices1AndMeta = {
                    aoIdx,
                    emissiveIdx,
                    PackBindlessMaterialMeta(RHIBindlessRegistry::SamplerAniso16xIndex, shadingMode, texFlags),
                    1u
                };
                const GPUMaterialReliefRecord reliefRec = resolvedBuiltin.ToBindlessReliefRecord(heightIdx, hasHeightTex);

                const uint64_t matHash = HashBindlessMaterialContent(gpRec, reliefRec);
                auto& bucket = m_MaterialCache[matHash];
                for (auto& cached : bucket) {
                    if (cached.Handle.IsValid() &&
                        BindlessMaterialContentEquals(cached.Record, gpRec, cached.ReliefRecord, reliefRec)) {
                        cached.LastUsedFrame = m_CacheFrameCounter;
                        matHandle = cached.Handle;
                        break;
                    }
                }
                if (!matHandle.IsValid()) {
                    matHandle = reg.RegisterMaterialRecord(gpRec, reliefRec);
                    if (!matHandle.IsValid()) {
                        matBucket.push_back({ &matRec, disableWPO, false });
                        ++fallbackCount;
                        continue;
                    }
                    if (matHandle.Index >= 1u) {
                        bucket.push_back({ gpRec, reliefRec, matHandle, m_CacheFrameCounter });
                        ++m_ActiveCachedMaterials;
                    }
                }
                dagMatFlags = kVisMaterialFlagBuiltInOpaque | texFlags;
            }

            const bool isVisBindlessGraphMat =
                (elig == MaterialVisibilityEligibility::EligibleSupportedMaterialGraph && hasGraphSurface && mgGen && mgGen->Native);
            const uint32_t bucketKey = (wpoSlot != UINT32_MAX) ? (kGPUPipelineBucketWPOBase + wpoSlot) : cullIdx;
            const GPUInstanceBucketPatch patch{
                bucketKey,
                static_cast<uint8_t>(batchCull == CullMode::None ? 1u : 0u),
                1u,
                static_cast<uint8_t>(batchSurfType == SurfaceType::Cutout ? 1u : 0u),
                static_cast<uint8_t>(itemHasWPO ? 1u : 0u)
            };
            matBucket.push_back({
                &matRec,
                disableWPO,
                true,
                isVisBindlessGraphMat,
                wpoSlot,
                cullIdx,
                matHandle.Index,
                dagMatFlags,
                patch
            });

            if (!capacity.ReserveInstanced(range.InstanceCount, range.ArenaHandle.HierarchyByteSize, range.ArenaHandle.IndexCount)) {
                ++fallbackCount;
                continue;
            }
            if (isVisBindlessGraphMat) {
                visBindlessGraphCount += range.InstanceCount;
            }

            for (uint32_t ii = 0u; ii < range.InstanceCount; ++ii) {
                const uint32_t instIdx = range.FirstInstance + ii;
                if (instIdx >= bucketPatches.size()) break;
                DAGInstanceInput dagIn{};
                dagIn.InstanceIndex = instIdx;
                dagIn.MaterialIndex = matHandle.Index;
                dagIn.MaterialFlags = dagMatFlags;
                dagIn.PartitionBase = 1u + static_cast<uint32_t>(dagInputs.size());
                dagIn.Reserved0 = 0x80000000u;
                dagIn.Reserved1 = 0u;
                dagInputs.push_back(dagIn);
                bucketPatches[instIdx] = patch;
            }

            if (wpoSlot != UINT32_MAX) {
                m_ActiveWPOMask |= (1u << wpoSlot);
            } else {
                m_ActiveCullMask |= (1u << cullIdx);
            }
            fs.HandledInstancedBatches[bi] = 1u;
            eligibleCount += range.InstanceCount;
        }
        return {};
    }

    namespace {
        uint32_t PackTessellationFadeBits(float fadeStart, float fadeEnd) {
            if (fadeEnd <= 0.0f) return 0xFFFF0000u;
            const float fs = std::clamp(fadeStart, 0.0f, 4095.0f);
            const float fe = std::clamp(std::max(fs, fadeEnd), 0.0f, 4095.0f);
            const uint32_t lo = std::min<uint32_t>(0xFFFEu, static_cast<uint32_t>(std::lround(fs * 16.0f)));
            const uint32_t hi = std::min<uint32_t>(0xFFFEu, static_cast<uint32_t>(std::lround(fe * 16.0f)));
            return lo | (hi << 16u);
        }
    }

    uint32_t VisibilityBufferScenePass::ApplyTessellationFramePolicy(const RenderPassContext& context,
                                                                     bool enableSWExport,
                                                                     bool& ioSWActive,
                                                                     std::vector<DAGInstanceInput>& dagInputs,
                                                                     uint32_t& outFadePackedBits) {
        m_LastTessellatedInstanceCount = 0u;
        m_TessDiceActiveForFrame = false;
        m_LastTessellationActive = false;
        m_TessMaxDisplacementMagnitude = 0.0f;
        m_TessDisplacementCenter = 0.5f;
        outFadePackedBits = 0u;

        if (m_ActiveViewRes && context.View && context.View->GetInput().CameraCut) {
            m_ActiveViewRes->ActiveTessInstances.clear();
        }

        if (!context.World || !context.Settings || !context.Settings->EnableNaniteTessellation) {
            if (m_ActiveViewRes) {
                m_ActiveViewRes->ActiveTessInstances.clear();
                m_ActiveViewRes->PackedTessFade = 0u;
            }
            return 0u;
        }

        const float fadeStart = std::max(0.0f, context.Settings->NaniteTessellationFadeStart);
        const float fadeEnd = (context.Settings->NaniteTessellationFadeEnd <= 0.0f)
            ? 0.0f
            : std::max(fadeStart, context.Settings->NaniteTessellationFadeEnd);
        const uint32_t packedFade = PackTessellationFadeBits(fadeStart, fadeEnd);
        outFadePackedBits = packedFade;
        if (m_ActiveViewRes) {
            m_ActiveViewRes->PackedTessFade = packedFade;
        }

        const bool hasFiniteFade = (fadeEnd > 0.0f) && (context.Camera != nullptr);
        const float enterDist = fadeEnd;
        const float exitDist = fadeEnd + std::max(1.5f, fadeEnd * 0.10f);
        const glm::vec3 camPos = context.Camera ? context.Camera->GetPosition() : glm::vec3(0.0f);

        auto* activeSet = m_ActiveViewRes ? &m_ActiveViewRes->ActiveTessInstances : nullptr;
        std::unordered_set<uint64_t> nextActiveTess;
        std::unordered_set<uint32_t> skippedGpuInstances;
        const auto* fs = m_Binding ? m_Binding->FrameState : nullptr;

        uint32_t dispCount = 0u;
        float maxDisp = 0.0f;
        float centerAccum = 0.0f;
        for (size_t mi = 0u; mi < context.World->Meshes.size(); ++mi) {
            const auto& meshInst = context.World->Meshes[mi];
            const auto& matRec = context.World->GetMaterialRecord(meshInst);
            const float instMag = std::max(meshInst.MaxDisplacementExtent, matRec.MaxDisplacementExtent);
            if (!(matRec.UsesDisplacement || instMag > 0.0f)) {
                continue;
            }
            const float effMag = (instMag > 0.0f) ? instMag : 0.25f;
            const uint64_t instKey = (meshInst.StableUUID != 0ull)
                ? static_cast<uint64_t>(meshInst.StableUUID)
                : ((1ull << 62u) | ((static_cast<uint64_t>(meshInst.EntityID) & 0xFFFFFFFFull) << 16u) |
                   static_cast<uint64_t>(mi & 0xFFFFu));

            bool keepActive = true;
            if (hasFiniteFade) {
                if (const auto* meshRec = context.World->FindMeshRecord(meshInst); meshRec && meshRec->NativeView) {
                    const glm::vec3 bmin = meshRec->NativeView->GetBoundingMin();
                    const glm::vec3 bmax = meshRec->NativeView->GetBoundingMax();
                    const glm::vec3 localCenter = 0.5f * (bmin + bmax);
                    const float localRadius = 0.5f * glm::length(bmax - bmin);
                    const glm::mat4& M = meshInst.WorldTransform;
                    const glm::vec3 worldCenter = glm::vec3(M * glm::vec4(localCenter, 1.0f));
                    const float maxScale = std::max({
                        glm::length(glm::vec3(M[0])),
                        glm::length(glm::vec3(M[1])),
                        glm::length(glm::vec3(M[2]))
                    });
                    const float worldRadius = localRadius * std::max(maxScale, 1e-4f) + effMag;
                    const float closestDist = std::max(0.0f, glm::length(worldCenter - camPos) - worldRadius);
                    const bool wasActive = activeSet && (activeSet->find(instKey) != activeSet->end());
                    const float threshold = wasActive ? exitDist : enterDist;
                    keepActive = (closestDist <= threshold);
                }
            }

            if (keepActive) {
                nextActiveTess.insert(instKey);
                ++dispCount;
                maxDisp = std::max(maxDisp, effMag);
                centerAccum += matRec.DisplacementCenter;
            } else if (fs && mi < fs->InstanceSlice.WorldMeshToInstanceIndex.size()) {
                const uint32_t gpuIdx = fs->InstanceSlice.WorldMeshToInstanceIndex[mi];
                if (gpuIdx != UINT32_MAX) {
                    skippedGpuInstances.insert(gpuIdx);
                }
            }
        }
        for (size_t bi = 0u; bi < context.World->InstancedBatches.size(); ++bi) {
            const auto& batch = context.World->InstancedBatches[bi];
            if (!batch.Visible || !batch.Instances || batch.Instances->empty()) continue;
            if (!(batch.Material.UsesDisplacement || batch.Material.MaxDisplacementExtent > 0.0f)) continue;
            const float effMag = (batch.Material.MaxDisplacementExtent > 0.0f) ? batch.Material.MaxDisplacementExtent : 0.25f;
            const uint64_t batchKey = (2ull << 62u) ^ batch.BatchId ^ (batch.OwnerId << 1u) ^ static_cast<uint64_t>(bi);

            bool keepActive = true;
            if (hasFiniteFade && glm::length(batch.BoundsMax - batch.BoundsMin) > 1e-5f) {
                const glm::vec3 center = 0.5f * (batch.BoundsMin + batch.BoundsMax);
                const float radius = 0.5f * glm::length(batch.BoundsMax - batch.BoundsMin) + effMag;
                const float closestDist = std::max(0.0f, glm::length(center - camPos) - radius);
                const bool wasActive = activeSet && (activeSet->find(batchKey) != activeSet->end());
                const float threshold = wasActive ? exitDist : enterDist;
                keepActive = (closestDist <= threshold);
            }

            if (keepActive) {
                nextActiveTess.insert(batchKey);
                const uint32_t n = static_cast<uint32_t>(batch.Instances->size());
                dispCount += n;
                maxDisp = std::max(maxDisp, effMag);
                centerAccum += batch.Material.DisplacementCenter * static_cast<float>(n);
            } else if (fs && bi < fs->InstanceSlice.WorldInstancedBatchRanges.size()) {
                const auto& range = fs->InstanceSlice.WorldInstancedBatchRanges[bi];
                for (uint32_t ii = 0u; ii < range.InstanceCount; ++ii) {
                    skippedGpuInstances.insert(range.FirstInstance + ii);
                }
            }
        }

        if (activeSet) {
            *activeSet = std::move(nextActiveTess);
        }
        if (!skippedGpuInstances.empty()) {
            for (auto& dagIn : dagInputs) {
                if (skippedGpuInstances.find(dagIn.InstanceIndex) != skippedGpuInstances.end()) {
                    dagIn.Reserved0 |= 0x10000u;
                }
            }
        }

        m_LastTessellatedInstanceCount = dispCount;
        if (dispCount == 0u || !enableSWExport || !IsSWRasterAvailable() || !m_SWRasterizer.IsTessellationReady()) {
            return 0u;
        }
        m_TessDiceActiveForFrame = true;
        m_LastTessellationActive = true;
        m_TessMaxDisplacementMagnitude = maxDisp;
        m_TessDisplacementCenter = centerAccum / static_cast<float>(dispCount);
        ioSWActive = true;
        return kDAGCutFlagEnableTessellation;
    }

    bool VisibilityBufferScenePass::TryRegisterCachedBindlessTexture(
        RHI::RHIBindlessRegistry& reg, const RHI::RHITexture* tex, uint32_t& outIdx) {
        if (!tex || !tex->IsValid()) return false;
        const auto texH = tex->GetHandle();
        const uint64_t slotAndGen = (static_cast<uint64_t>(texH.Slot) << 32u) |
                                    static_cast<uint64_t>(texH.Generation);
        auto cacheIt = m_TextureCache.find(tex);
        if (cacheIt != m_TextureCache.end() &&
            cacheIt->second.SRV == tex->GetSRV() &&
            cacheIt->second.SlotAndGen == slotAndGen &&
            cacheIt->second.Handle.IsValid()) {
            cacheIt->second.LastUsedFrame = m_CacheFrameCounter;
            outIdx = cacheIt->second.Handle.Index;
            return true;
        }
        if (cacheIt != m_TextureCache.end() &&
            RHIBindlessRegistry::IsNonFallbackTextureHandle(cacheIt->second.Handle)) {
            m_PendingTextureRetirements.push_back(cacheIt->second.Handle);
            cacheIt->second.Handle = {};
        }
        const auto h = reg.RegisterTextureAuto(*tex);
        if (h.IsValid()) {
            m_TextureCache[tex] = { h, tex->GetSRV(), slotAndGen, m_CacheFrameCounter };
            outIdx = h.Index;
            return true;
        }
        return false;
    }

    uint32_t VisibilityBufferScenePass::RegisterCachedBindlessTexture(
        RHI::RHIBindlessRegistry& reg, const RHI::RHITexture* tex) {
        uint32_t idx = 0u;
        return TryRegisterCachedBindlessTexture(reg, tex, idx) ? idx : 0u;
    }

    RHI::GPUMaterialReliefRecord VisibilityBufferScenePass::BuildGraphReliefRecord(
        RHI::RHIBindlessRegistry& reg,
        const ResolvedSurface& surface,
        uint32_t candidateHeightTexIdx,
        const RenderMaterialRecord* srcMatRec,
        RHI::GPUBindlessMaterialRecord& outMatRec) {
        RHI::GPUMaterialReliefRecord reliefRec = surface.ToBindlessReliefRecord(candidateHeightTexIdx, candidateHeightTexIdx >= 4u);
        // A graph may supply the height descriptor without an authored flat material.
        if (candidateHeightTexIdx >= 4u) reliefRec.HeightMapAndMeta.z |= RHI::kMaterialReliefFlagHasHeightTex;
        if (srcMatRec) {
            if (srcMatRec->UsesDisplacement && srcMatRec->MaxDisplacementExtent > 1e-6f) {
                outMatRec.UVAndCoat = Detail::GraphHeightUV(*srcMatRec);
                reliefRec.ReliefParams.w = srcMatRec->MaxDisplacementExtent;
                std::memcpy(&reliefRec.HeightMapAndMeta.y, &srcMatRec->DisplacementCenter, sizeof(float));
            }
            Detail::BindTerrainHeight(*srcMatRec, outMatRec, reliefRec,
                [&](const auto* tex) { return RegisterCachedBindlessTexture(reg, tex); });
        }
        return reliefRec;
    }

    RHI::BindlessResourceHandle VisibilityBufferScenePass::RegisterCachedBindlessGraphMaterial(
        RHI::RHIBindlessRegistry& reg,
        uint32_t layoutHash32,
        float graphAlphaCutoff,
        uint32_t texFlags,
        std::vector<uint8_t> paramBlock,
        const RHI::GPUMaterialReliefRecord& reliefRec,
        RHI::GPUBindlessMaterialRecord& inOutMatRec) {
        // Dicing uses both tiling components and offsets for textured surfaces.
        const uint8_t shadingMode = reliefRec.ReliefParams.w > 1e-6f ? 5u : (graphAlphaCutoff != 0.0f ? 1u : 0u);
        inOutMatRec.SheenAndSSS.w = graphAlphaCutoff;
        inOutMatRec.TextureIndices1AndMeta = {
            0u,
            layoutHash32,
            RHI::PackBindlessMaterialMeta(RHI::RHIBindlessRegistry::SamplerAniso16xIndex,
                shadingMode, static_cast<uint16_t>(texFlags)),
            1u
        };
        const uint64_t paramHash = Detail::HashGraphParamContent(layoutHash32, paramBlock) ^
            Detail::HashBindlessMaterialContent(inOutMatRec, reliefRec) ^
            (static_cast<uint64_t>(std::lround(graphAlphaCutoff * 10000.0f)) * 11400714819323198485ull);
        auto& gBucket = m_GraphParamCache[paramHash];
        for (auto& cached : gBucket) {
            if (cached.LayoutHash32 == layoutHash32 &&
                cached.ParamBytes == paramBlock &&
                Detail::BindlessMaterialContentEquals(cached.Record, inOutMatRec, cached.ReliefRecord, reliefRec) &&
                cached.MatHandle.IsValid() && cached.ParamHandle.IsValid()) {
                cached.LastUsedFrame = m_CacheFrameCounter;
                return cached.MatHandle;
            }
        }
        const RHI::GPUBindlessMaterialRecord cacheKeyRec = inOutMatRec;
        const uint32_t payloadBytes = static_cast<uint32_t>(std::max<size_t>(64u, paramBlock.size()));
        const auto paramHandle = reg.AllocateMaterialGraphParamBlock(paramBlock.data(), payloadBytes);
        if (!paramHandle.IsValid()) {
            return {};
        }
        inOutMatRec.TextureIndices1AndMeta.x = paramHandle.Index;
        const auto matHandle = reg.RegisterMaterialRecord(inOutMatRec, reliefRec);
        if (!matHandle.IsValid()) {
            reg.FreeMaterialGraphParamBlock(paramHandle, {});
            return {};
        }
        if (matHandle.Index >= 1u) {
            gBucket.push_back({
                layoutHash32,
                std::move(paramBlock),
                cacheKeyRec,
                reliefRec,
                paramHandle,
                matHandle,
                m_CacheFrameCounter
            });
            ++m_ActiveCachedMaterials;
        }
        return matHandle;
    }

} // namespace Kite::Passes
