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

#include "PostProcessMaterialExecutor.hpp"

#include <Kite/FileSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/Path.hpp>
#include <Kite/PostProcessVolumeComponent.hpp>
#include <Kite/RHI/RHIMaterial.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <filesystem>
#include <tuple>

namespace Kite::Passes {
    using namespace RHI;

    namespace {
        const char* LocationNamePrefix(PostProcessInjectionLocation loc) noexcept {
            switch (loc) {
                case PostProcessInjectionLocation::BeforeTranslucency:  return "PPMat_BeforeTranslucency";
                case PostProcessInjectionLocation::BeforeBloom:         return "PPMat_BeforeBloom";
                case PostProcessInjectionLocation::ReplacingTonemapper: return "PPMat_ReplacingTonemapper";
                case PostProcessInjectionLocation::AfterTonemapping:    return "PPMat_AfterTonemapping";
                default:                                                return "PPMat";
            }
        }

        PostProcessInjectionLocation ParseLocation(std::string_view s) noexcept {
            if (s == "BeforeTranslucency") return PostProcessInjectionLocation::BeforeTranslucency;
            if (s == "ReplacingTonemapper") return PostProcessInjectionLocation::ReplacingTonemapper;
            if (s == "AfterTonemapping") return PostProcessInjectionLocation::AfterTonemapping;
            return PostProcessInjectionLocation::BeforeBloom;
        }

        const char* LocationToString(PostProcessInjectionLocation loc) noexcept {
            switch (loc) {
                case PostProcessInjectionLocation::BeforeTranslucency:  return "BeforeTranslucency";
                case PostProcessInjectionLocation::BeforeBloom:         return "BeforeBloom";
                case PostProcessInjectionLocation::ReplacingTonemapper: return "ReplacingTonemapper";
                case PostProcessInjectionLocation::AfterTonemapping:    return "AfterTonemapping";
                default:                                                return "BeforeBloom";
            }
        }

        bool Init1x1FallbackTex(RHITexture& tex,
                                RHITextureFormat format,
                                const char* name,
                                const void* data,
                                uint32_t pitchBytes) {
            RHITextureDesc desc{};
            desc.Width = 1u;
            desc.Height = 1u;
            desc.MipLevels = 1u;
            desc.ArrayLayers = 1u;
            desc.Format = format;
            desc.Usage = RHITextureUsage::ShaderResource | RHITextureUsage::CopyDest;
            desc.DebugName = name;
            if (!tex.Init(desc)) {
                return false;
            }
            if (!tex.UploadRegion2D(0u, 0u, 0u, 1u, 1u, data, pitchBytes, pitchBytes)) {
                tex.Shutdown();
                return false;
            }
            return true;
        }

        RHITexture* SafeTexturePtr(RHITexture* tex) noexcept {
            return (tex && tex->IsValid() && tex->GetSRV()) ? tex : nullptr;
        }
    } // namespace

    bool PostProcessMaterialExecutor::Init(RHIDevice& device) {
        if (m_Initialized && m_Device == &device && m_DeviceEpoch == device.GetEpoch()) {
            return true;
        }
        Shutdown();
        m_Device = &device;
        m_DeviceEpoch = device.GetEpoch();

        RHISamplerDesc linDesc = RHISamplerDesc::Bilinear(RHIAddressMode::ClampToEdge);
        linDesc.DebugName = "PPMat_LinearClamp";
        RHISamplerDesc ptDesc = RHISamplerDesc::Point(RHIAddressMode::ClampToEdge);
        ptDesc.DebugName = "PPMat_PointClamp";
        if (!m_LinearClampSampler.Init(linDesc) || !m_PointClampSampler.Init(ptDesc)) {
            Shutdown();
            return false;
        }

        const uint16_t zeroHalf4[4]{ 0u, 0u, 0u, 0u };
        const float zeroFloat = 0.0f;
        const uint16_t zeroHalf2[2]{ 0u, 0u };
        const uint8_t zeroByte = 0u;
        const uint8_t whiteRGBA8[4]{ 255u, 255u, 255u, 255u };

        if (!Init1x1FallbackTex(m_FallbackRGBA16F, RHITextureFormat::RGBA16_FLOAT, "PPMat_FallbackRGBA16F", zeroHalf4, 8u) ||
            !Init1x1FallbackTex(m_FallbackR32F, RHITextureFormat::R32_FLOAT, "PPMat_FallbackR32F", &zeroFloat, 4u) ||
            !Init1x1FallbackTex(m_FallbackRG16F, RHITextureFormat::RG16_FLOAT, "PPMat_FallbackRG16F", zeroHalf2, 4u) ||
            !Init1x1FallbackTex(m_FallbackR8UInt, RHITextureFormat::R8_UINT, "PPMat_FallbackR8UInt", &zeroByte, 1u) ||
            !Init1x1FallbackTex(m_FallbackWhiteRGBA8, RHITextureFormat::RGBA8_UNORM, "PPMat_FallbackWhiteRGBA8", whiteRGBA8, 4u)) {
            Shutdown();
            return false;
        }

        for (uint32_t i = 0; i < kPoolSlots; ++i) {
            RHIDescriptorPoolDesc poolDesc{};
            poolDesc.MaxDescriptorSets = 64u;
            poolDesc.MaxConstantBuffers = 128u;
            poolDesc.MaxTextures = 512u;
            poolDesc.MaxSamplers = 128u;
            poolDesc.DebugName = "PPMat_Pool_" + std::to_string(i);
            if (!m_DescriptorPools[i].Init(poolDesc)) {
                Shutdown();
                return false;
            }
        }

        m_Initialized = true;
        return true;
    }

    void PostProcessMaterialExecutor::Shutdown() {
        m_Initialized = false;
        m_PreparedDraws.clear();
        m_PreparedCopyPassNames.clear();
        m_ProgramCache.clear();
        m_FallbackInternalPing.Shutdown();
        m_FallbackOutputPing0.Shutdown();
        m_FallbackOutputPing1.Shutdown();
        m_FallbackRGBA16F.Shutdown();
        m_FallbackR32F.Shutdown();
        m_FallbackRG16F.Shutdown();
        m_FallbackR8UInt.Shutdown();
        m_FallbackWhiteRGBA8.Shutdown();
        m_LinearClampSampler.Shutdown();
        m_PointClampSampler.Shutdown();
        for (auto& pool : m_DescriptorPools) {
            pool.Shutdown();
        }
        m_Device = nullptr;
        m_DeviceEpoch = 0ull;
    }

    void PostProcessMaterialExecutor::RegisterMaterialGraph(const std::string& virtualPath,
                                                            const MaterialGraphDocument& document) {
        std::lock_guard<std::mutex> lock(m_RegistryMutex);
        m_InlineGraphs[virtualPath] = document;
        m_ProgramCache.erase(virtualPath);
    }

    void PostProcessMaterialExecutor::UnregisterMaterialGraph(const std::string& virtualPath) {
        std::lock_guard<std::mutex> lock(m_RegistryMutex);
        m_InlineGraphs.erase(virtualPath);
        m_ProgramCache.erase(virtualPath);
    }

    void PostProcessMaterialExecutor::ClearMaterialGraphs() {
        std::lock_guard<std::mutex> lock(m_RegistryMutex);
        m_InlineGraphs.clear();
        m_ProgramCache.clear();
    }

    void PostProcessMaterialExecutor::ResetFramePoolsIfIdle() {
        m_CurrentPoolSlot = (m_CurrentPoolSlot + 1u) % kPoolSlots;
        auto& pool = m_DescriptorPools[m_CurrentPoolSlot];
        if (pool.IsValid() && !pool.IsInUse()) {
            pool.Reset();
        } else if (!pool.IsValid() || pool.GetAllocatedSetCount() >= 48u) {
            RHIDescriptorPoolDesc desc = pool.GetDesc();
            desc.MaxDescriptorSets = std::max(desc.MaxDescriptorSets, 64u);
            if (!pool.IsInUse()) {
                pool.Reset();
            }
        }
    }

    void PostProcessMaterialExecutor::BeginFrame() {
        if (!m_Initialized) return;
        m_PreparedDraws.clear();
        m_PreparedCopyPassNames.clear();
        ResetFramePoolsIfIdle();
    }

    PostProcessMaterialExecutor::CachedProgram* PostProcessMaterialExecutor::ResolveOrCompileProgram(
        const std::string& path) {
        if (!m_Initialized || !m_Device || path.empty()) return nullptr;
        const uint64_t epoch = m_Device->GetEpoch();

        MaterialGraphDocument doc{};
        bool foundDoc = false;
        {
            std::lock_guard<std::mutex> lock(m_RegistryMutex);
            if (const auto cachedIt = m_ProgramCache.find(path); cachedIt != m_ProgramCache.end()) {
                if (cachedIt->second && cachedIt->second->Epoch == epoch && cachedIt->second->Program) {
                    return cachedIt->second.get();
                }
            }
            if (const auto inlineIt = m_InlineGraphs.find(path); inlineIt != m_InlineGraphs.end()) {
                doc = inlineIt->second;
                foundDoc = true;
            }
        }

        if (!foundDoc) {
            const std::filesystem::path resolved = FileSystem::ResolveAssetPath(PathFromUtf8(path));
            MaterialGraphDiagnostic loadErr{};
            if (!MaterialGraph::Load(resolved, doc, &loadErr)) {
                KITE_CORE_WARN("PostProcessMaterialExecutor: failed to load '{0}': {1}", path, loadErr.Message);
                return nullptr;
            }
        }

        if (doc.Domain != "PostProcess") {
            KITE_CORE_WARN("PostProcessMaterialExecutor: material '{0}' has Domain='{1}' (expected PostProcess)",
                           path, doc.Domain);
            return nullptr;
        }

        const RHIShaderFormat shaderFmt =
            (m_Device->GetCapabilities().ActiveBackend == RHIType::Vulkan)
                ? RHIShaderFormat::SPIRV
                : RHIShaderFormat::DXIL;
        auto compiled = std::make_shared<CompiledMaterialGraphProgram>();
        MaterialGraphDiagnostic compileErr{};
        if (!MaterialGraphProgram::Compile(doc, shaderFmt, *compiled, &compileErr)) {
            KITE_CORE_ERROR("PostProcessMaterialExecutor: failed to compile '{0}' [{1}]: {2}",
                            path, compileErr.Code, compileErr.Message);
            return nullptr;
        }

        auto entry = std::make_unique<CachedProgram>();
        entry->Epoch = epoch;
        entry->AutoLayout = compiled->Reflection.BuildPipelineLayoutDesc(10u);
        if (!entry->PipelineLayout.Init(entry->AutoLayout)) {
            KITE_CORE_ERROR("PostProcessMaterialExecutor: failed to create pipeline layout for '{0}'", path);
            return nullptr;
        }
        entry->Program = std::move(compiled);

        std::lock_guard<std::mutex> lock(m_RegistryMutex);
        auto* rawPtr = entry.get();
        m_ProgramCache[path] = std::move(entry);
        return rawPtr;
    }

    nri::Pipeline* PostProcessMaterialExecutor::GetOrCreatePipeline(CachedProgram& cached, nri::Format format) {
        if (!m_Initialized || !cached.Program || !cached.PipelineLayout.IsValid()) return nullptr;
        const uint32_t key = static_cast<uint32_t>(format);
        if (const auto it = cached.PipelinesByFormat.find(key); it != cached.PipelinesByFormat.end()) {
            if (nri::Pipeline* pso = it->second.Get()) {
                return pso;
            }
        }

        RHIGraphicsPipelineDesc desc{};
        desc.Layout = &cached.PipelineLayout;
        desc.Shaders = { cached.Program->Vertex, cached.Program->Fragment };
        desc.Rasterizer.FillMode = nri::FillMode::SOLID;
        desc.Rasterizer.CullMode = nri::CullMode::NONE;
        desc.Rasterizer.FrontCounterClockwise = true;
        desc.DepthStencil.DepthTestEnable = false;
        desc.DepthStencil.DepthWriteEnable = false;
        desc.DepthStencil.StencilEnable = false;
        desc.DepthStencil.DepthStencilFormat = nri::Format::UNKNOWN;
        desc.SampleCount = 1u;
        desc.ColorAttachments = { RHIBlendAttachmentDesc::Opaque() };
        desc.ColorAttachmentFormats = { format };
        desc.VertexInput = {};

        nri::Pipeline* pso = RHIPipelineCache::Get().GetOrCreateGraphicsPipeline(desc);
        if (pso) {
            cached.PipelinesByFormat[key] = pso;
        }
        return pso;
    }

    void PostProcessMaterialExecutor::BuildFramePlan(const RenderWorld& world,
                                                     bool isVisibilityRoute,
                                                     bool hasScreenNormal,
                                                     bool hasVelocity,
                                                     bool hasCustomDepth,
                                                     PostProcessMaterialPlan& outPlan) {
        outPlan.Clear();
        if (!m_Initialized || world.PostProcessVolumes.empty()) {
            return;
        }

        const uint32_t maxVolumes = static_cast<uint32_t>(world.PostProcessVolumes.size());
        uint32_t activeVolumes = 0u;

        for (uint32_t vi = 0u; vi < maxVolumes; ++vi) {
            const auto& vol = world.PostProcessVolumes[vi];
            if (!vol.Enabled || vol.EffectiveWeight <= 0.0f || vol.Blendables.empty()) continue;

            bool volumeContributed = false;
            for (size_t bi = 0u; bi < vol.Blendables.size() && bi < kMaxPostProcessBlendablesPerVolume; ++bi) {
                const auto& entry = vol.Blendables[bi];
                if (!entry.Enabled || entry.Weight <= 0.0f || entry.MaterialPath.empty()) continue;

                const float effectiveWeight = std::clamp(vol.EffectiveWeight * entry.Weight, 0.0f, 1.0f);
                if (effectiveWeight <= 0.0f) continue;

                CachedProgram* cached = ResolveOrCompileProgram(entry.MaterialPath);
                if (!cached || !cached->Program) continue;
                const auto& prog = *cached->Program;

                const PostProcessInjectionLocation loc = ParseLocation(prog.PostProcessLocation);
                uint32_t runtimeMask = prog.SceneTextureMask;
                bool skipBlendable = false;

                // Check each referenced SceneTexture bit against route/location availability.
                for (uint32_t bitIdx = 0u; bitIdx < 11u; ++bitIdx) {
                    const uint32_t bit = (1u << bitIdx);
                    if ((prog.SceneTextureMask & bit) == 0u) continue;
                    const auto stId = static_cast<MaterialSceneTextureId>(bitIdx);
                    std::string reason;
                    const bool avail = IsSceneTextureAvailableAtLocation(
                        stId, LocationToString(loc), isVisibilityRoute, hasScreenNormal, hasVelocity, &reason);
                    bool customAvail = avail;
                    if (stId == MaterialSceneTextureId::CustomDepth || stId == MaterialSceneTextureId::CustomStencil) {
                        customAvail = hasCustomDepth;
                        if (!hasCustomDepth) {
                            reason = "CustomDepth/CustomStencil target absent (0 tagged primitives)";
                        }
                    }
                    if (!customAvail) {
                        runtimeMask &= ~bit;
                        if ((prog.SceneTextureErrorMask & bit) != 0u) {
                            KITE_CORE_WARN("PostProcessMaterialExecutor: skipping '{0}' at '{1}': {2}",
                                           entry.MaterialPath, LocationToString(loc), reason);
                            skipBlendable = true;
                            break;
                        }
                    }
                }
                if (skipBlendable) continue;

                PostProcessResolvedPass pass{};
                pass.MaterialPath = entry.MaterialPath;
                pass.Location = loc;
                pass.VolumePriority = vol.Priority;
                pass.MaterialPriority = prog.PostProcessPriority;
                pass.EffectiveWeight = effectiveWeight;
                pass.SceneTextureMask = prog.SceneTextureMask;
                pass.RuntimeAvailableMask = runtimeMask;
                pass.Program = cached->Program;

                outPlan.SceneTextureMaskUsed |= runtimeMask;
                volumeContributed = true;
                ++outPlan.ActiveBlendableCount;

                switch (loc) {
                    case PostProcessInjectionLocation::BeforeTranslucency:
                        outPlan.BeforeTranslucency.push_back(std::move(pass));
                        break;
                    case PostProcessInjectionLocation::BeforeBloom:
                        outPlan.BeforeBloom.push_back(std::move(pass));
                        break;
                    case PostProcessInjectionLocation::ReplacingTonemapper:
                        outPlan.ReplacingTonemapper.push_back(std::move(pass));
                        break;
                    case PostProcessInjectionLocation::AfterTonemapping:
                        outPlan.AfterTonemapping.push_back(std::move(pass));
                        break;
                }
            }

            if (volumeContributed) {
                ++activeVolumes;
            }
        }
        outPlan.ActiveVolumeCount = activeVolumes;

        auto sortBucket = [](std::vector<PostProcessResolvedPass>& bucket, PostProcessInjectionLocation loc) {
            std::sort(bucket.begin(), bucket.end(),
                      [](const PostProcessResolvedPass& a, const PostProcessResolvedPass& b) {
                          return std::tie(a.VolumePriority, a.MaterialPriority, a.MaterialPath) <
                                 std::tie(b.VolumePriority, b.MaterialPriority, b.MaterialPath);
                      });
            for (size_t i = 0; i < bucket.size(); ++i) {
                bucket[i].PassName = std::string(LocationNamePrefix(loc)) + "_" + std::to_string(i);
            }
        };
        sortBucket(outPlan.BeforeTranslucency, PostProcessInjectionLocation::BeforeTranslucency);
        sortBucket(outPlan.BeforeBloom, PostProcessInjectionLocation::BeforeBloom);
        sortBucket(outPlan.ReplacingTonemapper, PostProcessInjectionLocation::ReplacingTonemapper);
        sortBucket(outPlan.AfterTonemapping, PostProcessInjectionLocation::AfterTonemapping);

        const uint32_t gbufferMask =
            MaterialSceneTextureBit(MaterialSceneTextureId::BaseColor) |
            MaterialSceneTextureBit(MaterialSceneTextureId::Roughness) |
            MaterialSceneTextureBit(MaterialSceneTextureId::Metallic) |
            MaterialSceneTextureBit(MaterialSceneTextureId::ShadingModel);
        const uint32_t worldNormalBit = MaterialSceneTextureBit(MaterialSceneTextureId::WorldNormal);
        const uint32_t customMask =
            MaterialSceneTextureBit(MaterialSceneTextureId::CustomDepth) |
            MaterialSceneTextureBit(MaterialSceneTextureId::CustomStencil);

        outPlan.NeedsGBuffer =
            ((outPlan.SceneTextureMaskUsed & gbufferMask) != 0u) ||
            (isVisibilityRoute && ((outPlan.SceneTextureMaskUsed & worldNormalBit) != 0u));
        outPlan.NeedsScreenNormal =
            !isVisibilityRoute && ((outPlan.SceneTextureMaskUsed & worldNormalBit) != 0u);
        outPlan.NeedsCustomDepth =
            (outPlan.SceneTextureMaskUsed & customMask) != 0u;
        outPlan.NeedsSceneDepth =
            (!outPlan.BeforeTranslucency.empty() || !outPlan.BeforeBloom.empty() || !outPlan.ReplacingTonemapper.empty());

        outPlan.NeedsInternalPing =
            !outPlan.BeforeTranslucency.empty() || !outPlan.BeforeBloom.empty();
        outPlan.ReplacingTonemapperActive = !outPlan.ReplacingTonemapper.empty();
        outPlan.NeedsOutputPing0 =
            !outPlan.AfterTonemapping.empty() || (outPlan.ReplacingTonemapper.size() >= 2u);
        outPlan.NeedsOutputPing1 =
            outPlan.AfterTonemapping.size() >= 2u;
    }

    void PostProcessMaterialExecutor::DeclareLocation(RenderGraph& graph,
                                                      PostProcessInjectionLocation location,
                                                      const std::vector<PostProcessResolvedPass>& passes,
                                                      const PostProcessLocationTargets& targets,
                                                      const PostProcessMaterialSceneContext& sceneCtx) {
        if (passes.empty()) return;
        using Layout = RHIResourceLayout;
        using Access = RenderGraph::Access;
        using Load = RenderGraph::Load;

        auto appendSceneReads = [&](std::vector<RenderGraph::Use>& uses,
                                    RenderGraph::Resource writeTarget,
                                    uint32_t mask) {
            auto pushUniqueRead = [&](RenderGraph::Resource res) {
                if (res == UINT32_MAX || res == writeTarget) return;
                for (const auto& u : uses) {
                    if (u.Texture == res) return;
                }
                uses.push_back({ res, Layout::ShaderResource });
            };
            if ((mask & MaterialSceneTextureBit(MaterialSceneTextureId::SceneColor)) != 0u &&
                sceneCtx.SceneColorRes != UINT32_MAX && sceneCtx.SceneColorRes != writeTarget) {
                pushUniqueRead(sceneCtx.SceneColorRes);
            }
            if ((mask & MaterialSceneTextureBit(MaterialSceneTextureId::SceneDepth)) != 0u) {
                pushUniqueRead(sceneCtx.SceneDepthRes);
            }
            if ((mask & MaterialSceneTextureBit(MaterialSceneTextureId::WorldNormal)) != 0u) {
                if (sceneCtx.IsVisBufferActive) pushUniqueRead(sceneCtx.GBufferRes[1]);
                else pushUniqueRead(sceneCtx.WorldNormalRes);
            }
            if ((mask & (MaterialSceneTextureBit(MaterialSceneTextureId::BaseColor) |
                         MaterialSceneTextureBit(MaterialSceneTextureId::Roughness) |
                         MaterialSceneTextureBit(MaterialSceneTextureId::Metallic) |
                         MaterialSceneTextureBit(MaterialSceneTextureId::ShadingModel))) != 0u) {
                pushUniqueRead(sceneCtx.GBufferRes[0]);
                pushUniqueRead(sceneCtx.GBufferRes[1]);
                pushUniqueRead(sceneCtx.GBufferRes[2]);
            }
            if ((mask & MaterialSceneTextureBit(MaterialSceneTextureId::Velocity)) != 0u) {
                pushUniqueRead(sceneCtx.VelocityRes);
            }
            if ((mask & MaterialSceneTextureBit(MaterialSceneTextureId::CustomDepth)) != 0u) {
                pushUniqueRead(sceneCtx.CustomDepthRes);
            }
            if ((mask & MaterialSceneTextureBit(MaterialSceneTextureId::CustomStencil)) != 0u) {
                pushUniqueRead(sceneCtx.CustomStencilRes);
            }
        };

        const size_t n = passes.size();
        if (targets.InPlaceMode) {
            if (targets.MainRes == UINT32_MAX || targets.PingRes == UINT32_MAX) return;
            const bool odd = (n % 2u) == 1u;
            if (odd) {
                const std::string copyName = std::string(LocationNamePrefix(location)) + "_Copy";
                graph.AddPass(copyName, {
                    { targets.MainRes, Layout::CopySource },
                    { targets.PingRes, Layout::CopyDest, Access::Write }
                });
            }
            for (size_t i = 0; i < n; ++i) {
                const bool readPing = odd ? ((i % 2u) == 0u) : ((i % 2u) == 1u);
                const RenderGraph::Resource srcRes = readPing ? targets.PingRes : targets.MainRes;
                const RenderGraph::Resource dstRes = readPing ? targets.MainRes : targets.PingRes;
                std::vector<RenderGraph::Use> uses;
                uses.push_back({ srcRes, Layout::ShaderResource });
                appendSceneReads(uses, dstRes, passes[i].RuntimeAvailableMask);
                uses.push_back({ dstRes, Layout::ColorAttachment, Access::Write, Load::Clear });
                graph.AddPass(passes[i].PassName, std::move(uses));
            }
            return;
        }

        // Output mode: reads SourceRes and ends in MainRes, using PingRes/Ping2Res when n >= 2.
        if (targets.SourceRes == UINT32_MAX || targets.MainRes == UINT32_MAX) return;
        for (size_t i = 0; i < n; ++i) {
            RenderGraph::Resource srcRes = targets.SourceRes;
            if (i > 0u) {
                const bool prevWasPing1 = ((i - 1u) % 2u == 0u);
                srcRes = prevWasPing1 ? targets.PingRes : targets.Ping2Res;
                if (srcRes == UINT32_MAX) srcRes = targets.PingRes;
            }
            RenderGraph::Resource dstRes = targets.MainRes;
            if (i + 1u < n) {
                dstRes = ((i % 2u) == 0u) ? targets.PingRes : targets.Ping2Res;
                if (dstRes == UINT32_MAX) dstRes = targets.PingRes;
            }
            std::vector<RenderGraph::Use> uses;
            uses.push_back({ srcRes, Layout::ShaderResource });
            appendSceneReads(uses, dstRes, passes[i].RuntimeAvailableMask);
            uses.push_back({ dstRes, Layout::ColorAttachment, Access::Write, Load::Clear });
            graph.AddPass(passes[i].PassName, std::move(uses));
        }
    }

    bool PostProcessMaterialExecutor::PopulateParameterBuffer(const CompiledMaterialGraphProgram& program,
                                                              RHIBuffer& buffer) {
        const auto* matCB = program.Reflection.FindConstantBuffer("MaterialParameters");
        if (!matCB || matCB->Size == 0u) return true;
        std::vector<uint8_t> staging(matCB->Size, 0u);
        for (const auto& prop : program.DefaultProperties) {
            if (prop.Desc.ConstantBufferName != "MaterialParameters") continue;
            if (prop.Desc.Size == 0u || prop.Desc.Offset + prop.Desc.Size > staging.size()) continue;
            const size_t copyBytes = std::min<size_t>(prop.Desc.Size, sizeof(glm::vec4));
            std::memcpy(staging.data() + prop.Desc.Offset, &prop.Vec4Val, copyBytes);
        }
        return buffer.UpdateData(staging.data(), staging.size());
    }

    bool PostProcessMaterialExecutor::PrepareLocation(const RenderPassContext& context,
                                                      PassRecorder& recorder,
                                                      PostProcessInjectionLocation location,
                                                      const std::vector<PostProcessResolvedPass>& passes,
                                                      const PostProcessLocationTargets& targets,
                                                      const PostProcessMaterialSceneContext& sceneCtx) {
        if (passes.empty()) return true;
        if (!m_Initialized || !context.Graph || !context.View) return false;

        auto& pool = m_DescriptorPools[m_CurrentPoolSlot];
        if (!pool.IsValid()) return false;

        const size_t n = passes.size();
        const bool odd = (n % 2u) == 1u;

        if (targets.InPlaceMode) {
            nri::Texture* mainNative = targets.MainNative ? targets.MainNative : (targets.MainTex ? targets.MainTex->GetNative() : nullptr);
            if (!mainNative || !targets.PingTex) return false;
            if (odd) {
                const std::string copyName = std::string(LocationNamePrefix(location)) + "_Copy";
                PreparedDrawData copyDraw{};
                copyDraw.PassName = copyName;
                copyDraw.IsCopyPass = true;
                copyDraw.CopySrcNative = mainNative;
                copyDraw.CopyDstNative = targets.PingTex->GetNative();
                m_PreparedDraws[copyName] = std::move(copyDraw);
            }
            if (!odd && !targets.MainTex) return false;
        } else {
            if (!targets.SourceTex || !targets.MainNative || !targets.MainRTV) return false;
        }

        for (size_t i = 0; i < n; ++i) {
            const auto& pass = passes[i];
            CachedProgram* cached = ResolveOrCompileProgram(pass.MaterialPath);
            if (!cached || !cached->Program) return false;
            nri::Pipeline* pso = GetOrCreatePipeline(*cached, targets.TargetFormat);
            if (!pso) return false;

            RHITexture* input0Tex = nullptr;
            RHITexture* dstTexObj = nullptr;
            nri::Texture* dstNative = nullptr;
            nri::Descriptor* dstRTV = nullptr;

            if (targets.InPlaceMode) {
                const bool readPing = odd ? ((i % 2u) == 0u) : ((i % 2u) == 1u);
                input0Tex = readPing ? targets.PingTex : targets.MainTex;
                dstTexObj = readPing ? targets.MainTex : targets.PingTex;
                dstNative = readPing ? targets.MainNative : dstTexObj->GetNative();
                dstRTV = readPing ? targets.MainRTV : dstTexObj->GetRTV();
            } else {
                if (i == 0u) {
                    input0Tex = targets.SourceTex;
                } else {
                    const bool prevWasPing1 = ((i - 1u) % 2u == 0u);
                    input0Tex = (prevWasPing1 || !targets.Ping2Tex) ? targets.PingTex : targets.Ping2Tex;
                }
                if (i + 1u < n) {
                    dstTexObj = ((i % 2u) == 0u || !targets.Ping2Tex) ? targets.PingTex : targets.Ping2Tex;
                    dstNative = dstTexObj ? dstTexObj->GetNative() : nullptr;
                    dstRTV = dstTexObj ? dstTexObj->GetRTV() : nullptr;
                } else {
                    dstNative = targets.MainNative;
                    dstRTV = targets.MainRTV;
                }
            }
            if (!input0Tex || !input0Tex->GetSRV() || !dstNative || !dstRTV) return false;

            if (!recorder.PrepareUniform(pass.PassName, sizeof(FrameConstantsGPU))) {
                return false;
            }
            RHIBuffer* frameBuf = context.View->PreparePassUniform(pass.PassName, sizeof(FrameConstantsGPU));
            if (!frameBuf || !frameBuf->GetCBV()) return false;

            RHIBuffer* paramBuf = nullptr;
            if (const auto* matCB = cached->Program->Reflection.FindConstantBuffer("MaterialParameters")) {
                paramBuf = context.View->PreparePassUniform(pass.PassName + "_Params", std::max<uint32_t>(matCB->Size, 16u));
                if (!paramBuf || !paramBuf->GetCBV() ||
                    !PopulateParameterBuffer(*cached->Program, *paramBuf) ||
                    !context.Graph->DeclareRead(pass.PassName, paramBuf->GetCBV())) {
                    return false;
                }
            }

            PreparedDrawData draw{};
            draw.PassName = pass.PassName;
            draw.Pipeline = pso;
            draw.Layout = &cached->PipelineLayout;
            draw.Pool = &pool;
            draw.Input0Tex = input0Tex;
            draw.DstNative = dstNative;
            draw.DstRTV = dstRTV;
            draw.Width = targets.Width;
            draw.Height = targets.Height;

            uint32_t bits = 0u;
            std::memcpy(&bits, &pass.EffectiveWeight, sizeof(float));
            draw.Push.BlendWeightBits = bits;
            draw.Push.LocationIndex = static_cast<uint32_t>(location);
            draw.Push.Flags = 0u;
            if (location == PostProcessInjectionLocation::ReplacingTonemapper) {
                draw.Push.Flags |= 3u; // REPLACING_TONEMAPPER | FORCE_ALPHA_OPAQUE
            }

            const float iw = static_cast<float>(std::max(sceneCtx.InternalWidth, 1u));
            const float ih = static_cast<float>(std::max(sceneCtx.InternalHeight, 1u));
            const float ow = static_cast<float>(std::max(sceneCtx.OutputWidth, 1u));
            const float oh = static_cast<float>(std::max(sceneCtx.OutputHeight, 1u));
            const float tw = static_cast<float>(std::max(targets.Width, 1u));
            const float th = static_cast<float>(std::max(targets.Height, 1u));

            draw.FrameCB.InternalSizeAndInvSize = glm::vec4(iw, ih, 1.0f / iw, 1.0f / ih);
            draw.FrameCB.OutputSizeAndInvSize = glm::vec4(ow, oh, 1.0f / ow, 1.0f / oh);
            draw.FrameCB.TargetSizeAndInvSize = glm::vec4(tw, th, 1.0f / tw, 1.0f / th);
            draw.FrameCB.CameraPosAndTime = glm::vec4(sceneCtx.CameraPos, sceneCtx.TimeSeconds);
            draw.FrameCB.CameraForwardAndNear = glm::vec4(sceneCtx.CameraForward, sceneCtx.NearPlane);
            draw.FrameCB.SunDirAndFar = glm::vec4(sceneCtx.SunDir, sceneCtx.FarPlane);
            draw.FrameCB.ProjParams = glm::vec4(
                sceneCtx.NearPlane, sceneCtx.FarPlane, 1.0f, sceneCtx.IsVisBufferActive ? 1.0f : 0.0f);
            draw.FrameCB.InvViewProjection = sceneCtx.InvViewProjectionZO;
            draw.FrameCB.AvailableMaskAndMeta = glm::uvec4(
                pass.RuntimeAvailableMask, static_cast<uint32_t>(location), draw.Push.Flags, 0u);

            if (!frameBuf->UpdateData(&draw.FrameCB, sizeof(FrameConstantsGPU))) {
                return false;
            }

            auto safeSrv = [&](const RHITexture* candidate, RHITexture& fallback) -> nri::Descriptor* {
                if (candidate && candidate->IsValid() && candidate->GetNative() != dstNative && candidate->GetSRV()) {
                    return candidate->GetSRV();
                }
                return fallback.GetSRV();
            };

            const auto& sets = cached->AutoLayout.DescriptorSets;
            for (uint32_t setIdx = 0u; setIdx < static_cast<uint32_t>(sets.size()); ++setIdx) {
                nri::DescriptorSet* dset = pool.AllocateDescriptorSet(cached->PipelineLayout, setIdx);
                if (!dset) return false;

                const auto& setStorage = sets[setIdx];
                if (setStorage.RegisterSpace == 0u) {
                    draw.Set0 = dset;
                    draw.Set0Index = setIdx;
                } else if (setStorage.RegisterSpace == 1u) {
                    draw.Set1 = dset;
                    draw.Set1Index = setIdx;
                }

                std::vector<RHIDescriptorPool::RHISingleDescriptorRangeUpdate> rangeUpdates;
                rangeUpdates.reserve(setStorage.Ranges.size());
                for (uint32_t rIdx = 0u; rIdx < static_cast<uint32_t>(setStorage.Ranges.size()); ++rIdx) {
                    const auto& range = setStorage.Ranges[rIdx];
                    for (uint32_t slot = 0u; slot < range.descriptorNum; ++slot) {
                        const uint32_t reg = range.baseRegisterIndex + slot;
                        if (setStorage.RegisterSpace == 0u) {
                            if (range.descriptorType == nri::DescriptorType::CONSTANT_BUFFER) {
                                nri::Descriptor* cbv = (reg == 2u && paramBuf) ? paramBuf->GetCBV() : frameBuf->GetCBV();
                                if (!cbv) return false;
                                if (range.descriptorNum == 1u) {
                                    rangeUpdates.push_back({ rIdx, cbv });
                                }
                            } else if (range.descriptorType == nri::DescriptorType::SAMPLER) {
                                nri::Descriptor* smp = (reg == 1u)
                                    ? m_PointClampSampler.GetNative()
                                    : m_LinearClampSampler.GetNative();
                                if (!smp) return false;
                                if (range.descriptorNum == 1u) {
                                    rangeUpdates.push_back({ rIdx, smp });
                                } else if (!pool.UpdateSampler(dset, rIdx, slot, smp)) {
                                    return false;
                                }
                            } else if (range.descriptorType == nri::DescriptorType::TEXTURE) {
                                nri::Descriptor* srv = m_FallbackRGBA16F.GetSRV();
                                switch (reg) {
                                    case 3u: srv = input0Tex->GetSRV(); break;
                                    case 4u:
                                        srv = (sceneCtx.SceneColorTex && sceneCtx.SceneColorTex->GetNative() != dstNative &&
                                               sceneCtx.SceneColorTex->GetSRV())
                                            ? sceneCtx.SceneColorTex->GetSRV()
                                            : input0Tex->GetSRV();
                                        break;
                                    case 5u: srv = safeSrv(sceneCtx.SceneDepthTex, m_FallbackR32F); break;
                                    case 6u: srv = safeSrv(sceneCtx.WorldNormalTex, m_FallbackRGBA16F); break;
                                    case 7u: srv = safeSrv(sceneCtx.GBufferTex[0], m_FallbackRGBA16F); break;
                                    case 8u: srv = safeSrv(sceneCtx.GBufferTex[1], m_FallbackRGBA16F); break;
                                    case 9u: srv = safeSrv(sceneCtx.GBufferTex[2], m_FallbackRGBA16F); break;
                                    case 10u: srv = safeSrv(sceneCtx.VelocityTex, m_FallbackRG16F); break;
                                    case 11u: srv = safeSrv(sceneCtx.CustomDepthTex, m_FallbackR32F); break;
                                    case 12u: srv = safeSrv(sceneCtx.CustomStencilTex, m_FallbackR8UInt); break;
                                    default: break;
                                }
                                if (!srv || !context.Graph->DeclareRead(pass.PassName, srv)) {
                                    return false;
                                }
                                if (range.descriptorNum == 1u) {
                                    rangeUpdates.push_back({ rIdx, srv });
                                } else if (!pool.UpdateTexture(dset, rIdx, slot, srv)) {
                                    return false;
                                }
                            }
                        } else if (setStorage.RegisterSpace == 1u) {
                            if (range.descriptorType == nri::DescriptorType::TEXTURE) {
                                nri::Descriptor* userSrv = m_FallbackWhiteRGBA8.GetSRV();
                                if (!userSrv || !context.Graph->DeclareRead(pass.PassName, userSrv)) {
                                    return false;
                                }
                                if (range.descriptorNum == 1u) {
                                    rangeUpdates.push_back({ rIdx, userSrv });
                                } else if (!pool.UpdateTexture(dset, rIdx, slot, userSrv)) {
                                    return false;
                                }
                            } else if (range.descriptorType == nri::DescriptorType::SAMPLER) {
                                nri::Descriptor* smp = m_LinearClampSampler.GetNative();
                                if (!smp) return false;
                                if (range.descriptorNum == 1u) {
                                    rangeUpdates.push_back({ rIdx, smp });
                                } else if (!pool.UpdateSampler(dset, rIdx, slot, smp)) {
                                    return false;
                                }
                            }
                        }
                    }
                }
                if (!rangeUpdates.empty() && !pool.UpdateSingleDescriptorRanges(dset, rangeUpdates)) {
                    return false;
                }
                if (!context.Graph->DeclareRead(pass.PassName, dset)) return false;
            }

            m_PreparedDraws[pass.PassName] = std::move(draw);
        }
        return true;
    }

    bool PostProcessMaterialExecutor::RecordLocation(RHI::RHICommandBuffer& commands,
                                                     PassRecorder& recorder,
                                                     PostProcessInjectionLocation location,
                                                     const std::vector<PostProcessResolvedPass>& passes,
                                                     const PostProcessLocationTargets& targets,
                                                     const PostProcessMaterialSceneContext&,
                                                     uint32_t& drawCallCount) {
        if (passes.empty()) return true;
        if (!m_Initialized) return false;

        if (targets.InPlaceMode && (passes.size() % 2u) == 1u) {
            const std::string copyName = std::string(LocationNamePrefix(location)) + "_Copy";
            const auto it = m_PreparedDraws.find(copyName);
            if (it == m_PreparedDraws.end() || !it->second.CopySrcNative || !it->second.CopyDstNative) return false;
            if (!recorder.BeginPass(copyName)) return false;
            commands.CopyTexture(*it->second.CopyDstNative, nullptr, *it->second.CopySrcNative, nullptr);
        }

        for (const auto& pass : passes) {
            const auto it = m_PreparedDraws.find(pass.PassName);
            if (it == m_PreparedDraws.end()) return false;
            const auto& draw = it->second;
            if (!draw.Pipeline || !draw.Layout || !draw.DstRTV || !draw.Pool || !draw.Set0) return false;
            if (!recorder.BeginPass(draw.PassName)) return false;

            nri::AttachmentDesc colorAttach{};
            colorAttach.descriptor = draw.DstRTV;
            colorAttach.loadOp = nri::LoadOp::CLEAR;
            colorAttach.storeOp = nri::StoreOp::STORE;
            nri::RenderingDesc renderDesc{};
            renderDesc.colors = &colorAttach;
            renderDesc.colorNum = 1u;
            recorder.BeginRendering(renderDesc);

            commands.SetViewport({ 0.0f, 0.0f, static_cast<float>(draw.Width), static_cast<float>(draw.Height), 0.0f, 1.0f });
            commands.SetScissor({ 0, 0, static_cast<nri::Dim_t>(draw.Width), static_cast<nri::Dim_t>(draw.Height) });
            commands.SetPipeline(draw.Pipeline);
            commands.SetPipelineLayout(nri::BindPoint::GRAPHICS, *draw.Layout);
            commands.SetRootConstants(0u, &draw.Push, sizeof(draw.Push), nri::BindPoint::GRAPHICS);

            draw.Pool->Bind(commands.GetNative());
            if (!recorder.BindDescriptor(draw.Set0Index, draw.Set0, nri::BindPoint::GRAPHICS)) {
                recorder.EndRendering();
                return false;
            }
            if (draw.Set1 && !recorder.BindDescriptor(draw.Set1Index, draw.Set1, nri::BindPoint::GRAPHICS)) {
                recorder.EndRendering();
                return false;
            }
            commands.Draw(3u, 1u, 0u, 0u);
            recorder.EndRendering();
            ++drawCallCount;
        }
        return true;
    }

    RHITexture* PostProcessMaterialExecutor::EnsureFallbackInternalPing(uint32_t width, uint32_t height, RHITextureFormat format) {
        if (!m_Initialized || width == 0u || height == 0u) return nullptr;
        if (m_FallbackInternalPing.IsValid() &&
            m_FallbackInternalPing.GetWidth() == width &&
            m_FallbackInternalPing.GetHeight() == height &&
            m_FallbackInternalPing.GetFormat() == format &&
            m_FallbackInternalPing.GetHandle().Epoch == m_DeviceEpoch) {
            return &m_FallbackInternalPing;
        }
        m_FallbackInternalPing.Shutdown();
        auto desc = RHITextureDesc::RenderTarget2D(width, height, format, "PPMat_FallbackInternalPing");
        desc.Usage = desc.Usage | RHITextureUsage::ShaderResource | RHITextureUsage::CopySource | RHITextureUsage::CopyDest;
        return m_FallbackInternalPing.Init(desc) ? &m_FallbackInternalPing : nullptr;
    }

    RHITexture* PostProcessMaterialExecutor::EnsureFallbackOutputPing0(uint32_t width, uint32_t height, RHITextureFormat format) {
        if (!m_Initialized || width == 0u || height == 0u) return nullptr;
        if (m_FallbackOutputPing0.IsValid() &&
            m_FallbackOutputPing0.GetWidth() == width &&
            m_FallbackOutputPing0.GetHeight() == height &&
            m_FallbackOutputPing0.GetFormat() == format &&
            m_FallbackOutputPing0.GetHandle().Epoch == m_DeviceEpoch) {
            return &m_FallbackOutputPing0;
        }
        m_FallbackOutputPing0.Shutdown();
        auto desc = RHITextureDesc::RenderTarget2D(width, height, format, "PPMat_FallbackOutputPing0");
        desc.Usage = desc.Usage | RHITextureUsage::ShaderResource | RHITextureUsage::CopySource | RHITextureUsage::CopyDest;
        return m_FallbackOutputPing0.Init(desc) ? &m_FallbackOutputPing0 : nullptr;
    }

    RHITexture* PostProcessMaterialExecutor::EnsureFallbackOutputPing1(uint32_t width, uint32_t height, RHITextureFormat format) {
        if (!m_Initialized || width == 0u || height == 0u) return nullptr;
        if (m_FallbackOutputPing1.IsValid() &&
            m_FallbackOutputPing1.GetWidth() == width &&
            m_FallbackOutputPing1.GetHeight() == height &&
            m_FallbackOutputPing1.GetFormat() == format &&
            m_FallbackOutputPing1.GetHandle().Epoch == m_DeviceEpoch) {
            return &m_FallbackOutputPing1;
        }
        m_FallbackOutputPing1.Shutdown();
        auto desc = RHITextureDesc::RenderTarget2D(width, height, format, "PPMat_FallbackOutputPing1");
        desc.Usage = desc.Usage | RHITextureUsage::ShaderResource | RHITextureUsage::CopySource | RHITextureUsage::CopyDest;
        return m_FallbackOutputPing1.Init(desc) ? &m_FallbackOutputPing1 : nullptr;
    }

    RenderPassResult PostProcessBeforeTranslucencyPass::Configure(const RenderPassContext&) {
        if (!m_Frame || !m_Frame->Executor || !m_Frame->Plan ||
            m_Frame->Plan->BeforeTranslucency.empty()) {
            return RenderPassResult{ RenderPassStatus::Disabled, "no_before_translucency_materials" };
        }
        if (!m_Frame->Executor->IsInitialized()) {
            return RenderPassResult::Failed("PostProcessBeforeTranslucencyPass: executor not initialized");
        }
        return {};
    }

    void PostProcessBeforeTranslucencyPass::Declare(RenderGraph& graph) {
        if (!m_Frame || !m_Frame->Executor || !m_Frame->Plan) return;
        m_Frame->Executor->DeclareLocation(
            graph, PostProcessInjectionLocation::BeforeTranslucency,
            m_Frame->Plan->BeforeTranslucency, m_Frame->Targets, m_Frame->SceneContext);
    }

    RenderPassResult PostProcessBeforeTranslucencyPass::Prepare(const RenderPassContext& context) {
        if (!m_Frame || !m_Frame->Executor || !m_Frame->Plan) {
            return RenderPassResult::Failed("PostProcessBeforeTranslucencyPass: missing inputs");
        }
        m_Recorder.Reset(&context);
        if (!m_Frame->Executor->PrepareLocation(
                context, m_Recorder, PostProcessInjectionLocation::BeforeTranslucency,
                m_Frame->Plan->BeforeTranslucency, m_Frame->Targets, m_Frame->SceneContext)) {
            return RenderPassResult::Failed("PostProcessBeforeTranslucencyPass: prepare failed");
        }
        return {};
    }

    RenderPassResult PostProcessBeforeTranslucencyPass::Record(const RenderPassContext& context) {
        if (!context.Commands || !m_Frame || !m_Frame->Executor || !m_Frame->Plan) {
            return RenderPassResult::Failed("PostProcessBeforeTranslucencyPass: missing record inputs");
        }
        m_Recorder.SetContext(&context);
        uint32_t localDraws = 0u;
        uint32_t& drawRef = m_Frame->DrawCallCount ? *m_Frame->DrawCallCount : localDraws;
        if (!m_Frame->Executor->RecordLocation(
                *context.Commands, m_Recorder, PostProcessInjectionLocation::BeforeTranslucency,
                m_Frame->Plan->BeforeTranslucency, m_Frame->Targets, m_Frame->SceneContext, drawRef)) {
            return RenderPassResult::Failed("PostProcessBeforeTranslucencyPass: record failed");
        }
        return {};
    }

    void PostProcessBeforeTranslucencyPass::Finalize(const RenderPassContext&, const RenderPassResult&) {
        m_Recorder.EndRendering();
        m_Recorder.Reset();
        m_Frame.reset();
    }

} // namespace Kite::Passes
