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

#include "DecalBufferPassInternal.hpp"

#include <Kite/AssetDSL.hpp>
#include <Kite/MaterialDecalDomain.hpp>
#include <Kite/MaterialInstance.hpp>

#include <unordered_map>

namespace Kite::Passes {
    using namespace Kite::Passes::Detail;

    namespace {
        std::string ToLowerAsciiDecal(std::string_view sv) {
            std::string out(sv);
            for (char& ch : out) {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            return out;
        }

        uint32_t MapSamplerPolicyToSpace9Index(std::string_view samplerName) {
            const std::string lower = ToLowerAsciiDecal(samplerName);
            if (lower == "linearclamp" || lower == "clamp" || lower == "sharedclamp") {
                return RHI::RHIBindlessRegistry::SamplerLinearClampIndex;
            }
            if (lower == "pointrepeat" || lower == "pointwrap") {
                return RHI::RHIBindlessRegistry::SamplerPointRepeatIndex;
            }
            if (lower == "pointclamp") {
                return RHI::RHIBindlessRegistry::SamplerPointClampIndex;
            }
            if (lower == "linearmirror" || lower == "mirror") {
                return RHI::RHIBindlessRegistry::SamplerLinearMirrorIndex;
            }
            if (lower == "pointmirror") {
                return RHI::RHIBindlessRegistry::SamplerPointMirrorIndex;
            }
            if (lower == "trilinearrepeat") {
                return RHI::RHIBindlessRegistry::SamplerTrilinearRepeatIndex;
            }
            if (lower == "aniso" || lower == "aniso16x") {
                return RHI::RHIBindlessRegistry::SamplerAniso16xIndex;
            }
            return RHI::RHIBindlessRegistry::SamplerLinearRepeatIndex;
        }

        uint32_t FallbackIndexForDimension(MaterialTextureDimension dim, const RHI::RHIBindlessRegistry& bindless) {
            switch (dim) {
                case MaterialTextureDimension::TextureCube:
                    return RHI::RHIBindlessRegistry::FallbackWhiteIndex;
                case MaterialTextureDimension::Texture2DArray:
                    return RHI::RHIBindlessRegistry::FallbackWhite2DArrayIndex;
                case MaterialTextureDimension::Texture3D:
                    return RHI::RHIBindlessRegistry::FallbackWhite3DIndex;
                default:
                    return bindless.GetFallbackWhiteIndex();
            }
        }
    } // namespace

    void DecalBufferPass::SetEmissiveCompositeInputs(DecalEmissiveCompositeBinding binding) {
        m_EmissiveCompositeFrame = std::move(binding);
    }

    void DecalBufferPass::ClearEmissiveCompositeInputs() {
        m_EmissiveCompositeFrame.reset();
    }

    bool DecalBufferPass::CreateEmissiveCompositePipeline(RHI::RHIDevice& device) {
        m_EmissiveCompositeReady = false;
        const RHI::RHIShaderFormat fmt = (device.GetBackend() == RHI::RHIType::Vulkan)
            ? RHI::RHIShaderFormat::SPIRV
            : RHI::RHIShaderFormat::DXIL;
        RHI::LoadedShaderSource loaded;
        std::string loadErr;
        if (!RHI::RHIShaderLibrary::Get().LoadShader("DecalEmissiveComposite.hlsl", loaded, &loadErr)) {
            m_Diagnostic = "DecalEmissiveComposite.hlsl load failed: " + loadErr;
            KITE_CORE_ERROR("{0}", m_Diagnostic);
            return false;
        }

        auto& compiler = RHI::RHIShaderCompiler::Get();
        RHI::RHIShaderCompileDesc cd{};
        cd.Source = loaded.Source;
        cd.SourcePath = loaded.VirtualPath;
        cd.IncludeDirs = loaded.IncludeDirs;
        cd.Format = fmt;
        cd.ShaderModel = "6_0";
        cd.HLSLVersion = "2021";

        cd.Stage = RHI::RHIShaderStage::Vertex;
        cd.EntryPoint = "VSMain";
        auto vsRes = compiler.Compile(cd);
        if (!vsRes.Success || !vsRes.Bytecode.IsValid()) {
            m_Diagnostic = "DecalEmissiveComposite VSMain compile failed: " + vsRes.ErrorMessage;
            KITE_CORE_ERROR("{0}", m_Diagnostic);
            return false;
        }

        cd.Stage = RHI::RHIShaderStage::Fragment;
        cd.EntryPoint = "PSMain";
        auto psRes = compiler.Compile(cd);
        if (!psRes.Success || !psRes.Bytecode.IsValid()) {
            m_Diagnostic = "DecalEmissiveComposite PSMain compile failed: " + psRes.ErrorMessage;
            KITE_CORE_ERROR("{0}", m_Diagnostic);
            return false;
        }

        nri::DescriptorRangeDesc s0Range{
            0u, 1u, nri::DescriptorType::TEXTURE, nri::StageBits::FRAGMENT_SHADER,
            nri::DescriptorRangeBits::ALLOW_UPDATE_AFTER_SET
        };
        nri::DescriptorSetDesc s0Set{
            0u, &s0Range, 1u, nri::DescriptorSetBits::ALLOW_UPDATE_AFTER_SET
        };
        nri::PipelineLayoutDesc pl{};
        pl.rootRegisterSpace = 0u;
        pl.descriptorSets = &s0Set;
        pl.descriptorSetNum = 1u;
        pl.shaderStages = nri::StageBits::VERTEX_SHADER | nri::StageBits::FRAGMENT_SHADER;
        if (!m_EmissiveCompositeLayout.Init(pl)) {
            m_Diagnostic = "DecalEmissiveComposite layout init failed";
            return false;
        }

        m_EmissiveCompositeVS = std::move(vsRes.Bytecode);
        m_EmissiveCompositePS = std::move(psRes.Bytecode);
        m_EmissiveCompositeReady = true;
        return true;
    }

    nri::Pipeline* DecalBufferPass::GetOrCreateEmissiveCompositePSO(RHI::RHITextureFormat colorFormat) {
        if (!m_EmissiveCompositeReady || !m_EmissiveCompositeLayout.IsValid()) return nullptr;
        const uint32_t fmtKey = static_cast<uint32_t>(colorFormat);
        if (const auto it = m_EmissiveCompositePSOs.find(fmtKey); it != m_EmissiveCompositePSOs.end()) {
            return it->second;
        }
        RHI::RHIGraphicsPipelineDesc pdesc{};
        pdesc.Layout = &m_EmissiveCompositeLayout;
        pdesc.Shaders = { m_EmissiveCompositeVS, m_EmissiveCompositePS };
        pdesc.Rasterizer.CullMode = nri::CullMode::NONE;
        pdesc.DepthStencil.DepthTestEnable = false;
        pdesc.DepthStencil.DepthWriteEnable = false;
        pdesc.ColorAttachmentFormats = { RHI::ToNRIFormat(colorFormat) };
        pdesc.SampleCount = 1u;
        RHI::RHIBlendAttachmentDesc addBlend{};
        addBlend.BlendEnabled = true;
        addBlend.SrcColor = nri::BlendFactor::ONE;
        addBlend.DstColor = nri::BlendFactor::ONE;
        addBlend.ColorOp = nri::BlendOp::ADD;
        addBlend.SrcAlpha = nri::BlendFactor::ZERO;
        addBlend.DstAlpha = nri::BlendFactor::ONE;
        addBlend.AlphaOp = nri::BlendOp::ADD;
        pdesc.ColorAttachments = { addBlend };
        nri::Pipeline* pso = RHI::RHIPipelineCache::Get().GetOrCreateGraphicsPipeline(pdesc);
        if (pso) {
            m_EmissiveCompositePSOs[fmtKey] = pso;
        }
        return pso;
    }

    bool DecalBufferPass::PreResolveFrameDecals(const RenderWorld& world,
                                               const std::vector<uint32_t>& activeDecalIndices,
                                               MaterialTextureCache* materialTextures,
                                               bool& outHasEmissiveDecals) {
        outHasEmissiveDecals = false;
        if (!m_Initialized || !m_ComputeReady) return false;
        for (const uint32_t idx : activeDecalIndices) {
            if (idx >= world.Decals.size()) continue;
            const RenderDecalVolume& decal = world.Decals[idx];
            if (!decal.AffectStaticMeshes && !decal.AffectSkeletalMeshes) continue;
            const CachedDecalMaterial* entry = nullptr;
            std::string diag;
            if (ResolveDecalMaterial(decal, materialTextures, entry, diag) && entry && entry->IsFullGraph && entry->HasEmissive) {
                outHasEmissiveDecals = true;
            }
        }
        auto& bindless = RHI::RHIBindlessRegistry::Get();
        if (bindless.IsInitialized() && bindless.HasPendingHeapUploads()) {
            (void)bindless.FlushMaterialHeap();
        }
        return true;
    }

    bool DecalBufferPass::ResolveDecalMaterial(const RenderDecalVolume& decal,
                                               MaterialTextureCache* materialTextures,
                                               const CachedDecalMaterial*& outEntry,
                                               std::string& outDiagnostic) {
        outEntry = nullptr;
        outDiagnostic.clear();

        if (decal.MaterialPath.empty()) {
            outDiagnostic = "DECAL_MAT_MISSING: decal has no MaterialPath; leaving base surface unchanged";
            return false;
        }
        auto& bindless = RHI::RHIBindlessRegistry::Get();
        if (!bindless.IsInitialized()) {
            outDiagnostic = "decal_requires_bindless_space9_tier1";
            return false;
        }

        const uint64_t srcGen = (FileSystem::GetSourceGeneration() * 1315423911ull) ^ FileSystem::GetContentRevision();
        const uint64_t bGen = bindless.GetInitGeneration();
        if (bGen != m_CachedBindlessGen) {
            RetireMaterialCache(m_LastSubmittedToken);
            m_ReportedDiagnostics.clear();
            m_CachedBindlessGen = bGen;
            m_CachedSourceGen = srcGen;
        } else if (srcGen != m_CachedSourceGen) {
            m_ReportedDiagnostics.clear();
            m_CachedSourceGen = srcGen;
        }

        auto statMatches = [](const FileSystem::FileStatResult& a, const FileSystem::FileStatResult& b) {
            return a.Exists == b.Exists && a.IsRegularFile == b.IsRegularFile &&
                   a.Size == b.Size && a.LastWriteTicks == b.LastWriteTicks &&
                   a.WriteRevision == b.WriteRevision;
        };

        auto existingIt = m_MaterialCache.find(decal.MaterialPath);
        if (existingIt != m_MaterialCache.end()) {
            bool unchanged = (existingIt->second.ResolvedSourceGen == srcGen);
            if (unchanged && !existingIt->second.ResolvedPath.empty()) {
                const auto curStat = FileSystem::StatFile(existingIt->second.ResolvedPath);
                unchanged = statMatches(curStat, existingIt->second.LastStat);
            }
            if (unchanged) {
                if (!existingIt->second.Eligible) {
                    outDiagnostic = existingIt->second.Diagnostic;
                    return false;
                }
                if (existingIt->second.IsFullGraph) {
                    if (existingIt->second.GraphComputePSO && existingIt->second.GraphParamHandle.IsValid()) {
                        outEntry = &existingIt->second;
                        outDiagnostic = existingIt->second.Diagnostic;
                        return true;
                    }
                } else {
                    const uint32_t idx = bindless.ResolveMaterialIndex(existingIt->second.MaterialHandle);
                    if (idx != 0u && existingIt->second.MaterialHandle.IsValid()) {
                        outEntry = &existingIt->second;
                        outDiagnostic = existingIt->second.Diagnostic;
                        return true;
                    }
                }
                RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
                m_MaterialCache.erase(existingIt);
                existingIt = m_MaterialCache.end();
            } else {
                m_ReportedDiagnostics.clear();
            }
        }

        std::filesystem::path resolved = FileSystem::ResolveAssetPath(PathFromUtf8(decal.MaterialPath));
        if (resolved.empty() || !FileSystem::Exists(resolved)) {
            const auto rawPath = PathFromUtf8(decal.MaterialPath);
            if (FileSystem::Exists(rawPath)) {
                resolved = rawPath;
            }
        }
        const FileSystem::FileStatResult currentStat = (!resolved.empty())
            ? FileSystem::StatFile(resolved) : FileSystem::FileStatResult{};

        auto retainPriorOnReloadFailure = [&](const std::string& failureReason) -> bool {
            if (existingIt == m_MaterialCache.end() || !existingIt->second.Eligible) return false;
            if (existingIt->second.IsFullGraph) {
                if (!existingIt->second.GraphComputePSO || !existingIt->second.GraphParamHandle.IsValid()) return false;
            } else {
                if (!existingIt->second.MaterialHandle.IsValid() ||
                    bindless.ResolveMaterialIndex(existingIt->second.MaterialHandle) == 0u) return false;
            }
            existingIt->second.ResolvedSourceGen = srcGen;
            if (!resolved.empty()) {
                existingIt->second.ResolvedPath = resolved;
                existingIt->second.LastStat = currentStat;
            } else {
                existingIt->second.LastStat = {};
            }
            outDiagnostic = "DECAL_MAT_RELOAD_RETAINED: " + failureReason;
            outEntry = &existingIt->second;
            return true;
        };

        CachedDecalMaterial candidate{};
        candidate.ResolvedSourceGen = srcGen;
        candidate.ResolvedPath = resolved;
        candidate.LastStat = currentStat;

        if (resolved.empty() || !FileSystem::Exists(resolved)) {
            const std::string failDiag = "DECAL_MAT_MISSING: Material asset not found: " + decal.MaterialPath;
            if (retainPriorOnReloadFailure(failDiag)) return true;
            candidate.Eligible = false;
            candidate.Diagnostic = failDiag;
            outDiagnostic = candidate.Diagnostic;
            m_MaterialCache.insert_or_assign(decal.MaterialPath, std::move(candidate));
            return false;
        }

        const std::string sourceText = FileSystem::ReadTextFile(resolved);
        MaterialGraphDocument graphDoc{};
        std::unordered_map<std::string, MaterialValue> scalarOverrides;
        std::map<std::string, std::string> textureOverrides;
        bool isGraphOrInstance = false;

        AssetDocument parsedAsset{};
        std::string parseErr;
        if (AssetDSL::ParseSource(sourceText, parsedAsset, &parseErr) && parsedAsset.Root) {
            if (parsedAsset.Kind == AssetKind::MaterialInstance) {
                MaterialInstanceDocument instDoc{};
                MaterialGraphDiagnostic instErr{};
                ResolvedMaterialInstance resolvedInst{};
                if (MaterialInstanceCodec::Parse(sourceText, instDoc, &instErr) &&
                    MaterialInstanceResolver::Resolve(instDoc, decal.MaterialPath, MaterialInstanceResolver::DefaultFileLookup, resolvedInst, &instErr)) {
                    graphDoc = resolvedInst.EffectiveMasterGraph;
                    for (const auto& [k, v] : resolvedInst.EffectiveScalarOverrides) {
                        scalarOverrides[k] = v;
                    }
                    textureOverrides = resolvedInst.EffectiveTextureOverrides;
                    isGraphOrInstance = true;
                }
            } else if (parsedAsset.Kind == AssetKind::Material) {
                const std::string matType = ToLowerAsciiDecal(parsedAsset.Root->GetString("type", ""));
                if (matType == "graph") {
                    MaterialGraphDiagnostic mgErr{};
                    if (MaterialGraph::Parse(sourceText, graphDoc, &mgErr)) {
                        isGraphOrInstance = true;
                    }
                }
            }
        }

        DecalExecutionPath execPath = DecalExecutionPath::FastPath;
        DecalMaterialEligibility fastElig{};
        MaterialGraphDiagnostic pathErr{};
        if (isGraphOrInstance) {
            execPath = ResolveDeferredDecalExecutionPath(
                graphDoc, &fastElig, &pathErr,
                MaterialNodeRegistry::Builtins(), MaterialHLSLRegistry::Builtins(),
                scalarOverrides.empty() ? nullptr : &scalarOverrides);
            if (execPath == DecalExecutionPath::Ineligible) {
                const std::string failDiag = !fastElig.DiagnosticCode.empty()
                    ? (fastElig.DiagnosticCode + ": " + decal.MaterialPath + ": " + fastElig.Reason)
                    : ((pathErr.Code.empty() ? "DECAL_MAT_INELIGIBLE" : pathErr.Code) + std::string(": ") + decal.MaterialPath + ": " + pathErr.Message);
                if (retainPriorOnReloadFailure(failDiag)) return true;
                candidate.Eligible = false;
                candidate.Diagnostic = failDiag;
                outDiagnostic = candidate.Diagnostic;
                m_MaterialCache.insert_or_assign(decal.MaterialPath, std::move(candidate));
                return false;
            }
        }

        if (execPath == DecalExecutionPath::FullGraph) {
            const auto& device = RHI::RHIDevice::Get();
            const RHI::RHIShaderFormat fmt = (device.GetBackend() == RHI::RHIType::Vulkan)
                ? RHI::RHIShaderFormat::SPIRV
                : RHI::RHIShaderFormat::DXIL;
            CompiledMaterialGraphProgram compiled{};
            MaterialGraphDiagnostic compErr{};
            if (!MaterialGraphProgram::Compile(graphDoc, fmt, compiled, &compErr) ||
                !compiled.DeferredDecalCompute.IsValid()) {
                const std::string failDiag = "DECAL_MAT_COMPILE_FAILED: " + decal.MaterialPath + ": " + compErr.Message;
                if (retainPriorOnReloadFailure(failDiag)) return true;
                candidate.Eligible = false;
                candidate.Diagnostic = failDiag;
                outDiagnostic = candidate.Diagnostic;
                m_MaterialCache.insert_or_assign(decal.MaterialPath, std::move(candidate));
                return false;
            }

            RHI::RHIComputePipelineDesc pdesc{};
            pdesc.Layout = &m_ProjectLayout;
            pdesc.ComputeShader = compiled.DeferredDecalCompute;
            nri::Pipeline* pso = RHI::RHIPipelineCache::Get().GetOrCreateComputePipeline(pdesc);
            if (!pso) {
                const std::string failDiag = "DECAL_MAT_PSO_FAILED: failed creating compute pipeline for " + decal.MaterialPath;
                if (retainPriorOnReloadFailure(failDiag)) return true;
                candidate.Eligible = false;
                candidate.Diagnostic = failDiag;
                outDiagnostic = candidate.Diagnostic;
                m_MaterialCache.insert_or_assign(decal.MaterialPath, std::move(candidate));
                return false;
            }

            const uint32_t headerBytes = std::max(64u, compiled.Graph.BindlessHeaderBytes);
            const uint32_t payloadBytes = std::max(headerBytes, compiled.Graph.ComputeParamPayloadBytes);
            std::vector<uint8_t> payload(payloadBytes, 0u);

            const uint32_t texSlotCount = (headerBytes >= 128u) ? 16u : 8u;
            for (uint32_t sIdx = 0u; sIdx < texSlotCount; ++sIdx) {
                const uint32_t defTex = bindless.GetFallbackWhiteIndex();
                const uint32_t defSmp = RHI::RHIBindlessRegistry::SamplerLinearRepeatIndex;
                const uint32_t texOffset = (sIdx < 8u) ? (sIdx * 4u) : (64u + (sIdx - 8u) * 4u);
                const uint32_t smpOffset = (sIdx < 8u) ? (32u + sIdx * 4u) : (96u + (sIdx - 8u) * 4u);
                std::memcpy(payload.data() + texOffset, &defTex, sizeof(uint32_t));
                std::memcpy(payload.data() + smpOffset, &defSmp, sizeof(uint32_t));
            }

            for (const auto& texBinding : compiled.Graph.Textures) {
                const uint32_t slot = texBinding.Binding;
                if (slot >= texSlotCount) continue;

                std::string resolvedTexPath = texBinding.Path;
                if (!texBinding.ParameterName.empty()) {
                    const auto ovIt = textureOverrides.find(texBinding.ParameterName);
                    if (ovIt != textureOverrides.end() && !ovIt->second.empty()) {
                        resolvedTexPath = ovIt->second;
                    }
                }

                uint32_t domIdx = FallbackIndexForDimension(texBinding.Dimension, bindless);
                if (!resolvedTexPath.empty() && materialTextures) {
                    std::string texDiag;
                    const bool isSRGB = (texBinding.ColorSpace == "sRGB");
                    auto tex = materialTextures->Get(resolvedTexPath, isSRGB, &texDiag);
                    if (tex && tex->IsValid() && texDiag.empty()) {
                        RHI::BindlessResourceHandle th{};
                        switch (texBinding.Dimension) {
                            case MaterialTextureDimension::TextureCube:
                                th = bindless.RegisterCubeTexture(*tex);
                                break;
                            case MaterialTextureDimension::Texture2DArray:
                                th = bindless.RegisterTexture2DArray(*tex);
                                break;
                            case MaterialTextureDimension::Texture3D:
                                th = bindless.RegisterTexture3D(*tex);
                                break;
                            default:
                                th = bindless.RegisterTextureHandle(*tex);
                                break;
                        }
                        if (th.IsValid()) {
                            domIdx = bindless.ResolveTextureDomainIndex(th);
                            candidate.TextureHandles.push_back(th);
                            candidate.TextureLeases.push_back(std::move(tex));
                        }
                    } else if (!texDiag.empty()) {
                        if (!candidate.Diagnostic.empty()) candidate.Diagnostic += "; ";
                        candidate.Diagnostic += texDiag;
                    }
                }

                const uint32_t smpIdx = MapSamplerPolicyToSpace9Index(texBinding.Sampler);
                const uint32_t texOffset = (slot < 8u) ? (slot * 4u) : (64u + (slot - 8u) * 4u);
                const uint32_t smpOffset = (slot < 8u) ? (32u + slot * 4u) : (96u + (slot - 8u) * 4u);
                std::memcpy(payload.data() + texOffset, &domIdx, sizeof(uint32_t));
                std::memcpy(payload.data() + smpOffset, &smpIdx, sizeof(uint32_t));
            }

            for (const auto& field : compiled.Graph.ComputeParamLayout) {
                if (field.ByteSize == 0u || field.ByteOffset + field.ByteSize > payload.size()) continue;
                bool wrote = false;
                if (const auto ovIt = scalarOverrides.find(field.Name); ovIt != scalarOverrides.end() && ovIt->second.Type == field.Type) {
                    const size_t copyBytes = (std::min)(static_cast<size_t>(field.ByteSize), ovIt->second.Components.size() * sizeof(float));
                    if (copyBytes > 0u) {
                        std::memcpy(payload.data() + field.ByteOffset, ovIt->second.Components.data(), copyBytes);
                        wrote = true;
                    }
                }
                if (!wrote) {
                    for (const auto& defP : compiled.Graph.Parameters) {
                        if (defP.Name == field.Name && !defP.Default.Components.empty()) {
                            const size_t copyBytes = (std::min)(static_cast<size_t>(field.ByteSize), defP.Default.Components.size() * sizeof(float));
                            std::memcpy(payload.data() + field.ByteOffset, defP.Default.Components.data(), copyBytes);
                            break;
                        }
                    }
                }
            }

            const auto paramH = bindless.AllocateMaterialGraphParamBlock(payload.data(), payloadBytes);
            if (!paramH.IsValid()) {
                for (const auto& th : candidate.TextureHandles) {
                    if (th.IsValid()) (void)bindless.UnregisterTextureDeferred(th, m_LastSubmittedToken);
                }
                candidate.TextureHandles.clear();
                candidate.TextureLeases.clear();
                const std::string failDiag = "DECAL_MAT_PARAM_HEAP_FULL: failed allocating g_MaterialGraphParamHeap block";
                if (retainPriorOnReloadFailure(failDiag)) return true;
                candidate.Eligible = false;
                candidate.Diagnostic = failDiag;
                outDiagnostic = candidate.Diagnostic;
                m_MaterialCache.insert_or_assign(decal.MaterialPath, std::move(candidate));
                return false;
            }

            uint32_t nextGen = 1u;
            if (existingIt != m_MaterialCache.end()) {
                if (existingIt->second.Eligible) {
                    nextGen = std::max(1u, existingIt->second.MaterialGeneration + 1u);
                }
                RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
            }

            candidate.Eligible = true;
            candidate.IsFullGraph = true;
            candidate.GraphParamHandle = paramH;
            candidate.GraphParamByteOffset = paramH.Index;
            candidate.MaterialGeneration = nextGen;
            candidate.DecalOutputMask = graphDoc.Decal.OutputMask;
            candidate.DecalSortPriority = graphDoc.Decal.SortPriority;
            candidate.HasEmissive = compiled.HasDecalEmissive;
            candidate.GraphComputePSO = pso;
            outDiagnostic = candidate.Diagnostic;
            auto inserted = m_MaterialCache.insert_or_assign(decal.MaterialPath, std::move(candidate));
            outEntry = &inserted.first->second;
            return true;
        }

        // Fast-path extraction (legacy Surface/flat materials or fixed-record non-emissive DeferredDecal)
        DecalExtractedMaterialRecord extracted{};
        MaterialGraphDiagnostic mgDiag{};
        uint32_t failedTexFlagMask = 0u;
        auto resolver = [&](const std::string& texPath, uint32_t slotIndex, uint32_t fallbackIdx) -> uint32_t {
            if (texPath.empty() || !materialTextures) {
                return fallbackIdx;
            }
            std::string texDiag;
            const bool isSRGB = (slotIndex == 0u);
            auto tex = materialTextures->Get(texPath, isSRGB, &texDiag);
            if (!texDiag.empty()) {
                if (!candidate.Diagnostic.empty()) candidate.Diagnostic += "; ";
                candidate.Diagnostic += texDiag;
            }
            if (!tex || !tex->IsValid() || !texDiag.empty()) {
                if (slotIndex == 1u) failedTexFlagMask |= kVisMaterialFlagHasNormalTex;
                else if (slotIndex == 2u) failedTexFlagMask |= (kVisMaterialFlagHasRoughTex | kVisMaterialFlagPackedORM);
                else if (slotIndex == 3u) failedTexFlagMask |= kVisMaterialFlagHasMetalTex;
                else if (slotIndex == 4u) failedTexFlagMask |= kVisMaterialFlagHasAOTex;
                else if (slotIndex == 5u) failedTexFlagMask |= kVisMaterialFlagHasEmissiveTex;
                return fallbackIdx;
            }
            const auto h = bindless.RegisterTextureHandle(*tex);
            if (!h.IsValid()) {
                return fallbackIdx;
            }
            candidate.TextureHandles.push_back(h);
            candidate.TextureLeases.push_back(std::move(tex));
            return h.Index;
        };

        const bool extractOk = isGraphOrInstance
            ? MaterialGraphProgram::ExtractDecalMaterialRecord(
                  graphDoc, extracted, &mgDiag, resolver,
                  bindless.GetFallbackWhiteIndex(), bindless.GetFallbackFlatNormalIndex(),
                  bindless.GetFallbackHalfRoughnessIndex(), bindless.GetFallbackBlackIndex(),
                  scalarOverrides.empty() ? nullptr : &scalarOverrides,
                  MaterialNodeRegistry::Builtins(), MaterialHLSLRegistry::Builtins())
            : MaterialGraphProgram::ExtractDecalMaterialRecord(
                  sourceText, extracted, &mgDiag, resolver,
                  bindless.GetFallbackWhiteIndex(), bindless.GetFallbackFlatNormalIndex(),
                  bindless.GetFallbackHalfRoughnessIndex(), bindless.GetFallbackBlackIndex());

        if (!extractOk) {
            const std::string failDiag = extracted.Eligibility.DiagnosticCode.empty()
                ? ("DECAL_MAT_INELIGIBLE: " + decal.MaterialPath + ": " + mgDiag.Message)
                : (extracted.Eligibility.DiagnosticCode + ": " + decal.MaterialPath + ": " + extracted.Eligibility.Reason);
            for (const auto& texH : candidate.TextureHandles) {
                if (texH.IsValid()) (void)bindless.UnregisterTextureDeferred(texH, m_LastSubmittedToken);
            }
            candidate.TextureHandles.clear();
            candidate.TextureLeases.clear();
            if (retainPriorOnReloadFailure(failDiag)) return true;
            candidate.Eligible = false;
            candidate.Diagnostic = failDiag;
            outDiagnostic = candidate.Diagnostic;
            m_MaterialCache.insert_or_assign(decal.MaterialPath, std::move(candidate));
            return false;
        }

        if (failedTexFlagMask != 0u) {
            uint32_t meta = extracted.BindlessRecord.TextureIndices1AndMeta.z;
            const uint32_t sampler = meta & 0xFFu;
            const uint32_t mode = (meta >> 8u) & 0xFFu;
            const uint16_t flags = static_cast<uint16_t>(((meta >> 16u) & 0xFFFFu) & ~failedTexFlagMask);
            extracted.BindlessRecord.TextureIndices1AndMeta.z = RHI::PackBindlessMaterialMeta(
                static_cast<uint8_t>(sampler), static_cast<uint8_t>(mode), flags);
        }

        const auto matHandle = bindless.RegisterMaterialRecord(extracted.BindlessRecord);
        if (!matHandle.IsValid()) {
            for (const auto& texH : candidate.TextureHandles) {
                if (texH.IsValid()) (void)bindless.UnregisterTextureDeferred(texH, m_LastSubmittedToken);
            }
            candidate.TextureHandles.clear();
            candidate.TextureLeases.clear();
            const std::string failDiag = "DECAL_MAT_HEAP_FULL: failed allocating space9 GPUBindlessMaterialRecord";
            if (retainPriorOnReloadFailure(failDiag)) return true;
            candidate.Eligible = false;
            candidate.Diagnostic = failDiag;
            outDiagnostic = candidate.Diagnostic;
            m_MaterialCache.insert_or_assign(decal.MaterialPath, std::move(candidate));
            return false;
        }

        uint32_t nextGen = 1u;
        if (existingIt != m_MaterialCache.end()) {
            if (existingIt->second.Eligible) {
                nextGen = std::max(1u, existingIt->second.MaterialGeneration + 1u);
            }
            RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
        }

        candidate.Eligible = true;
        candidate.IsFullGraph = false;
        candidate.MaterialHandle = matHandle;
        candidate.MaterialUVScale = extracted.Eligibility.Extracted.UVScale;
        candidate.MaterialUVOffset = extracted.Eligibility.Extracted.UVOffset;
        candidate.MaterialGeneration = nextGen;
        candidate.DecalOutputMask = isGraphOrInstance
            ? graphDoc.Decal.OutputMask
            : static_cast<uint32_t>(MaterialDecalOutputMask::All);
        candidate.DecalSortPriority = isGraphOrInstance ? graphDoc.Decal.SortPriority : 0;
        candidate.HasEmissive = false;
        outDiagnostic = candidate.Diagnostic;
        auto inserted = m_MaterialCache.insert_or_assign(decal.MaterialPath, std::move(candidate));
        outEntry = &inserted.first->second;
        return true;
    }

    // -------------------------------------------------------------------------
    // EmissiveCompositeStagePass
    // -------------------------------------------------------------------------
    RenderPassResult DecalBufferPass::EmissiveCompositeStagePass::Configure(const RenderPassContext& context) {
        if (!m_Owner.m_EmissiveCompositeFrame.has_value() ||
            !m_Owner.m_EmissiveCompositeFrame->Enabled ||
            !m_Owner.m_EmissiveCompositeReady ||
            !context.Capabilities.NativeRHI) {
            return { RenderPassStatus::Disabled, "DecalEmissiveComposite: disabled or zero emissive decals" };
        }
        const auto& e = *m_Owner.m_EmissiveCompositeFrame;
        if (!e.DBufferEmissiveTex || !e.DBufferEmissiveTex->IsValid() || !e.DBufferEmissiveTex->GetSRV() ||
            e.DBufferEmissiveRes == UINT32_MAX || e.EmissiveTargetRes == UINT32_MAX || !e.EmissiveTargetRTV) {
            return RenderPassResult::Failed("DecalEmissiveComposite: missing DBufferEmissive or HDR target");
        }
        if (m_Owner.m_ActiveSlot >= m_Owner.m_Slots.size() || !m_Owner.m_Slots[m_Owner.m_ActiveSlot].EmissiveCompositeSet) {
            return RenderPassResult::Failed("DecalEmissiveComposite: missing active descriptor set");
        }
        return {};
    }

    void DecalBufferPass::EmissiveCompositeStagePass::Declare(RenderGraph& graph) {
        if (!m_Owner.m_EmissiveCompositeFrame.has_value() || !m_Owner.m_EmissiveCompositeFrame->Enabled) return;
        const auto& e = *m_Owner.m_EmissiveCompositeFrame;
        graph.AddPass(GetName(), {
            { e.DBufferEmissiveRes, RHI::RHIResourceLayout::ShaderResource, RenderGraph::Access::Read },
            { e.EmissiveTargetRes, RHI::RHIResourceLayout::ColorAttachment, RenderGraph::Access::ReadWrite, RenderGraph::Load::Load, RenderGraph::Store::Preserve }
        });
    }

    RenderPassResult DecalBufferPass::EmissiveCompositeStagePass::Prepare(const RenderPassContext& context) {
        m_Recorder.Reset(&context);
        if (!m_Owner.m_EmissiveCompositeFrame.has_value() || !m_Owner.m_EmissiveCompositeFrame->Enabled ||
            m_Owner.m_ActiveSlot >= m_Owner.m_Slots.size()) {
            return {};
        }
        const auto& e = *m_Owner.m_EmissiveCompositeFrame;
        auto& slot = m_Owner.m_Slots[m_Owner.m_ActiveSlot];
        const std::array<nri::Descriptor*, 1> srvs{ e.DBufferEmissiveTex->GetSRV() };
        if (!slot.Pool.UpdateTextureRange(slot.EmissiveCompositeSet, 0u, 0u, srvs)) {
            return RenderPassResult::Failed("DecalEmissiveComposite: failed updating texture descriptor");
        }
        return {};
    }

    RenderPassResult DecalBufferPass::EmissiveCompositeStagePass::Record(const RenderPassContext& context) {
        if (!m_Owner.m_EmissiveCompositeFrame.has_value() || !m_Owner.m_EmissiveCompositeFrame->Enabled ||
            !context.Commands || m_Owner.m_ActiveSlot >= m_Owner.m_Slots.size()) {
            return RenderPassResult::Failed("DecalEmissiveComposite: missing record inputs");
        }
        const auto& e = *m_Owner.m_EmissiveCompositeFrame;
        nri::Pipeline* pso = m_Owner.GetOrCreateEmissiveCompositePSO(e.EmissiveTargetFormat);
        if (!pso) {
            return RenderPassResult::Failed("DecalEmissiveComposite: failed creating additive PSO");
        }
        m_Recorder.SetContext(&context);
        if (!m_Recorder.BeginPass(GetName())) {
            return RenderPassResult::Failed("DecalEmissiveComposite: RenderGraph BeginPass failed");
        }

        auto& cmd = *context.Commands;
        auto& slot = m_Owner.m_Slots[m_Owner.m_ActiveSlot];
        cmd.KeepAlive(slot.Pool.AcquireLease());

        nri::AttachmentDesc colorAttach{};
        colorAttach.descriptor = e.EmissiveTargetRTV;
        colorAttach.loadOp = nri::LoadOp::LOAD;
        colorAttach.storeOp = nri::StoreOp::STORE;
        nri::RenderingDesc renderDesc{};
        renderDesc.colors = &colorAttach;
        renderDesc.colorNum = 1u;
        m_Recorder.BeginRendering(renderDesc);

        const uint32_t w = std::max(1u, e.Width);
        const uint32_t h = std::max(1u, e.Height);
        cmd.SetViewport({ 0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f });
        cmd.SetScissor({ 0, 0, static_cast<nri::Dim_t>(w), static_cast<nri::Dim_t>(h) });
        cmd.SetPipelineLayout(nri::BindPoint::GRAPHICS, m_Owner.m_EmissiveCompositeLayout);
        cmd.SetPipeline(pso);
        slot.Pool.Bind(cmd.GetNative());
        RHI::RHIDescriptorPool::BindDescriptorSet(cmd.GetNative(), 0u, slot.EmissiveCompositeSet, nri::BindPoint::GRAPHICS);
        cmd.Draw(3u, 1u, 0u, 0u);
        m_Recorder.EndRendering();

        if (e.DrawCallCount) {
            ++(*e.DrawCallCount);
        }
        return {};
    }

    void DecalBufferPass::EmissiveCompositeStagePass::Finalize(const RenderPassContext&, const RenderPassResult&) {
        m_Recorder.EndRendering();
        m_Recorder.Reset();
        m_Owner.ClearEmissiveCompositeInputs();
    }

} // namespace Kite::Passes
