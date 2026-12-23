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

#include "FroxelFogPass_LocalVolumes.hpp"

#include <Kite/AssetDSL.hpp>
#include <Kite/CustomMaterialProgram.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/MaterialInstance.hpp>
#include <Kite/MaterialTextureCache.hpp>
#include <Kite/Path.hpp>
#include <Kite/RHI/RHIPipeline.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace Kite::Passes {
namespace {

    std::string ToLowerAsciiVol(std::string_view s) {
        std::string out(s);
        for (char& c : out) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return out;
    }

    uint32_t MapSamplerPolicyToSpace9IndexVol(const std::string& policy) {
        const std::string low = ToLowerAsciiVol(policy);
        if (low == "pointrepeat" || low == "point_wrap" || low == "pointwrap") {
            return RHI::RHIBindlessRegistry::SamplerPointRepeatIndex;
        }
        if (low == "pointclamp" || low == "point_clamp") {
            return RHI::RHIBindlessRegistry::SamplerPointClampIndex;
        }
        if (low == "pointmirror" || low == "point_mirror") {
            return RHI::RHIBindlessRegistry::SamplerPointMirrorIndex;
        }
        if (low == "linearclamp" || low == "linear_clamp" || low == "anisotropicclamp" || low == "aniso_clamp") {
            return RHI::RHIBindlessRegistry::SamplerLinearClampIndex;
        }
        if (low == "linearmirror" || low == "linear_mirror") {
            return RHI::RHIBindlessRegistry::SamplerLinearMirrorIndex;
        }
        if (low == "anisotropic" || low == "anisotropicrepeat" || low == "aniso" || low == "aniso16x") {
            return RHI::RHIBindlessRegistry::SamplerAniso16xIndex;
        }
        return RHI::RHIBindlessRegistry::SamplerLinearRepeatIndex;
    }

    uint32_t FallbackIndexForDimensionVol(MaterialTextureDimension dim, const RHI::RHIBindlessRegistry& bindless) {
        switch (dim) {
            case MaterialTextureDimension::TextureCube:    return 0u;
            case MaterialTextureDimension::Texture2DArray: return RHI::RHIBindlessRegistry::FallbackWhite2DArrayIndex;
            case MaterialTextureDimension::Texture3D:      return RHI::RHIBindlessRegistry::FallbackWhite3DIndex;
            default:                                       return bindless.GetFallbackWhiteIndex();
        }
    }

    uint64_t MixHashVol(uint64_t h, uint64_t v) noexcept {
        h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        return h;
    }

    uint64_t ComputeOverridesHash(const std::vector<RenderProceduralTextureOverride>& overrides) noexcept {
        uint64_t h = 1469598103934665603ull;
        for (const auto& ov : overrides) {
            for (unsigned char c : ov.SlotName) {
                h = MixHashVol(h, c);
            }
            h = MixHashVol(h, reinterpret_cast<uintptr_t>(ov.Texture.get()));
            h = MixHashVol(h, ov.ContentRevision);
        }
        return h;
    }

    bool WriteParamValue(std::vector<uint8_t>& payload,
                         uint32_t byteOffset,
                         uint32_t byteSize,
                         const MaterialValue& val) {
        if (byteOffset + byteSize > payload.size()) return false;
        const size_t comps = std::min<size_t>(val.Components.size(), byteSize / sizeof(float));
        if (comps == 0u) return false;
        std::memcpy(payload.data() + byteOffset, val.Components.data(), comps * sizeof(float));
        return true;
    }

} // namespace

    void LocalFogVolumeExecutor::RetireMaterialEntry(CachedVolumeMaterial& entry, RHI::RHICompletionToken token) {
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

    void LocalFogVolumeExecutor::RetireAllResources(RHI::RHICompletionToken token) {
        for (auto& [k, entry] : m_MaterialCache) {
            (void)k;
            RetireMaterialEntry(entry, token);
        }
        m_MaterialCache.clear();
    }

    void LocalFogVolumeExecutor::PollRetiredLeases() {
        if (!m_Device || m_RetiredLeases.empty()) return;
        m_RetiredLeases.erase(
            std::remove_if(m_RetiredLeases.begin(), m_RetiredLeases.end(),
                [&](const RetiredLeaseGroup& g) { return !g.Token || m_Device->IsCompleted(g.Token); }),
            m_RetiredLeases.end());
    }

    bool LocalFogVolumeExecutor::ResolveVolumeMaterial(const RenderLocalFogVolume& vol,
                                                         MaterialTextureCache* materialTextures,
                                                         const CustomProgramCache* programCache,
                                                         const CachedVolumeMaterial*& outEntry,
                                                         std::string& outDiagnostic) {
        outEntry = nullptr;
        outDiagnostic.clear();
        if (vol.MaterialPath.empty() || !m_Device) {
            return false;
        }
        auto& bindless = RHI::RHIBindlessRegistry::Get();
        if (!bindless.IsInitialized()) {
            outDiagnostic = "VOL_REQUIRES_BINDLESS: space9 bindless required for Volume domain";
            return false;
        }

        const uint64_t overrideHash = ComputeOverridesHash(vol.ProceduralTextureOverrides);
        const std::string cacheKey = vol.MaterialPath + "#" + std::to_string(overrideHash);
        const uint64_t srcGen = (FileSystem::GetSourceGeneration() * 1315423911ull) ^ FileSystem::GetContentRevision();
        MaterialGraphDocument publishedDoc{};
        uint64_t publishedRev = 0ull;
        const bool hasPublished = programCache && programCache->FindPublishedMaterialGraph(vol.MaterialPath, publishedDoc, &publishedRev);

        auto existingIt = m_MaterialCache.find(cacheKey);
        if (existingIt != m_MaterialCache.end()) {
            const auto& e = existingIt->second;
            const bool upToDate = hasPublished
                ? (e.PublishedRevision == publishedRev)
                : (e.SourceGeneration == srcGen && e.OverrideHash == overrideHash);
            if (upToDate) {
                outEntry = &e;
                outDiagnostic = e.Diagnostic;
                return e.Eligible && e.ComputePSO != nullptr;
            }
        }

        CachedVolumeMaterial candidate{};
        candidate.SourceGeneration = srcGen;
        candidate.PublishedRevision = publishedRev;
        candidate.OverrideHash = overrideHash;

        MaterialGraphDocument graphDoc{};
        std::unordered_map<std::string, MaterialValue> scalarOverrides;
        std::unordered_map<std::string, std::string> textureOverrides;

        if (hasPublished) {
            graphDoc = std::move(publishedDoc);
        } else {
            std::filesystem::path resolvedPath = FileSystem::ResolveAssetPath(PathFromUtf8(vol.MaterialPath));
            const std::string sourceText = FileSystem::ReadTextFile(resolvedPath);
            if (sourceText.empty()) {
                candidate.Diagnostic = "VOL_MAT_MISSING: missing Volume material '" + vol.MaterialPath + "'";
                outDiagnostic = candidate.Diagnostic;
                if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
                m_MaterialCache.insert_or_assign(cacheKey, std::move(candidate));
                return false;
            }
            AssetDocument parsedAsset{};
            std::string parseErr;
            if (!AssetDSL::ParseSource(sourceText, parsedAsset, &parseErr)) {
                candidate.Diagnostic = "VOL_MAT_PARSE_FAILED: " + vol.MaterialPath + ": " + parseErr;
                outDiagnostic = candidate.Diagnostic;
                if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
                m_MaterialCache.insert_or_assign(cacheKey, std::move(candidate));
                return false;
            }
            if (parsedAsset.Kind == AssetKind::MaterialInstance) {
                MaterialInstanceDocument instDoc{};
                ResolvedMaterialInstance resolvedInst{};
                MaterialGraphDiagnostic instErr{};
                if (!MaterialInstanceCodec::Parse(sourceText, instDoc, &instErr) ||
                    !MaterialInstanceResolver::Resolve(instDoc, vol.MaterialPath, MaterialInstanceResolver::DefaultFileLookup, resolvedInst, &instErr)) {
                    candidate.Diagnostic = "VOL_INST_RESOLVE_FAILED: " + vol.MaterialPath + ": " + instErr.Message;
                    outDiagnostic = candidate.Diagnostic;
                    if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
                    m_MaterialCache.insert_or_assign(cacheKey, std::move(candidate));
                    return false;
                }
                graphDoc = resolvedInst.EffectiveMasterGraph;
                for (const auto& [k, v] : resolvedInst.EffectiveScalarOverrides) {
                    scalarOverrides[k] = v;
                }
                for (const auto& [k, v] : resolvedInst.EffectiveTextureOverrides) {
                    textureOverrides[k] = v;
                }
            } else if (parsedAsset.Kind == AssetKind::Material) {
                MaterialGraphDiagnostic mgErr{};
                if (!MaterialGraph::Parse(sourceText, graphDoc, &mgErr)) {
                    candidate.Diagnostic = "VOL_MAT_GRAPH_INVALID: " + vol.MaterialPath + ": " + mgErr.Message;
                    outDiagnostic = candidate.Diagnostic;
                    if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
                    m_MaterialCache.insert_or_assign(cacheKey, std::move(candidate));
                    return false;
                }
            } else {
                candidate.Diagnostic = "VOL_WRONG_ASSET_KIND: " + vol.MaterialPath + " is not a Material/MaterialInstance";
                outDiagnostic = candidate.Diagnostic;
                if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
                m_MaterialCache.insert_or_assign(cacheKey, std::move(candidate));
                return false;
            }
        }

        if (graphDoc.Domain != "Volume") {
            candidate.Diagnostic = "M020_VOL_WRONG_DOMAIN: material '" + vol.MaterialPath + "' has Domain='" + graphDoc.Domain + "' (expected 'Volume')";
            outDiagnostic = candidate.Diagnostic;
            if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
            m_MaterialCache.insert_or_assign(cacheKey, std::move(candidate));
            return false;
        }

        const RHI::RHIShaderFormat fmt = (m_Device->GetCapabilities().ActiveBackend == RHI::RHIType::Vulkan)
            ? RHI::RHIShaderFormat::SPIRV
            : RHI::RHIShaderFormat::DXIL;
        CompiledMaterialGraphProgram compiled{};
        MaterialGraphDiagnostic compErr{};
        if (!MaterialGraphProgram::Compile(graphDoc, fmt, compiled, &compErr) ||
            !compiled.VolumeCompute.IsValid()) {
            candidate.Diagnostic = "VOL_COMPILE_FAILED: " + vol.MaterialPath + ": " + compErr.Message;
            outDiagnostic = candidate.Diagnostic;
            if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
            m_MaterialCache.insert_or_assign(cacheKey, std::move(candidate));
            return false;
        }

        RHI::RHIComputePipelineDesc pdesc{};
        pdesc.Layout = &m_EvalLayout;
        pdesc.ComputeShader = compiled.VolumeCompute;
        nri::Pipeline* pso = RHI::RHIPipelineCache::Get().GetOrCreateComputePipeline(pdesc);
        if (!pso) {
            candidate.Diagnostic = "VOL_PSO_FAILED: failed creating compute pipeline for " + vol.MaterialPath;
            outDiagnostic = candidate.Diagnostic;
            if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
            m_MaterialCache.insert_or_assign(cacheKey, std::move(candidate));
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

            uint32_t domIdx = FallbackIndexForDimensionVol(texBinding.Dimension, bindless);
            std::shared_ptr<RHI::RHITexture> resolvedTex;

            for (const auto& ov : vol.ProceduralTextureOverrides) {
                if (!ov.Texture || !ov.Texture->IsValid()) continue;
                const bool match = (!texBinding.ParameterName.empty() && ov.SlotName == texBinding.ParameterName) ||
                                   (!texBinding.SlotName.empty() && ov.SlotName == texBinding.SlotName) ||
                                   (!texBinding.Path.empty() && ov.SlotName == texBinding.Path) ||
                                   (ov.SlotName == texBinding.TextureSymbol);
                if (match) {
                    resolvedTex = std::const_pointer_cast<RHI::RHITexture>(ov.Texture);
                    break;
                }
            }

            if (!resolvedTex) {
                std::string resolvedTexPath = texBinding.Path;
                if (!texBinding.ParameterName.empty()) {
                    if (const auto ovIt = textureOverrides.find(texBinding.ParameterName);
                        ovIt != textureOverrides.end() && !ovIt->second.empty()) {
                        resolvedTexPath = ovIt->second;
                    }
                }
                if (!resolvedTexPath.empty() && materialTextures) {
                    std::string texDiag;
                    const bool isSRGB = (texBinding.ColorSpace == "sRGB");
                    auto tex = materialTextures->Get(resolvedTexPath, isSRGB, &texDiag);
                    if (tex && tex->IsValid() && texDiag.empty()) {
                        resolvedTex = std::move(tex);
                    }
                }
            }

            if (resolvedTex && resolvedTex->IsValid()) {
                RHI::BindlessResourceHandle th{};
                switch (texBinding.Dimension) {
                    case MaterialTextureDimension::TextureCube:    th = bindless.RegisterCubeTexture(*resolvedTex); break;
                    case MaterialTextureDimension::Texture2DArray: th = bindless.RegisterTexture2DArray(*resolvedTex); break;
                    case MaterialTextureDimension::Texture3D:      th = bindless.RegisterTexture3D(*resolvedTex); break;
                    default:                                       th = bindless.RegisterTextureHandle(*resolvedTex); break;
                }
                if (th.IsValid()) {
                    domIdx = bindless.ResolveTextureDomainIndex(th);
                    candidate.TextureHandles.push_back(th);
                    candidate.TextureLeases.push_back(std::move(resolvedTex));
                }
            }

            const uint32_t smpIdx = MapSamplerPolicyToSpace9IndexVol(texBinding.Sampler);
            const uint32_t texOffset = (slot < 8u) ? (slot * 4u) : (64u + (slot - 8u) * 4u);
            const uint32_t smpOffset = (slot < 8u) ? (32u + slot * 4u) : (96u + (slot - 8u) * 4u);
            std::memcpy(payload.data() + texOffset, &domIdx, sizeof(uint32_t));
            std::memcpy(payload.data() + smpOffset, &smpIdx, sizeof(uint32_t));
        }

        for (const auto& field : compiled.Graph.ComputeParamLayout) {
            const MaterialValue* valPtr = nullptr;
            if (const auto ovIt = scalarOverrides.find(field.Name); ovIt != scalarOverrides.end()) {
                valPtr = &ovIt->second;
            } else {
                for (const auto& p : compiled.Graph.Parameters) {
                    if (p.Name == field.Name) {
                        valPtr = &p.Default;
                        break;
                    }
                }
            }
            if (valPtr) {
                (void)WriteParamValue(payload, field.ByteOffset, field.ByteSize, *valPtr);
            }
        }

        RHI::BindlessResourceHandle paramHandle = bindless.AllocateMaterialGraphParamBlock(payload.data(), payloadBytes);
        if (!paramHandle.IsValid()) {
            candidate.Diagnostic = "VOL_PARAM_ALLOC_FAILED: failed allocating space9 param block for " + vol.MaterialPath;
            outDiagnostic = candidate.Diagnostic;
            RetireMaterialEntry(candidate, m_LastSubmittedToken);
            if (existingIt != m_MaterialCache.end()) RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
            m_MaterialCache.insert_or_assign(cacheKey, std::move(candidate));
            return false;
        }
        const uint32_t paramByteOffset = paramHandle.Index;

        candidate.Eligible = true;
        candidate.ComputePSO = pso;
        candidate.GraphParamHandle = paramHandle;
        candidate.GraphParamByteOffset = paramByteOffset;
        if (existingIt != m_MaterialCache.end()) {
            RetireMaterialEntry(existingIt->second, m_LastSubmittedToken);
        }
        auto [it, inserted] = m_MaterialCache.insert_or_assign(cacheKey, std::move(candidate));
        (void)inserted;
        outEntry = &it->second;
        return true;
    }

} // namespace Kite::Passes
