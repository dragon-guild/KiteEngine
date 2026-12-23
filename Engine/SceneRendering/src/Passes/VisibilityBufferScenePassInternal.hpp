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

#pragma once

#include "VisibilityBufferScenePass.hpp"
#include <Kite/RenderFrameBlackboard.hpp>
#include "EnvironmentCoordinator.hpp"
#include "ForwardOpaquePass.hpp"
#include "ShadowPass.hpp"
#include <Kite/ClusterLightCuller.hpp>
#include <Kite/CustomMaterialProgram.hpp>
#include <Kite/LODSelection.hpp>
#include <Kite/MaterialGraphRuntime.hpp>
#include <Kite/Profiler.hpp>
#include <Kite/RenderContracts.hpp>
#include <Kite/VisBufferInlineShaders.hpp>
#include <Kite/VirtualShadowMapManager.hpp>
#include <Kite/ViewContext.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIMaterial.hpp>

#include <algorithm>
#include <cmath>


namespace Kite::Passes::Detail {
    using namespace Kite::RHI;

        inline uint32_t BucketIndexForSurfaceAndCull(SurfaceType surf, CullMode cull) {
            const uint32_t cullIdx = (cull == CullMode::Back) ? 1u : ((cull == CullMode::Front) ? 2u : 0u);
            return (surf == SurfaceType::Cutout) ? (3u + cullIdx) : cullIdx;
        }

        inline bool IsCutoutBucket(uint32_t bucketIdx) {
            return bucketIdx >= 3u;
        }

        inline CullMode CullModeForBucketIndex(uint32_t idx) {
            const uint32_t c = idx % 3u;
            if (c == 1u) return CullMode::Back;
            if (c == 2u) return CullMode::Front;
            return CullMode::None;
        }

        inline bool IsInstancedBatchBoundsVisible(const RenderInstancedBatch& batch,
                                                  const glm::mat4& viewProjZO,
                                                  const glm::vec3& camPos,
                                                  const glm::dvec3& viewOriginD,
                                                  bool disableCull) {
            if (disableCull) {
                return true;
            }
            if (!std::isfinite(batch.BoundsMin.x) || !std::isfinite(batch.BoundsMin.y) || !std::isfinite(batch.BoundsMin.z) ||
                !std::isfinite(batch.BoundsMax.x) || !std::isfinite(batch.BoundsMax.y) || !std::isfinite(batch.BoundsMax.z) ||
                batch.BoundsMin.x > batch.BoundsMax.x ||
                batch.BoundsMin.y > batch.BoundsMax.y ||
                batch.BoundsMin.z > batch.BoundsMax.z) {
                return true;
            }
            const glm::vec3 originShift = glm::vec3(viewOriginD);
            const glm::vec3 relMin = batch.BoundsMin - originShift;
            const glm::vec3 relMax = batch.BoundsMax - originShift;
            if (batch.CullDistance > 0.0f) {
                const glm::vec3 closest = glm::clamp(camPos, relMin, relMax);
                const glm::vec3 delta = camPos - closest;
                const float maxDist = batch.CullDistance + 4.0f;
                if (glm::dot(delta, delta) > maxDist * maxDist) {
                    return false;
                }
            }
            const glm::vec3 bMin = relMin - glm::vec3(2.0f);
            const glm::vec3 bMax = relMax + glm::vec3(2.0f);
            std::array<glm::vec4, 8> clips{};
            for (uint32_t i = 0u; i < 8u; ++i) {
                clips[i] = viewProjZO * glm::vec4(
                    (i & 1u) ? bMax.x : bMin.x,
                    (i & 2u) ? bMax.y : bMin.y,
                    (i & 4u) ? bMax.z : bMin.z,
                    1.0f);
                for (int c = 0; c < 4; ++c) {
                    if (!std::isfinite(clips[i][c])) {
                        return true;
                    }
                }
            }
            for (int plane = 0; plane < 6; ++plane) {
                bool outside = true;
                for (const auto& p : clips) {
                    const float v = (plane == 0) ? (p.x + p.w) :
                                    (plane == 1) ? (p.w - p.x) :
                                    (plane == 2) ? (p.y + p.w) :
                                    (plane == 3) ? (p.w - p.y) :
                                    (plane == 4) ? p.z : (p.w - p.z);
                    if (v >= 0.0f) {
                        outside = false;
                        break;
                    }
                }
                if (outside) {
                    return false;
                }
            }
            return true;
        }

        inline bool IsInstancedBatchWithinDistance(const RenderInstancedBatch& batch,
                                                   const glm::vec3& camPos,
                                                   const glm::dvec3& viewOriginD,
                                                   float maxDist) noexcept {
            if (!std::isfinite(batch.BoundsMin.x) || !std::isfinite(batch.BoundsMin.y) || !std::isfinite(batch.BoundsMin.z) ||
                !std::isfinite(batch.BoundsMax.x) || !std::isfinite(batch.BoundsMax.y) || !std::isfinite(batch.BoundsMax.z) ||
                batch.BoundsMin.x > batch.BoundsMax.x ||
                batch.BoundsMin.y > batch.BoundsMax.y ||
                batch.BoundsMin.z > batch.BoundsMax.z) {
                return true;
            }
            const glm::vec3 originShift = glm::vec3(viewOriginD);
            const glm::vec3 relMin = batch.BoundsMin - originShift;
            const glm::vec3 relMax = batch.BoundsMax - originShift;
            const glm::vec3 closest = glm::clamp(camPos, relMin, relMax);
            const glm::vec3 delta = camPos - closest;
            return glm::dot(delta, delta) <= (maxDist * maxDist);
        }

        inline uint64_t HashBindlessMaterialContent(const GPUBindlessMaterialRecord& rec,
                                                    const GPUMaterialReliefRecord& relief = {}) {
            // Hash first 124 bytes (excluding TextureIndices1AndMeta.w which carries slot generation) + relief record.
            const auto* bytes = reinterpret_cast<const uint8_t*>(&rec);
            uint64_t h = 14695981039346656037ull;
            for (size_t i = 0u; i < 124u; ++i) {
                h ^= bytes[i];
                h *= 1099511628211ull;
            }
            const auto* rbytes = reinterpret_cast<const uint8_t*>(&relief);
            for (size_t i = 0u; i < sizeof(GPUMaterialReliefRecord); ++i) {
                h ^= rbytes[i];
                h *= 1099511628211ull;
            }
            return h;
        }

        inline bool BindlessMaterialContentEquals(const GPUBindlessMaterialRecord& a,
                                                   const GPUBindlessMaterialRecord& b,
                                                   const GPUMaterialReliefRecord& ra = {},
                                                   const GPUMaterialReliefRecord& rb = {}) {
            return std::memcmp(&a, &b, 124u) == 0 &&
                   std::memcmp(&ra, &rb, sizeof(GPUMaterialReliefRecord)) == 0;
        }

        inline uint64_t HashGraphParamContent(uint32_t layoutHash32, std::span<const uint8_t> bytes) {
            uint64_t h = 14695981039346656037ull ^ static_cast<uint64_t>(layoutHash32);
            for (uint8_t b : bytes) {
                h ^= b;
                h *= 1099511628211ull;
            }
            return h;
        }

        inline uint64_t HashMixBytes(uint64_t h, const void* data, size_t size) noexcept {
            const auto* bytes = static_cast<const uint8_t*>(data);
            for (size_t i = 0u; i < size; ++i) {
                h ^= bytes[i];
                h *= 1099511628211ull;
            }
            return h;
        }

        inline uint64_t HashStringFNV(uint64_t h, const std::string& s) noexcept {
            const uint64_t len = s.size();
            h = HashMixBytes(h, &len, sizeof(len));
            return s.empty() ? h : HashMixBytes(h, s.data(), s.size());
        }

        inline uint64_t HashRenderMaterialDataKey(const RenderMaterialData& m) noexcept {
            uint64_t h = 14695981039346656037ull;
            const uint8_t flags = (m.UseCustomShader ? 1u : 0u) |
                                  (m.UseMaterialGraph ? 2u : 0u) |
                                  (m.UseAlbedoMap ? 4u : 0u) |
                                  (m.SheenEnabled ? 8u : 0u) |
                                  (m.SubsurfaceEnabled ? 16u : 0u) |
                                  (m.AbsorptionEnabled ? 32u : 0u) |
                                  (m.UsesDisplacement ? 64u : 0u);
            h = HashMixBytes(h, &flags, sizeof(flags));
            h = HashMixBytes(h, &m.ContentRevision, sizeof(m.ContentRevision));
            if (m.UseMaterialGraph) {
                h = HashStringFNV(h, m.MaterialPath);
                h = HashStringFNV(h, m.GraphPermutationKey);
                for (const auto& ov : m.GraphOverrides) {
                    h = HashStringFNV(h, ov.Name);
                    h = HashMixBytes(h, &ov.Type, sizeof(ov.Type));
                    h = HashMixBytes(h, ov.Value.data(), sizeof(ov.Value));
                }
                for (const auto& tov : m.GraphTextureOverrides) {
                    h = HashStringFNV(h, tov.ParameterName);
                    h = HashStringFNV(h, tov.TexturePath);
                    h = HashMixBytes(h, &tov.ContentRevision, sizeof(tov.ContentRevision));
                }
                for (const auto& pov : m.ProceduralTextureOverrides) {
                    const auto* texPtr = pov.Texture.get();
                    h = HashStringFNV(h, pov.SlotName);
                    h = HashMixBytes(h, &texPtr, sizeof(texPtr));
                    h = HashMixBytes(h, &pov.ContentRevision, sizeof(pov.ContentRevision));
                }
            } else {
                const auto* matPtr = m.RHIMaterialAsset.get();
                const auto* mAssetPtr = m.MaterialAsset.get();
                h = HashMixBytes(h, &m.MaterialUUID, sizeof(m.MaterialUUID));
                h = HashMixBytes(h, &matPtr, sizeof(matPtr));
                h = HashMixBytes(h, &mAssetPtr, sizeof(mAssetPtr));
                h = HashMixBytes(h, &m.AlbedoColor, sizeof(m.AlbedoColor));
                h = HashMixBytes(h, &m.SecondaryColor, sizeof(m.SecondaryColor));
                h = HashMixBytes(h, &m.TileScale, sizeof(m.TileScale));
                h = HashMixBytes(h, &m.PatternMode, sizeof(m.PatternMode));
                h = HashMixBytes(h, &m.Roughness, sizeof(m.Roughness));
                h = HashMixBytes(h, &m.Metallic, sizeof(m.Metallic));
                h = HashMixBytes(h, &m.Emission, sizeof(m.Emission));
                h = HashMixBytes(h, &m.UVScale, sizeof(m.UVScale));
                h = HashMixBytes(h, &m.UVOffset, sizeof(m.UVOffset));
                h = HashMixBytes(h, &m.AO, sizeof(m.AO));
                h = HashStringFNV(h, m.AlbedoMapPath);
                h = HashStringFNV(h, m.NormalMapPath);
                h = HashStringFNV(h, m.MetallicRoughnessMapPath);
                h = HashStringFNV(h, m.EmissiveMapPath);
            }
            h = HashMixBytes(h, &m.SheenColor, sizeof(m.SheenColor));
            h = HashMixBytes(h, &m.SheenRoughness, sizeof(m.SheenRoughness));
            h = HashMixBytes(h, &m.SubsurfaceColor, sizeof(m.SubsurfaceColor));
            h = HashMixBytes(h, &m.SubsurfaceRadius, sizeof(m.SubsurfaceRadius));
            h = HashMixBytes(h, &m.MaxDisplacementExtent, sizeof(m.MaxDisplacementExtent));
            return h;
        }

        inline bool RenderMaterialDataKeyEquals(const RenderMaterialData& a, const RenderMaterialData& b) noexcept {
            if (&a == &b) return true;
            if (a.UseCustomShader != b.UseCustomShader ||
                a.UseMaterialGraph != b.UseMaterialGraph ||
                a.ContentRevision != b.ContentRevision ||
                a.UsesDisplacement != b.UsesDisplacement ||
                a.MaxDisplacementExtent != b.MaxDisplacementExtent ||
                a.DisplacementCenter != b.DisplacementCenter ||
                a.SheenEnabled != b.SheenEnabled ||
                a.SubsurfaceEnabled != b.SubsurfaceEnabled ||
                a.SubsurfaceRadius != b.SubsurfaceRadius) {
                return false;
            }
            if (a.UseMaterialGraph) {
                return a.MaterialPath == b.MaterialPath &&
                       a.GraphPermutationKey == b.GraphPermutationKey &&
                       a.GraphOverrides == b.GraphOverrides &&
                       a.GraphTextureOverrides == b.GraphTextureOverrides &&
                       a.ProceduralTextureOverrides == b.ProceduralTextureOverrides;
            }
            return a.MaterialUUID == b.MaterialUUID &&
                   a.MaterialAsset.get() == b.MaterialAsset.get() &&
                   a.RHIMaterialAsset.get() == b.RHIMaterialAsset.get() &&
                   a.AlbedoColor == b.AlbedoColor &&
                   a.SecondaryColor == b.SecondaryColor &&
                   a.TileScale == b.TileScale &&
                   a.PatternMode == b.PatternMode &&
                   a.Roughness == b.Roughness &&
                   a.Metallic == b.Metallic &&
                   a.Emission == b.Emission &&
                   a.AlbedoMapPath == b.AlbedoMapPath &&
                   a.NormalMapPath == b.NormalMapPath &&
                   a.MetallicRoughnessMapPath == b.MetallicRoughnessMapPath &&
                   a.EmissiveMapPath == b.EmissiveMapPath &&
                   a.UVScale == b.UVScale &&
                   a.UVOffset == b.UVOffset &&
                   a.AO == b.AO &&
                   a.UseAlbedoMap == b.UseAlbedoMap &&
                   a.SheenColor == b.SheenColor &&
                   a.SheenRoughness == b.SheenRoughness &&
                   a.SubsurfaceColor == b.SubsurfaceColor &&
                   a.AbsorptionEnabled == b.AbsorptionEnabled &&
                   a.AbsorptionColor == b.AbsorptionColor &&
                   a.Dispersion == b.Dispersion;
        }

        inline uint32_t ResolveBindlessSamplerIndexForPolicy(ShaderSamplerPolicy policy) noexcept {
            switch (policy) {
                case ShaderSamplerPolicy::LinearClamp:  return RHIBindlessRegistry::SamplerLinearClampIndex;
                case ShaderSamplerPolicy::LinearRepeat: return RHIBindlessRegistry::SamplerLinearRepeatIndex;
                case ShaderSamplerPolicy::PointClamp:   return RHIBindlessRegistry::SamplerPointClampIndex;
                case ShaderSamplerPolicy::PointRepeat:  return RHIBindlessRegistry::SamplerPointRepeatIndex;
                case ShaderSamplerPolicy::LinearMirror: return RHIBindlessRegistry::SamplerLinearMirrorIndex;
                case ShaderSamplerPolicy::PointMirror:  return RHIBindlessRegistry::SamplerPointMirrorIndex;
                default:                                return RHIBindlessRegistry::SamplerAniso16xIndex;
            }
        }

        inline uint32_t BindlessHeaderTexDwordIndex(uint32_t slot) noexcept {
            return (slot < 8u) ? slot : (16u + (slot - 8u));
        }

        inline uint32_t BindlessHeaderSmpDwordIndex(uint32_t slot) noexcept {
            return (slot < 8u) ? (8u + slot) : (24u + (slot - 8u));
        }

        inline void InitBindlessParamHeader(uint32_t* header,
                                            uint32_t headerBytes,
                                            uint32_t fbTex,
                                            uint32_t fbSmp) noexcept {
            const uint32_t slots = (headerBytes >= 128u) ? 16u : 8u;
            for (uint32_t s = 0u; s < slots; ++s) {
                header[BindlessHeaderTexDwordIndex(s)] = fbTex;
                header[BindlessHeaderSmpDwordIndex(s)] = fbSmp;
            }
        }

        inline void PackBindlessParamHeaderSlot(uint32_t* header,
                                                uint32_t slot,
                                                uint32_t texIdx,
                                                uint32_t smpIdx) noexcept {
            if (slot < 16u) {
                header[BindlessHeaderTexDwordIndex(slot)] = texIdx;
                header[BindlessHeaderSmpDwordIndex(slot)] = smpIdx;
            }
        }

        /// Inspects bound MaterialGraph texture requests for a candidate Height/Displacement slot.
        inline uint32_t FindGraphCandidateHeightTexIdx(std::span<const TextureRequest> reqs,
                                                       const uint32_t* header,
                                                       size_t headerSlots) {
            if (!header || headerSlots == 0u) return 0u;
            uint32_t candHeightIdx = 0u;
            auto containsHeightHint = [](std::string_view text) -> bool {
                if (text.empty()) return false;
                std::string low(text);
                std::transform(low.begin(), low.end(), low.begin(),
                    [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                return low.find("height") != std::string::npos || low.find("disp") != std::string::npos;
            };
            for (const auto& req : reqs) {
                const uint32_t slot = std::min<uint32_t>(req.Address.RegisterIndex, static_cast<uint32_t>(headerSlots - 1u));
                const uint32_t texIdx = header[BindlessHeaderTexDwordIndex(slot)];
                if (texIdx >= 4u && (containsHeightHint(req.SlotName) || containsHeightHint(req.ResourceName))) {
                    candHeightIdx = texIdx;
                }
            }
            return candHeightIdx;
        }

        /// Checks whether a compiled MaterialGraph has resource warnings not satisfied by MaterialInstance overrides.
        inline bool HasUnresolvedGraphResourceWarnings(const MaterialGraphReadyGeneration& gen,
                                                      std::span<const RenderGraphTextureOverride> texOverrides,
                                                      std::span<const RenderProceduralTextureOverride> procOverrides) {
            if (gen.Resources.Warnings.empty()) return false;
            for (const auto& w : gen.Resources.Warnings) {
                if (w.Code != "MG_TEXTURE_FALLBACK" || w.NodeID == 0ull) {
                    return true;
                }
                bool overridden = false;
                for (const auto& gt : gen.Program.Graph.Textures) {
                    if (gt.NodeID != w.NodeID) continue;
                    for (const auto& tov : texOverrides) {
                        if (!tov.ParameterName.empty() && !tov.TexturePath.empty() &&
                            (tov.ParameterName == gt.ParameterName ||
                             tov.ParameterName == gt.SlotName ||
                             tov.ParameterName == gt.TextureSymbol)) {
                            overridden = true;
                            break;
                        }
                    }
                    if (overridden) break;
                    for (const auto& pov : procOverrides) {
                        if (pov.Texture && pov.Texture->IsValid() && !pov.SlotName.empty() &&
                            (pov.SlotName == gt.SlotName || pov.SlotName == gt.TextureSymbol ||
                             pov.SlotName == gt.ParameterName)) {
                            overridden = true;
                            break;
                        }
                    }
                    if (overridden) break;
                }
                if (!overridden) return true;
            }
            return false;
        }

} // namespace Kite::Passes::Detail
