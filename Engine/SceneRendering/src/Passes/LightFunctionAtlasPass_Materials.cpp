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

#include "LightFunctionAtlasPass.hpp"

#include <Kite/AssetDSL.hpp>
#include <Kite/Log.hpp>
#include <Kite/MaterialInstance.hpp>
#include <Kite/Path.hpp>
#include <Kite/RHI/RHIPipeline.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace Kite::Passes {
namespace {

    std::string ToLowerAsciiLF(std::string_view s) {
        std::string out(s);
        for (char& c : out) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return out;
    }

    uint32_t MapSamplerPolicyToSpace9IndexLF(const std::string& policy) {
        const std::string low = ToLowerAsciiLF(policy);
        if (low == "pointrepeat" || low == "point_wrap" || low == "pointwrap") {
            return RHI::RHIBindlessRegistry::SamplerPointRepeatIndex;
        }
        if (low == "pointclamp" || low == "point_clamp") {
            return RHI::RHIBindlessRegistry::SamplerPointClampIndex;
        }
        if (low == "pointmirror" || low == "point_mirror") {
            return RHI::RHIBindlessRegistry::SamplerPointMirrorIndex;
        }
        if (low == "linearclamp" || low == "linear_clamp") {
            return RHI::RHIBindlessRegistry::SamplerLinearClampIndex;
        }
        if (low == "linearmirror" || low == "linear_mirror") {
            return RHI::RHIBindlessRegistry::SamplerLinearMirrorIndex;
        }
        if (low == "anisotropicclamp" || low == "aniso_clamp") {
            return RHI::RHIBindlessRegistry::SamplerLinearClampIndex;
        }
        if (low == "anisotropic" || low == "anisotropicrepeat" || low == "aniso" || low == "aniso16x") {
            return RHI::RHIBindlessRegistry::SamplerAniso16xIndex;
        }
        return RHI::RHIBindlessRegistry::SamplerLinearRepeatIndex;
    }

    uint32_t FallbackIndexForDimensionLF(MaterialTextureDimension dim, const RHI::RHIBindlessRegistry& bindless) {
        (void)bindless;
        switch (dim) {
            case MaterialTextureDimension::TextureCube:    return 0u;
            case MaterialTextureDimension::Texture2DArray: return RHI::RHIBindlessRegistry::FallbackWhite2DArrayIndex;
            case MaterialTextureDimension::Texture3D:      return RHI::RHIBindlessRegistry::FallbackWhite3DIndex;
            default:                                       return RHI::RHIBindlessRegistry::FallbackWhiteIndex;
        }
    }

    uint64_t MixMaterialHash(uint64_t h, uint64_t v) noexcept {
        h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        return h;
    }

} // namespace

    void LightFunctionAtlasPass::RetireMaterialEntry(CachedLightFunctionMaterial& entry, RHI::RHICompletionToken token) {
        auto& bindless = RHI::RHIBindlessRegistry::Get();
        if (bindless.IsInitialized()) {
            if (entry.GraphParamHandle.IsValid()) {
                (void)bindless.FreeMaterialGraphParamBlock(entry.GraphParamHandle, token);
            }
            for (const auto& texH : entry.TextureHandles) {
                if (!texH.IsValid()) continue;
                switch (texH.Domain) {
                    case RHI::BindlessResourceDomain::TextureCube:
                        (void)bindless.UnregisterCubeTextureDeferred(texH, token);
                        break;
                    case RHI::BindlessResourceDomain::Texture2DArray:
                        (void)bindless.UnregisterTexture2DArrayDeferred(texH, token);
                        break;
                    case RHI::BindlessResourceDomain::Texture3D:
                        (void)bindless.UnregisterTexture3DDeferred(texH, token);
                        break;
                    default:
                        (void)bindless.UnregisterTextureDeferred(texH, token);
                        break;
                }
            }
        }
        if (!entry.TextureLeases.empty()) {
            if (token) {
                m_RetiredLeases.push_back({ token, std::move(entry.TextureLeases) });
            } else {
                entry.TextureLeases.clear();
            }
        }
        entry.GraphParamHandle = {};
        entry.GraphParamByteOffset = 0u;
        entry.ComputePSO = nullptr;
        entry.TextureHandles.clear();
    }

    void LightFunctionAtlasPass::RetireAllResources(RHI::RHICompletionToken token) {
        for (auto& [key, entry] : m_MaterialCache) {
            (void)key;
            RetireMaterialEntry(entry, token);
        }
        m_MaterialCache.clear();

        auto& bindless = RHI::RHIBindlessRegistry::Get();
        for (auto& slot : m_Slots) {
            if (bindless.IsInitialized() && slot.BindlessHandle.IsValid()) {
                (void)bindless.UnregisterTextureDeferred(slot.BindlessHandle, token);
            }
            slot.BindlessHandle = {};
            slot.BindlessIndex = 0u;
            slot.HasRenderedOnce = false;
            slot.InUse = false;
            if (slot.Texture) {
                if (token) {
                    m_RetiredLeases.push_back({ token, { std::move(slot.Texture) } });
                } else {
                    slot.Texture.reset();
                }
            }
        }
    }

    void LightFunctionAtlasPass::PollRetiredLeases() {
        if (!m_Device || m_RetiredLeases.empty()) return;
        m_RetiredLeases.erase(
            std::remove_if(m_RetiredLeases.begin(), m_RetiredLeases.end(),
                [&](const RetiredLeaseGroup& g) { return !g.Token || m_Device->IsCompleted(g.Token); }),
            m_RetiredLeases.end());
    }

    bool LightFunctionAtlasPass::ResolveLightFunctionMaterial(const std::string& materialPath,
                                                              MaterialTextureCache* materialTextures,
                                                              const CustomProgramCache* programCache,
                                                              const CachedLightFunctionMaterial*& outEntry,
                                                              std::string& outDiagnostic) {
        outEntry = nullptr;
        outDiagnostic.clear();
        if (materialPath.empty() || !m_Device) {
            return false;
        }
        auto& bindless = RHI::RHIBindlessRegistry::Get();
        if (!bindless.IsInitialized()) {
            outDiagnostic = "LF_REQUIRES_BINDLESS: space9 bindless required for LightFunction domain";
            return false;
        }

        const uint64_t srcGen = (FileSystem::GetSourceGeneration() * 1315423911ull) ^ FileSystem::GetContentRevision();
        MaterialGraphDocument publishedDoc{};
        uint64_t publishedRev = 0ull;
        const bool hasPublished = programCache && programCache->FindPublishedMaterialGraph(materialPath, publishedDoc, &publishedRev);

        auto existingIt = m_MaterialCache.find(materialPath);
        if (existingIt != m_MaterialCache.end()) {
            bool unchanged = false;
            if (hasPublished) {
                unchanged = (existingIt->second.PublishedRevision == publishedRev && publishedRev != 0ull);
            } else {
                unchanged = (existingIt->second.PublishedRevision == 0ull && existingIt->second.ResolvedSourceGen == srcGen);
                if (unchanged && !existingIt->second.ResolvedPath.empty()) {
                    const auto curStat = FileSystem::StatFile(existingIt->second.ResolvedPath);
                    const auto& prev = existingIt->second.LastStat;
                    unchanged = curStat.Exists == prev.Exists && curStat.IsRegularFile == prev.IsRegularFile &&
                                curStat.Size == prev.Size && curStat.LastWriteTicks == prev.LastWriteTicks &&
                                curStat.WriteRevision == prev.WriteRevision;
                }
            }
            if (unchanged) {
                if (!existingIt->second.Eligible) {
                    outDiagnostic = existingIt->second.Diagnostic;
                    return false;
                }
                if (existingIt->second.ComputePSO && existingIt->second.GraphParamHandle.IsValid()) {
                    outEntry = &existingIt->second;
                    return true;
                }
            }
        }

        CachedLightFunctionMaterial candidate{};
        candidate.ResolvedSourceGen = srcGen;
        candidate.PublishedRevision = hasPublished ? publishedRev : 0ull;

        MaterialGraphDocument graphDoc{};
        std::unordered_map<std::string, MaterialValue> scalarOverrides;
        std::map<std::string, std::string> textureOverrides;

        if (hasPublished) {
            graphDoc = std::move(publishedDoc);
        } else {
            std::filesystem::path resolved = FileSystem::ResolveAssetPath(PathFromUtf8(materialPath));
            if (resolved.empty() || !FileSystem::Exists(resolved)) {
                const auto rawPath = PathFromUtf8(materialPath);
                if (FileSystem::Exists(rawPath)) {
                    resolved = rawPath;
                }
            }
            candidate.ResolvedPath = resolved;
            candidate.LastStat = (!resolved.empty()) ? FileSystem::StatFile(resolved) : FileSystem::FileStatResult{};
            if (resolved.empty() || !FileSystem::Exists(resolved)) {
                candidate.Eligible = false;
                candidate.Diagnostic = "LF_MAT_MISSING: LightFunction material not found: " + materialPath;
                outDiagnostic = candidate.Diagnostic;
                if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
                m_MaterialCache.insert_or_assign(materialPath, std::move(candidate));
                return false;
            }
            const std::string sourceText = FileSystem::ReadTextFile(resolved);
            AssetDocument parsedAsset{};
            std::string parseErr;
            if (!AssetDSL::ParseSource(sourceText, parsedAsset, &parseErr) || !parsedAsset.Root) {
                candidate.Eligible = false;
                candidate.Diagnostic = "LF_MAT_PARSE_FAILED: " + materialPath + ": " + parseErr;
                outDiagnostic = candidate.Diagnostic;
                if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
                m_MaterialCache.insert_or_assign(materialPath, std::move(candidate));
                return false;
            }
            if (parsedAsset.Kind == AssetKind::MaterialInstance) {
                MaterialInstanceDocument instDoc{};
                MaterialGraphDiagnostic instErr{};
                ResolvedMaterialInstance resolvedInst{};
                if (!MaterialInstanceCodec::Parse(sourceText, instDoc, &instErr) ||
                    !MaterialInstanceResolver::Resolve(instDoc, materialPath, MaterialInstanceResolver::DefaultFileLookup, resolvedInst, &instErr)) {
                    candidate.Eligible = false;
                    candidate.Diagnostic = "LF_INST_RESOLVE_FAILED: " + materialPath + ": " + instErr.Message;
                    outDiagnostic = candidate.Diagnostic;
                    if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
                    m_MaterialCache.insert_or_assign(materialPath, std::move(candidate));
                    return false;
                }
                graphDoc = resolvedInst.EffectiveMasterGraph;
                for (const auto& [k, v] : resolvedInst.EffectiveScalarOverrides) {
                    scalarOverrides[k] = v;
                }
                textureOverrides = resolvedInst.EffectiveTextureOverrides;
            } else if (parsedAsset.Kind == AssetKind::Material) {
                MaterialGraphDiagnostic mgErr{};
                if (!MaterialGraph::Parse(sourceText, graphDoc, &mgErr)) {
                    candidate.Eligible = false;
                    candidate.Diagnostic = "LF_MAT_GRAPH_INVALID: " + materialPath + ": " + mgErr.Message;
                    outDiagnostic = candidate.Diagnostic;
                    if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
                    m_MaterialCache.insert_or_assign(materialPath, std::move(candidate));
                    return false;
                }
            } else {
                candidate.Eligible = false;
                candidate.Diagnostic = "LF_WRONG_ASSET_KIND: " + materialPath + " is not a Material/MaterialInstance";
                outDiagnostic = candidate.Diagnostic;
                if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
                m_MaterialCache.insert_or_assign(materialPath, std::move(candidate));
                return false;
            }
        }

        if (graphDoc.Domain != "LightFunction") {
            candidate.Eligible = false;
            candidate.Diagnostic = "M020_LF_WRONG_DOMAIN: material '" + materialPath + "' has Domain='" + graphDoc.Domain + "' (expected 'LightFunction')";
            outDiagnostic = candidate.Diagnostic;
            if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
            m_MaterialCache.insert_or_assign(materialPath, std::move(candidate));
            return false;
        }

        const RHI::RHIShaderFormat fmt = (m_Device->GetBackend() == RHI::RHIType::Vulkan)
            ? RHI::RHIShaderFormat::SPIRV
            : RHI::RHIShaderFormat::DXIL;
        CompiledMaterialGraphProgram compiled{};
        MaterialGraphDiagnostic compErr{};
        if (!MaterialGraphProgram::Compile(graphDoc, fmt, compiled, &compErr) ||
            !compiled.LightFunctionCompute.IsValid()) {
            candidate.Eligible = false;
            candidate.Diagnostic = "LF_COMPILE_FAILED: " + materialPath + ": " + compErr.Message;
            outDiagnostic = candidate.Diagnostic;
            if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
            m_MaterialCache.insert_or_assign(materialPath, std::move(candidate));
            return false;
        }

        RHI::RHIComputePipelineDesc pdesc{};
        pdesc.Layout = &m_EvalLayout;
        pdesc.ComputeShader = compiled.LightFunctionCompute;
        nri::Pipeline* pso = RHI::RHIPipelineCache::Get().GetOrCreateComputePipeline(pdesc);
        if (!pso) {
            candidate.Eligible = false;
            candidate.Diagnostic = "LF_PSO_FAILED: failed creating compute pipeline for " + materialPath;
            outDiagnostic = candidate.Diagnostic;
            if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
            m_MaterialCache.insert_or_assign(materialPath, std::move(candidate));
            return false;
        }

        const uint32_t headerBytes = (std::max)(64u, compiled.Graph.BindlessHeaderBytes);
        const uint32_t payloadBytes = (std::max)(headerBytes, compiled.Graph.ComputeParamPayloadBytes);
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
                if (const auto ovIt = textureOverrides.find(texBinding.ParameterName);
                    ovIt != textureOverrides.end() && !ovIt->second.empty()) {
                    resolvedTexPath = ovIt->second;
                }
            }

            uint32_t domIdx = FallbackIndexForDimensionLF(texBinding.Dimension, bindless);
            if (!resolvedTexPath.empty() && materialTextures) {
                std::string texDiag;
                const bool isSRGB = (texBinding.ColorSpace == "sRGB");
                auto tex = materialTextures->Get(resolvedTexPath, isSRGB, &texDiag);
                if (tex && tex->IsValid() && texDiag.empty()) {
                    RHI::BindlessResourceHandle th{};
                    switch (texBinding.Dimension) {
                        case MaterialTextureDimension::TextureCube:    th = bindless.RegisterCubeTexture(*tex); break;
                        case MaterialTextureDimension::Texture2DArray: th = bindless.RegisterTexture2DArray(*tex); break;
                        case MaterialTextureDimension::Texture3D:      th = bindless.RegisterTexture3D(*tex); break;
                        default:                                       th = bindless.RegisterTextureHandle(*tex); break;
                    }
                    if (th.IsValid()) {
                        domIdx = bindless.ResolveTextureDomainIndex(th);
                        candidate.TextureHandles.push_back(th);
                        candidate.TextureLeases.push_back(std::move(tex));
                    }
                }
            }
            const uint32_t smpIdx = MapSamplerPolicyToSpace9IndexLF(texBinding.Sampler);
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
            candidate.Eligible = false;
            candidate.Diagnostic = "LF_PARAM_HEAP_FULL: failed allocating g_MaterialGraphParamHeap block";
            outDiagnostic = candidate.Diagnostic;
            if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
            m_MaterialCache.insert_or_assign(materialPath, std::move(candidate));
            return false;
        }

        uint64_t matHash = std::hash<std::string>{}(compiled.ShaderKey);
        for (const uint8_t b : payload) {
            matHash = MixMaterialHash(matHash, b);
        }

        if (existingIt != m_MaterialCache.end()) {
            RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
        }

        candidate.Eligible = true;
        candidate.UsesTime = compiled.LightFunctionUsesTime;
        candidate.GraphParamHandle = paramH;
        candidate.GraphParamByteOffset = paramH.Index;
        candidate.MaterialHash = matHash;
        candidate.ComputePSO = pso;

        auto inserted = m_MaterialCache.insert_or_assign(materialPath, std::move(candidate));
        outEntry = &inserted.first->second;
        return true;
    }

} // namespace Kite::Passes
