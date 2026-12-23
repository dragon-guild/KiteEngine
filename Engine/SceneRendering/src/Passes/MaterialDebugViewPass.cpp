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

#include "MaterialDebugViewPass.hpp"
#include <Kite/CustomMaterialProgram.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIVertexLayout.hpp>
#include <Kite/VisibilityBufferData.hpp>

#include <algorithm>
#include <array>
#include <cstring>

namespace Kite::Passes {
    using namespace RHI;

    namespace {
        struct alignas(256) ForwardDebugObjectCB {
            glm::mat4 World{ 1.0f };
            glm::mat4 ViewProj{ 1.0f };
            glm::vec4 BaseColor{ 0.5f, 0.5f, 0.5f, 1.0f };
            glm::vec4 Emissive{ 0.0f };
            glm::vec4 Params{ 0.5f, 0.0f, 1.0f, 1.0f };
            glm::uvec4 Meta{ 0u, kMaterialComplexityUnavailableSentinel, 0u, 0u };
            uint8_t Pad[256 - 208]{};
        };
        static_assert(sizeof(ForwardDebugObjectCB) == 256u, "ForwardDebugObjectCB must be 256 bytes");

        struct alignas(256) MaterialDebugResolveCB {
            glm::uvec4 Params0{ 0u };
            glm::vec4 SunDirAndMax{ 0.3f, 0.8f, 0.5f, 256.0f };
            glm::vec4 NearFarMisc{ 0.1f, 1000.0f, 0.0f, 0.0f };
            uint8_t Pad[256 - 48]{};
        };
        static_assert(sizeof(MaterialDebugResolveCB) == 256u, "MaterialDebugResolveCB must be 256 bytes");

        uint32_t CountLayoutDwords(const nri::PipelineLayoutDesc& desc) {
            uint32_t d = desc.rootDescriptorNum * 2u;
            for (uint32_t i = 0u; i < desc.rootConstantNum; ++i) {
                d += (desc.rootConstants[i].size + 3u) / 4u;
            }
            d += desc.descriptorSetNum;
            return d;
        }

        uint32_t MapShadingModelToGBufferID(const RenderMaterialData& mat) {
            if (mat.UseMaterialGraph) return static_cast<uint32_t>(VisGBufferShadingModel::ExtendedPBR);
            switch (mat.ShadingModelUE) {
                case MaterialShadingModel::SubsurfaceProfile: return static_cast<uint32_t>(VisGBufferShadingModel::SubsurfaceProfile);
                case MaterialShadingModel::Eye:               return static_cast<uint32_t>(VisGBufferShadingModel::Eye);
                case MaterialShadingModel::Hair:              return static_cast<uint32_t>(VisGBufferShadingModel::Hair);
                case MaterialShadingModel::SingleLayerWater:  return 9u;
                case MaterialShadingModel::ThinTranslucent:   return 10u;
                case MaterialShadingModel::Cloth:             return static_cast<uint32_t>(VisGBufferShadingModel::Sheen);
                case MaterialShadingModel::ClearCoat:         return static_cast<uint32_t>(VisGBufferShadingModel::ClearcoatAnisotropy);
                case MaterialShadingModel::TwoSidedFoliage:   return static_cast<uint32_t>(VisGBufferShadingModel::TwoSidedFoliage);
                case MaterialShadingModel::Unlit:             return static_cast<uint32_t>(VisGBufferShadingModel::EmptyOrForward);
                case MaterialShadingModel::DefaultLit:
                default:
                    return static_cast<uint32_t>(mat.SheenEnabled
                        ? VisGBufferShadingModel::Sheen
                        : VisGBufferShadingModel::StandardPBR);
            }
        }

        uint32_t HashMaterialID(const RenderMeshInstance& inst, const RenderMaterialData& mat) {
            uint64_t h = 14695981039346656037ull;
            auto mixStr = [&](std::string_view s) {
                for (unsigned char c : s) {
                    h ^= c;
                    h *= 1099511628211ull;
                }
            };
            if (!mat.MaterialPath.empty()) mixStr(mat.MaterialPath);
            else if (mat.RHIMaterialAsset) mixStr(mat.RHIMaterialAsset->GetName());
            else {
                h ^= static_cast<uint64_t>(inst.EntityID) + 1ull;
                h *= 1099511628211ull;
            }
            const uint32_t id = static_cast<uint32_t>((h ^ (h >> 32)) & 0xFFFFFFFFu);
            return id == 0u ? 1u : id;
        }
    } // namespace

    RHITexture* MaterialDebugViewPass::EnsureDebugTarget(uint32_t width, uint32_t height) {
        const uint32_t w = std::max(1u, width);
        const uint32_t h = std::max(1u, height);
        if (m_DebugOutTexture.IsValid() && m_DebugOutTexture.GetWidth() == w && m_DebugOutTexture.GetHeight() == h) {
            return &m_DebugOutTexture;
        }
        m_DebugOutTexture.Shutdown();
        auto desc = RHITextureDesc::StorageTexture2D(w, h, RHITextureFormat::RGBA16_FLOAT, "MaterialDebugViewOut");
        desc.Usage = desc.Usage | RHITextureUsage::CopySource;
        if (!m_DebugOutTexture.Init(desc)) {
            m_DebugOutTexture.Shutdown();
            return nullptr;
        }
        return &m_DebugOutTexture;
    }

    bool MaterialDebugViewPass::EnsureWorkTargets(uint32_t width, uint32_t height) {
        const uint32_t w = std::max(1u, width);
        const uint32_t h = std::max(1u, height);
        const uint32_t qw = std::max(1u, (w + 1u) >> 1u);
        const uint32_t qh = std::max(1u, (h + 1u) >> 1u);
        if (m_GBuffer0.IsValid() && m_GBuffer0.GetWidth() == w && m_GBuffer0.GetHeight() == h &&
            m_QuadOverdraw.IsValid() && m_QuadOverdraw.GetWidth() == qw && m_QuadOverdraw.GetHeight() == qh) {
            return true;
        }
        DestroyWorkTargets();
        auto makeRT = [&](RHITexture& t, RHITextureFormat fmt, const char* name) {
            auto d = RHITextureDesc::RenderTarget2D(w, h, fmt, name);
            d.Usage = d.Usage | RHITextureUsage::ShaderResource;
            return t.Init(d);
        };
        if (!makeRT(m_GBuffer0, RHITextureFormat::RGBA8_UNORM, "MatDbg_GBuf0") ||
            !makeRT(m_GBuffer1, RHITextureFormat::RGBA16_FLOAT, "MatDbg_GBuf1") ||
            !makeRT(m_GBuffer2, RHITextureFormat::RGBA16_FLOAT, "MatDbg_GBuf2") ||
            !makeRT(m_MaterialMeta, RHITextureFormat::RG32_UINT, "MatDbg_Meta") ||
            !m_WorkDepth.Init(RHITextureDesc::DepthStencil2D(w, h, RHITextureFormat::D32_FLOAT, "MatDbg_Depth"))) {
            DestroyWorkTargets();
            return false;
        }
        auto qDesc = RHITextureDesc::StorageTexture2D(qw, qh, RHITextureFormat::R32_UINT, "MatDbg_QuadOverdraw");
        qDesc.Usage = qDesc.Usage | RHITextureUsage::ShaderResource;
        if (!m_QuadOverdraw.Init(qDesc)) {
            DestroyWorkTargets();
            return false;
        }
        return true;
    }

    void MaterialDebugViewPass::DestroyWorkTargets() {
        m_GBuffer0.Shutdown();
        m_GBuffer1.Shutdown();
        m_GBuffer2.Shutdown();
        m_MaterialMeta.Shutdown();
        m_WorkDepth.Shutdown();
        m_QuadOverdraw.Shutdown();
    }

    bool MaterialDebugViewPass::EnsureObjectCBs(size_t count) {
        if (m_ObjectCBs.size() >= count) return true;
        const size_t prev = m_ObjectCBs.size();
        m_ObjectCBs.resize(count);
        for (size_t i = prev; i < count; ++i) {
            if (!m_ObjectCBs[i].Init(RHIBufferDesc::Constant(
                    sizeof(ForwardDebugObjectCB), RHIMemoryLocation::HostUpload, "MatDbg_ObjCB"))) {
                return false;
            }
        }
        return true;
    }

    bool MaterialDebugViewPass::Init(const RHIDevice& device) {
        Shutdown();
        const auto& caps = device.GetCapabilities();
        if (!caps.SupportsComputeShaders || !caps.SupportsStorageTextures) return false;

        auto zeroDesc = RHITextureDesc::StorageTexture2D(1u, 1u, RHITextureFormat::R32_UINT, "MatDbg_ZeroU");
        zeroDesc.Usage = zeroDesc.Usage | RHITextureUsage::ShaderResource;
        if (!m_ZeroTexU.Init(zeroDesc) ||
            !m_ResolveCB.Init(RHIBufferDesc::Constant(sizeof(MaterialDebugResolveCB), RHIMemoryLocation::HostUpload, "MatDbg_ResolveCB"))) {
            Shutdown();
            return false;
        }
        m_ZeroTexUInitialized = false;
        m_RunZeroInitThisFrame = false;

        std::filesystem::path geomPath, resolvePath;
        std::string geomSrc, resolveSrc;
        if (!LoadSceneShaderSource("ForwardMaterialDebug.hlsl", geomPath, geomSrc, "MaterialDebugViewPass") ||
            !LoadSceneShaderSource("MaterialDebugView.hlsl", resolvePath, resolveSrc, "MaterialDebugViewPass")) {
            Shutdown();
            return false;
        }
        const std::vector<RHIShaderMacro> clearMacros = { { "KITE_MAT_DEBUG_CLEAR_QUAD", "1" } };
        if (!CompileSceneShaderEntry(device, geomSrc, geomPath, "VSMain", RHIShaderStage::Vertex, m_GeomVS, "MatDbg VS") ||
            !CompileSceneShaderEntry(device, geomSrc, geomPath, "PSMain", RHIShaderStage::Fragment, m_GeomPS, "MatDbg PS") ||
            !CompileSceneShaderEntry(device, geomSrc, geomPath, "PSQuadOverdrawMain", RHIShaderStage::Fragment, m_QuadOverdrawPS, "MatDbg QuadPS") ||
            !CompileSceneShaderEntry(device, resolveSrc, resolvePath, "CSClearQuadOverdraw", RHIShaderStage::Compute, m_ClearQuadCS, "MatDbg ClearQuadCS", clearMacros, nullptr, "6_0") ||
            !CompileSceneShaderEntry(device, resolveSrc, resolvePath, "CSMain", RHIShaderStage::Compute, m_ResolveCS, "MatDbg ResolveCS", {}, nullptr, "6_0")) {
            Shutdown();
            return false;
        }

        // 1. Geometry GBuffer pipeline (b0 space0 root CBV = 2 DWORDs)
        {
            nri::RootDescriptorDesc rootCB{ 0u, nri::DescriptorType::CONSTANT_BUFFER, nri::StageBits::VERTEX_SHADER | nri::StageBits::FRAGMENT_SHADER };
            nri::PipelineLayoutDesc pl{};
            pl.rootRegisterSpace = 0u;
            pl.rootDescriptors = &rootCB;
            pl.rootDescriptorNum = 1u;
            pl.shaderStages = nri::StageBits::VERTEX_SHADER | nri::StageBits::FRAGMENT_SHADER;
            m_RootSignatureDwords = std::max(m_RootSignatureDwords, CountLayoutDwords(pl));
            if (CountLayoutDwords(pl) > 64u || !m_GeomLayout.Init(pl)) { Shutdown(); return false; }

            RHIGraphicsPipelineDesc pso{};
            pso.Layout = &m_GeomLayout;
            pso.Shaders = { m_GeomVS, m_GeomPS };
            pso.Rasterizer.FillMode = nri::FillMode::SOLID;
            pso.Rasterizer.CullMode = nri::CullMode::BACK;
            pso.Rasterizer.FrontCounterClockwise = true;
            pso.DepthStencil.DepthTestEnable = true;
            pso.DepthStencil.DepthWriteEnable = true;
            pso.DepthStencil.DepthCompareOp = nri::CompareOp::GREATER_EQUAL;
            pso.DepthStencil.StencilEnable = false;
            pso.DepthStencil.DepthStencilFormat = nri::Format::D32_SFLOAT;
            pso.SampleCount = 1u;
            pso.ColorAttachments = {
                RHIBlendAttachmentDesc::Opaque(),
                RHIBlendAttachmentDesc::Opaque(),
                RHIBlendAttachmentDesc::Opaque(),
                RHIBlendAttachmentDesc::Opaque()
            };
            pso.ColorAttachmentFormats = {
                nri::Format::RGBA8_UNORM,
                nri::Format::RGBA16_SFLOAT,
                nri::Format::RGBA16_SFLOAT,
                nri::Format::RG32_UINT
            };
            pso.VertexInput.Attributes = {
                { "POSITION", 0u, 0u, 0u, nri::Format::RGB32_SFLOAT, 0u },
                { "NORMAL",   0u, 1u, 12u, nri::Format::RGB32_SFLOAT, 0u }
            };
            pso.VertexInput.Streams = {
                { 0u, static_cast<uint16_t>(sizeof(RHIVertex3D)), nri::VertexStreamStepRate::PER_VERTEX }
            };
            m_GeomPipeline = RHIPipelineCache::Get().GetOrCreateGraphicsPipeline(pso);
            if (!m_GeomPipeline) { Shutdown(); return false; }
        }

        // 2. Forward Quad Overdraw pipeline (b0 space0 + u0 space1 = 3 DWORDs)
        {
            nri::RootDescriptorDesc rootCB{ 0u, nri::DescriptorType::CONSTANT_BUFFER, nri::StageBits::VERTEX_SHADER | nri::StageBits::FRAGMENT_SHADER };
            nri::DescriptorRangeDesc uavRange{ 0u, 1u, nri::DescriptorType::STORAGE_TEXTURE, nri::StageBits::FRAGMENT_SHADER, nri::DescriptorRangeBits::NONE };
            nri::DescriptorSetDesc s1{ 1u, &uavRange, 1u, nri::DescriptorSetBits::NONE };
            nri::PipelineLayoutDesc pl{};
            pl.rootRegisterSpace = 0u;
            pl.rootDescriptors = &rootCB;
            pl.rootDescriptorNum = 1u;
            pl.descriptorSets = &s1;
            pl.descriptorSetNum = 1u;
            pl.shaderStages = nri::StageBits::VERTEX_SHADER | nri::StageBits::FRAGMENT_SHADER;
            m_RootSignatureDwords = std::max(m_RootSignatureDwords, CountLayoutDwords(pl));
            if (CountLayoutDwords(pl) > 64u || !m_QuadOverdrawLayout.Init(pl)) { Shutdown(); return false; }

            RHIGraphicsPipelineDesc pso{};
            pso.Layout = &m_QuadOverdrawLayout;
            pso.Shaders = { m_GeomVS, m_QuadOverdrawPS };
            pso.Rasterizer.FillMode = nri::FillMode::SOLID;
            pso.Rasterizer.CullMode = nri::CullMode::NONE;
            pso.Rasterizer.FrontCounterClockwise = true;
            pso.DepthStencil.DepthTestEnable = false;
            pso.DepthStencil.DepthWriteEnable = false;
            pso.DepthStencil.DepthCompareOp = nri::CompareOp::ALWAYS;
            pso.DepthStencil.StencilEnable = false;
            pso.DepthStencil.DepthStencilFormat = nri::Format::D32_SFLOAT;
            pso.SampleCount = 1u;
            pso.ColorAttachments = {};
            pso.ColorAttachmentFormats = {};
            pso.VertexInput.Attributes = {
                { "POSITION", 0u, 0u, 0u, nri::Format::RGB32_SFLOAT, 0u },
                { "NORMAL",   0u, 1u, 12u, nri::Format::RGB32_SFLOAT, 0u }
            };
            pso.VertexInput.Streams = {
                { 0u, static_cast<uint16_t>(sizeof(RHIVertex3D)), nri::VertexStreamStepRate::PER_VERTEX }
            };
            m_QuadOverdrawPipeline = RHIPipelineCache::Get().GetOrCreateGraphicsPipeline(pso);
            if (!m_QuadOverdrawPipeline) { Shutdown(); return false; }

            RHIDescriptorRingDesc ring{};
            ring.PoolDesc.MaxStorageTextures = 4u;
            ring.PoolDesc.MaxDescriptorSets = 4u;
            ring.MinSlots = 3u;
            ring.MaxSlots = 8u;
            ring.DebugName = "MatDbg_QuadRing";
            if (!m_QuadDescRing.Init(ring, [this](RHIDescriptorPool& pool, std::vector<nri::DescriptorSet*>& out) {
                    out.resize(1u, nullptr);
                    out[0] = pool.AllocateDescriptorSet(m_QuadOverdrawLayout, 0u);
                    return out[0] != nullptr;
                })) { Shutdown(); return false; }
        }

        // 3. Clear Quad Overdraw compute pipeline (u0 space1 = 1 DWORD)
        {
            nri::DescriptorRangeDesc uavRange{ 0u, 1u, nri::DescriptorType::STORAGE_TEXTURE, nri::StageBits::COMPUTE_SHADER, nri::DescriptorRangeBits::NONE };
            nri::DescriptorSetDesc s1{ 1u, &uavRange, 1u, nri::DescriptorSetBits::NONE };
            nri::PipelineLayoutDesc pl{};
            pl.rootRegisterSpace = 0u;
            pl.descriptorSets = &s1;
            pl.descriptorSetNum = 1u;
            pl.shaderStages = nri::StageBits::COMPUTE_SHADER;
            m_RootSignatureDwords = std::max(m_RootSignatureDwords, CountLayoutDwords(pl));
            if (CountLayoutDwords(pl) > 64u || !m_ClearQuadLayout.Init(pl)) { Shutdown(); return false; }
            RHIComputePipelineDesc pso{ &m_ClearQuadLayout, m_ClearQuadCS };
            m_ClearQuadPipeline = RHIPipelineCache::Get().GetOrCreateComputePipeline(pso);
            if (!m_ClearQuadPipeline) { Shutdown(); return false; }

            RHIDescriptorRingDesc ring{};
            ring.PoolDesc.MaxStorageTextures = 4u;
            ring.PoolDesc.MaxDescriptorSets = 4u;
            ring.MinSlots = 3u;
            ring.MaxSlots = 8u;
            ring.DebugName = "MatDbg_ClearQuadRing";
            if (!m_ClearQuadDescRing.Init(ring, [this](RHIDescriptorPool& pool, std::vector<nri::DescriptorSet*>& out) {
                    out.resize(2u, nullptr);
                    out[0] = pool.AllocateDescriptorSet(m_ClearQuadLayout, 0u);
                    out[1] = pool.AllocateDescriptorSet(m_ClearQuadLayout, 0u);
                    return out[0] != nullptr && out[1] != nullptr;
                })) { Shutdown(); return false; }
        }

        // 4. Resolve compute pipeline (b0 space0 + t0..t7 space1 + u0 space2 = 4 DWORDs)
        {
            nri::RootDescriptorDesc rootCB{ 0u, nri::DescriptorType::CONSTANT_BUFFER, nri::StageBits::COMPUTE_SHADER };
            nri::DescriptorRangeDesc srvRange{ 0u, 8u, nri::DescriptorType::TEXTURE, nri::StageBits::COMPUTE_SHADER, nri::DescriptorRangeBits::PARTIALLY_BOUND };
            nri::DescriptorRangeDesc uavRange{ 0u, 1u, nri::DescriptorType::STORAGE_TEXTURE, nri::StageBits::COMPUTE_SHADER, nri::DescriptorRangeBits::NONE };
            std::array<nri::DescriptorSetDesc, 2> sets{};
            sets[0] = { 1u, &srvRange, 1u, nri::DescriptorSetBits::NONE };
            sets[1] = { 2u, &uavRange, 1u, nri::DescriptorSetBits::NONE };
            nri::PipelineLayoutDesc pl{};
            pl.rootRegisterSpace = 0u;
            pl.rootDescriptors = &rootCB;
            pl.rootDescriptorNum = 1u;
            pl.descriptorSets = sets.data();
            pl.descriptorSetNum = static_cast<uint32_t>(sets.size());
            pl.shaderStages = nri::StageBits::COMPUTE_SHADER;
            m_RootSignatureDwords = std::max(m_RootSignatureDwords, CountLayoutDwords(pl));
            if (CountLayoutDwords(pl) > 64u || !m_ResolveLayout.Init(pl)) { Shutdown(); return false; }
            RHIComputePipelineDesc pso{ &m_ResolveLayout, m_ResolveCS };
            m_ResolvePipeline = RHIPipelineCache::Get().GetOrCreateComputePipeline(pso);
            if (!m_ResolvePipeline) { Shutdown(); return false; }

            RHIDescriptorRingDesc ring{};
            ring.PoolDesc.MaxTextures = 16u;
            ring.PoolDesc.MaxStorageTextures = 4u;
            ring.PoolDesc.MaxDescriptorSets = 4u;
            ring.MinSlots = 3u;
            ring.MaxSlots = 8u;
            ring.DebugName = "MatDbg_ResolveRing";
            if (!m_ResolveDescRing.Init(ring, [this](RHIDescriptorPool& pool, std::vector<nri::DescriptorSet*>& out) {
                    out.resize(2u, nullptr);
                    out[0] = pool.AllocateDescriptorSet(m_ResolveLayout, 0u);
                    out[1] = pool.AllocateDescriptorSet(m_ResolveLayout, 1u);
                    return out[0] != nullptr && out[1] != nullptr;
                })) { Shutdown(); return false; }
        }

        m_Initialized = true;
        return true;
    }

    void MaterialDebugViewPass::Shutdown() {
        m_Frame = {};
        m_Recorder.Reset();
        m_QuadDescRing.Shutdown();
        m_ClearQuadDescRing.Shutdown();
        m_ResolveDescRing.Shutdown();
        m_ObjectCBs.clear();
        m_ResolveCB.Shutdown();
        m_PreparedDraws.clear();
        DestroyWorkTargets();
        m_DebugOutTexture.Shutdown();
        m_ZeroTexU.Shutdown();
        m_GeomLayout.Shutdown();
        m_QuadOverdrawLayout.Shutdown();
        m_ClearQuadLayout.Shutdown();
        m_ResolveLayout.Shutdown();
        m_GeomPipeline = nullptr;
        m_QuadOverdrawPipeline = nullptr;
        m_ClearQuadPipeline = nullptr;
        m_ResolvePipeline = nullptr;
        m_ZeroTexUInitialized = false;
        m_RunZeroInitThisFrame = false;
        m_RootSignatureDwords = 0u;
        m_Initialized = false;
    }

    void MaterialDebugViewPass::SetFrameInputs(const MaterialDebugViewBinding& binding) {
        m_Frame = binding;
    }

    RenderPassResult MaterialDebugViewPass::Configure(const RenderPassContext& context) {
        if (!IsInitialized() || !m_Frame.Enabled || m_Frame.Mode == MaterialDebugViewMode::Lit) {
            return { RenderPassStatus::Disabled, "MaterialDebugView: inactive" };
        }
        if (!context.Capabilities.Compute || !context.Capabilities.StorageTextures ||
            m_Frame.Width == 0u || m_Frame.Height == 0u ||
            !m_DebugOutTexture.IsValid() || m_Frame.DebugOutRes == UINT32_MAX || !m_Frame.World) {
            return RenderPassResult::Failed("MaterialDebugView: missing required resources");
        }
        if (!EnsureWorkTargets(m_Frame.Width, m_Frame.Height)) {
            return RenderPassResult::Failed("MaterialDebugView: failed to allocate work targets");
        }
        return {};
    }

    void MaterialDebugViewPass::Declare(RenderGraph& graph) {
        const RenderGraph::Resource resGBuf0 = graph.Import("MatDbg_GBuf0", m_GBuffer0.GetNative(), false);
        const RenderGraph::Resource resGBuf1 = graph.Import("MatDbg_GBuf1", m_GBuffer1.GetNative(), false);
        const RenderGraph::Resource resGBuf2 = graph.Import("MatDbg_GBuf2", m_GBuffer2.GetNative(), false);
        const RenderGraph::Resource resMeta  = graph.Import("MatDbg_Meta", m_MaterialMeta.GetNative(), false);
        const RenderGraph::Resource resDepth = graph.Import("MatDbg_Depth", m_WorkDepth.GetNative(), false);

        m_RunZeroInitThisFrame = !m_ZeroTexUInitialized;
        const RenderGraph::Resource resZeroU = graph.Import("MatDbg_ZeroU", m_ZeroTexU.GetNative(), m_ZeroTexUInitialized);
        if (m_RunZeroInitThisFrame) {
            graph.AddPass("MaterialDebugView_InitZeroU", {
                { resZeroU, RHIResourceLayout::ShaderResourceStorage, RenderGraph::Access::Write }
            });
        }

        graph.AddPass("MaterialDebugView_GBuffer", {
            { resGBuf0, RHIResourceLayout::ColorAttachment, RenderGraph::Access::Write, RenderGraph::Load::Clear, RenderGraph::Store::Preserve },
            { resGBuf1, RHIResourceLayout::ColorAttachment, RenderGraph::Access::Write, RenderGraph::Load::Clear, RenderGraph::Store::Preserve },
            { resGBuf2, RHIResourceLayout::ColorAttachment, RenderGraph::Access::Write, RenderGraph::Load::Clear, RenderGraph::Store::Preserve },
            { resMeta,  RHIResourceLayout::ColorAttachment, RenderGraph::Access::Write, RenderGraph::Load::Clear, RenderGraph::Store::Preserve },
            { resDepth, RHIResourceLayout::DepthStencilWrite, RenderGraph::Access::Write, RenderGraph::Load::Clear, RenderGraph::Store::Preserve }
        });

        RenderGraph::Resource resQuad = UINT32_MAX;
        if (m_Frame.Mode == MaterialDebugViewMode::QuadOverdraw) {
            resQuad = graph.Import("MatDbg_QuadOverdraw", m_QuadOverdraw.GetNative(), false);
            graph.AddPass("MaterialDebugView_QuadClear", {
                { resQuad, RHIResourceLayout::ShaderResourceStorage, RenderGraph::Access::Write }
            });
            graph.AddPass("MaterialDebugView_QuadDraw", {
                { resQuad, RHIResourceLayout::ShaderResourceStorage, RenderGraph::Access::ReadWrite }
            });
        }

        std::vector<RenderGraph::Use> uses;
        if (m_Frame.HDRSceneRes != UINT32_MAX) uses.push_back({ m_Frame.HDRSceneRes, RHIResourceLayout::ShaderResource });
        if (m_Frame.CustomDepthRes != UINT32_MAX) uses.push_back({ m_Frame.CustomDepthRes, RHIResourceLayout::ShaderResource });
        if (m_Frame.CustomStencilRes != UINT32_MAX) uses.push_back({ m_Frame.CustomStencilRes, RHIResourceLayout::ShaderResource });
        uses.push_back({ resGBuf0, RHIResourceLayout::ShaderResource });
        uses.push_back({ resGBuf1, RHIResourceLayout::ShaderResource });
        uses.push_back({ resGBuf2, RHIResourceLayout::ShaderResource });
        uses.push_back({ resMeta, RHIResourceLayout::ShaderResource });
        uses.push_back({ (resQuad != UINT32_MAX) ? resQuad : resZeroU, RHIResourceLayout::ShaderResource });
        if (resQuad != UINT32_MAX &&
            (m_Frame.CustomDepthRes == UINT32_MAX || m_Frame.CustomStencilRes == UINT32_MAX)) {
            uses.push_back({ resZeroU, RHIResourceLayout::ShaderResource });
        }
        uses.push_back({ m_Frame.DebugOutRes, RHIResourceLayout::ShaderResourceStorage, RenderGraph::Access::Write });
        graph.AddPass(GetName(), std::move(uses));
    }

    RenderPassResult MaterialDebugViewPass::Prepare(const RenderPassContext& context) {
        m_Recorder.Reset();
        m_Recorder.SetContext(&context);
        if (!context.Graph) return RenderPassResult::Failed("MaterialDebugView: missing render graph");
        if (!EnsureWorkTargets(m_Frame.Width, m_Frame.Height)) {
            return RenderPassResult::Failed("MaterialDebugView: failed to allocate work targets");
        }
        m_PreparedDraws.clear();
        m_LatestTelemetry = {};
        m_LatestTelemetry.ActiveMode = m_Frame.Mode;
        const auto backend = RHIDevice::Get().GetBackend();
        m_LatestTelemetry.BackendName = (backend == RHIType::Vulkan) ? "Vulkan" : "Direct3D 12";
        m_LatestTelemetry.ComplexitySourceLabel = (backend == RHIType::Vulkan)
            ? "SPIR-V IR ops reflection" : "DXIL reflection";
        m_LatestTelemetry.QuadOverdrawForwardActive = (m_Frame.Mode == MaterialDebugViewMode::QuadOverdraw);
        m_LatestTelemetry.RootSignatureDwords = m_RootSignatureDwords;

        const auto& meshes = m_Frame.World->Meshes;
        const auto& meshTable = m_Frame.World->MeshTable;
        const auto& matTable = m_Frame.World->MaterialTable;
        if (!EnsureObjectCBs(std::max<size_t>(meshes.size(), 1u))) {
            return RenderPassResult::Failed("MaterialDebugView: failed to allocate object CBs");
        }

        const MaterialShaderComplexityStats defStats = ExtractMaterialShaderComplexity(m_GeomPS);
        static const RenderMaterialData kDefaultMat{};
        for (size_t i = 0; i < meshes.size(); ++i) {
            const RenderMeshInstance& inst = meshes[i];
            if (inst.MeshIndex >= meshTable.size()) continue;
            const auto& meshPtr = meshTable[inst.MeshIndex].NativeMesh;
            if (!meshPtr || !meshPtr->IsValid()) continue;
            const RenderMaterialData& mat = (inst.MaterialIndex < matTable.size())
                ? matTable[inst.MaterialIndex] : kDefaultMat;
            ForwardDebugObjectCB cb{};
            cb.World = inst.WorldTransform;
            cb.ViewProj = m_Frame.ViewProjectionZO;
            cb.BaseColor = mat.AlbedoColor;
            cb.Emissive = glm::vec4(glm::vec3(mat.Emission), 0.0f);
            cb.Params = glm::vec4(
                mat.Roughness,
                mat.Metallic,
                mat.AO,
                static_cast<float>(MapShadingModelToGBufferID(mat)));
            cb.Meta.x = HashMaterialID(inst, mat);
            cb.Meta.z = 0u;

            MaterialShaderComplexityStats cStats = defStats;
            if (mat.UseMaterialGraph) {
                if (!m_Frame.ProgramCache ||
                    !m_Frame.ProgramCache->PeekMaterialGraphComplexity(mat.MaterialPath, backend, cStats)) {
                    cStats = {};
                    cStats.Available = false;
                    cStats.SourceLabel = "unavailable";
                }
            }
            if (cStats.Available) {
                cb.Meta.y = cStats.InstructionCount;
                ++m_LatestTelemetry.ComplexityAvailableShaders;
                m_LatestTelemetry.MaxInstructionCount = std::max(m_LatestTelemetry.MaxInstructionCount, cStats.InstructionCount);
            } else {
                cb.Meta.y = kMaterialComplexityUnavailableSentinel;
                ++m_LatestTelemetry.ComplexityUnavailableShaders;
                m_LatestTelemetry.UnavailableComplexityObserved = true;
            }
            if (!m_ObjectCBs[i].UpdateData(&cb, sizeof(cb))) {
                return RenderPassResult::Failed("MaterialDebugView: object CB update failed");
            }
            auto meshView = meshPtr->CaptureView();
            if (!meshView || !meshView->IsValid()) continue;
            m_PreparedDraws.push_back({ std::move(meshView), static_cast<uint32_t>(i) });
        }
        m_LatestTelemetry.DebuggedDrawCount = static_cast<uint32_t>(m_PreparedDraws.size());
        auto declareDraws = [&](std::string_view passName) -> bool {
            for (const auto& d : m_PreparedDraws) {
                if (!context.Graph->DeclareBuffer(passName, m_ObjectCBs[d.ObjectCBIndex].AcquireLease(), RHIAccess::ConstantBuffer) ||
                    !context.Graph->DeclareBuffer(passName, d.MeshView->AcquireVertexLease(), RHIAccess::VertexBuffer) ||
                    !context.Graph->DeclareBuffer(passName, d.MeshView->AcquireIndexLease(), RHIAccess::IndexBuffer)) {
                    return false;
                }
            }
            return true;
        };
        if (!declareDraws("MaterialDebugView_GBuffer") ||
            (m_Frame.Mode == MaterialDebugViewMode::QuadOverdraw && !declareDraws("MaterialDebugView_QuadDraw"))) {
            return RenderPassResult::Failed("MaterialDebugView: draw buffer declare failed");
        }
        if (!context.Graph->DeclareBuffer(GetName(), m_ResolveCB.AcquireLease(), RHIAccess::ConstantBuffer) ||
            !context.Graph->DeclareRead(GetName(), m_ResolveCB.GetCBV())) {
            return RenderPassResult::Failed("MaterialDebugView: resolve CB declare failed");
        }
        auto declareTexRead = [&](RHITexture* tex) -> bool {
            return !tex || !tex->IsValid() || !tex->GetSRV() || context.Graph->DeclareRead(GetName(), tex->GetSRV());
        };
        if (!declareTexRead(m_Frame.HDRSceneTex) ||
            !declareTexRead(m_Frame.CustomDepthTex) ||
            !declareTexRead(m_Frame.CustomStencilTex) ||
            !declareTexRead(RHIMaterial::GetDefaultTransparentBlackTexture().get())) {
            return RenderPassResult::Failed("MaterialDebugView: texture declare failed");
        }
        return {};
    }

    RenderPassResult MaterialDebugViewPass::Record(const RenderPassContext& context) {
        RHITexture* fallbackBlack = RHIMaterial::GetDefaultTransparentBlackTexture().get();
        if (!fallbackBlack || !fallbackBlack->GetSRV()) {
            return RenderPassResult::Failed("MaterialDebugView: missing default fallback texture");
        }
        const bool isQuad = (m_Frame.Mode == MaterialDebugViewMode::QuadOverdraw);
        const bool needsClearRing = m_RunZeroInitThisFrame || isQuad;
        if (!m_ResolveDescRing.EnsureIdleSlot(false) ||
            (needsClearRing && !m_ClearQuadDescRing.EnsureIdleSlot(false)) ||
            (isQuad && !m_QuadDescRing.EnsureIdleSlot(false))) {
            return RenderPassResult::Failed("MaterialDebugView: descriptor ring busy");
        }
        m_Recorder.SetContext(&context);

        // 0. One-time clear of 1x1 zero uint texture
        if (m_RunZeroInitThisFrame) {
            if (!m_Recorder.BeginPass("MaterialDebugView_InitZeroU")) {
                return RenderPassResult::Failed("MaterialDebugView: InitZeroU BeginPass failed");
            }
            auto& cmd = m_Recorder.Commands();
            auto* cPool = m_ClearQuadDescRing.GetActivePool();
            auto* cSet = m_ClearQuadDescRing.GetActiveSet(1);
            if (!cPool || !cSet || !cPool->UpdateStorageTexture(cSet, 0u, 0u, m_ZeroTexU.GetUAV())) {
                return RenderPassResult::Failed("MaterialDebugView: InitZeroU descriptor update failed");
            }
            cmd.SetPipelineLayout(nri::BindPoint::COMPUTE, m_ClearQuadLayout);
            cmd.SetPipeline(m_ClearQuadPipeline);
            cPool->Bind(cmd.GetNative());
            cmd.SetDescriptorSet(nri::BindPoint::COMPUTE, 0u, cSet);
            cmd.Dispatch(1u, 1u, 1u);
            m_ZeroTexUInitialized = true;
        }

        // 1. Render debug GBuffer
        if (!m_Recorder.BeginPass("MaterialDebugView_GBuffer")) {
            return RenderPassResult::Failed("MaterialDebugView: GBuffer BeginPass failed");
        }
        {
            auto& cmd = m_Recorder.Commands();
            std::array<nri::AttachmentDesc, 4> colors{};
            colors[0].descriptor = m_GBuffer0.GetRTV();
            colors[0].loadOp = nri::LoadOp::CLEAR;
            colors[0].storeOp = nri::StoreOp::STORE;
            colors[1].descriptor = m_GBuffer1.GetRTV();
            colors[1].loadOp = nri::LoadOp::CLEAR;
            colors[1].storeOp = nri::StoreOp::STORE;
            colors[2].descriptor = m_GBuffer2.GetRTV();
            colors[2].loadOp = nri::LoadOp::CLEAR;
            colors[2].storeOp = nri::StoreOp::STORE;
            colors[3].descriptor = m_MaterialMeta.GetRTV();
            colors[3].loadOp = nri::LoadOp::CLEAR;
            colors[3].storeOp = nri::StoreOp::STORE;

            nri::AttachmentDesc depth{};
            depth.descriptor = m_WorkDepth.GetDSV();
            depth.loadOp = nri::LoadOp::CLEAR;
            depth.storeOp = nri::StoreOp::STORE;
            depth.clearValue.depthStencil = { 0.0f, 0u };

            nri::RenderingDesc rd{};
            rd.colors = colors.data();
            rd.colorNum = static_cast<uint32_t>(colors.size());
            rd.depth = depth;
            m_Recorder.BeginRendering(rd);
            cmd.SetViewport({ 0.0f, 0.0f, static_cast<float>(m_Frame.Width), static_cast<float>(m_Frame.Height), 0.0f, 1.0f });
            cmd.SetScissor({ 0, 0, static_cast<nri::Dim_t>(m_Frame.Width), static_cast<nri::Dim_t>(m_Frame.Height) });
            cmd.SetPipelineLayout(nri::BindPoint::GRAPHICS, m_GeomLayout);
            cmd.SetPipeline(m_GeomPipeline);
            for (const auto& d : m_PreparedDraws) {
                cmd.SetRootDescriptor(0u, m_ObjectCBs[d.ObjectCBIndex].GetCBV(), 0u, nri::BindPoint::GRAPHICS);
                d.MeshView->Bind(cmd);
                d.MeshView->Draw(cmd, 1u);
            }
            m_Recorder.EndRendering();
        }

        // 2. Forward Quad Overdraw pass (clear via compute + atomic draw)
        if (isQuad) {
            if (!m_Recorder.BeginPass("MaterialDebugView_QuadClear")) {
                return RenderPassResult::Failed("MaterialDebugView: QuadClear BeginPass failed");
            }
            {
                auto& cmd = m_Recorder.Commands();
                auto* cPool = m_ClearQuadDescRing.GetActivePool();
                auto* cSet = m_ClearQuadDescRing.GetActiveSet(0);
                if (cPool && cSet && cPool->UpdateStorageTexture(cSet, 0u, 0u, m_QuadOverdraw.GetUAV())) {
                    cmd.SetPipelineLayout(nri::BindPoint::COMPUTE, m_ClearQuadLayout);
                    cmd.SetPipeline(m_ClearQuadPipeline);
                    cPool->Bind(cmd.GetNative());
                    cmd.SetDescriptorSet(nri::BindPoint::COMPUTE, 0u, cSet);
                    cmd.Dispatch((m_QuadOverdraw.GetWidth() + 7u) / 8u, (m_QuadOverdraw.GetHeight() + 7u) / 8u, 1u);
                }
            }

            if (!m_Recorder.BeginPass("MaterialDebugView_QuadDraw")) {
                return RenderPassResult::Failed("MaterialDebugView: QuadDraw BeginPass failed");
            }
            {
                auto& cmd = m_Recorder.Commands();
                auto* qPool = m_QuadDescRing.GetActivePool();
                auto* qSet = m_QuadDescRing.GetActiveSet(0);
                if (qPool && qSet && qPool->UpdateStorageTexture(qSet, 0u, 0u, m_QuadOverdraw.GetUAV())) {
                    nri::RenderingDesc rd{};
                    m_Recorder.BeginRendering(rd);
                    cmd.SetViewport({ 0.0f, 0.0f, static_cast<float>(m_Frame.Width), static_cast<float>(m_Frame.Height), 0.0f, 1.0f });
                    cmd.SetScissor({ 0, 0, static_cast<nri::Dim_t>(m_Frame.Width), static_cast<nri::Dim_t>(m_Frame.Height) });
                    cmd.SetPipelineLayout(nri::BindPoint::GRAPHICS, m_QuadOverdrawLayout);
                    cmd.SetPipeline(m_QuadOverdrawPipeline);
                    qPool->Bind(cmd.GetNative());
                    cmd.SetDescriptorSet(nri::BindPoint::GRAPHICS, 0u, qSet);
                    for (const auto& d : m_PreparedDraws) {
                        cmd.SetRootDescriptor(0u, m_ObjectCBs[d.ObjectCBIndex].GetCBV(), 0u, nri::BindPoint::GRAPHICS);
                        d.MeshView->Bind(cmd);
                        d.MeshView->Draw(cmd, 1u);
                    }
                    m_Recorder.EndRendering();
                }
            }
        }

        // 3. Resolve compute pass
        if (!m_Recorder.BeginPass(GetName())) {
            return RenderPassResult::Failed("MaterialDebugView: BeginPass failed");
        }
        auto& cmd = m_Recorder.Commands();

        auto* rPool = m_ResolveDescRing.GetActivePool();
        auto* srvSet = m_ResolveDescRing.GetActiveSet(0);
        auto* uavSet = m_ResolveDescRing.GetActiveSet(1);
        if (!rPool || !srvSet || !uavSet) {
            return RenderPassResult::Failed("MaterialDebugView: missing resolve descriptor sets");
        }
        const bool hasCustom = (m_Frame.CustomDepthTex && m_Frame.CustomDepthTex->IsValid() &&
                                m_Frame.CustomStencilTex && m_Frame.CustomStencilTex->IsValid());
        const bool hasHDR = (m_Frame.HDRSceneTex && m_Frame.HDRSceneTex->IsValid());
        const bool hasQuad = (m_Frame.Mode == MaterialDebugViewMode::QuadOverdraw && m_QuadOverdraw.IsValid());

        const std::array<nri::Descriptor*, 8> srvs = {
            hasHDR ? m_Frame.HDRSceneTex->GetSRV() : fallbackBlack->GetSRV(),
            m_GBuffer0.GetSRV(),
            m_GBuffer1.GetSRV(),
            m_GBuffer2.GetSRV(),
            m_MaterialMeta.GetSRV(),
            hasQuad ? m_QuadOverdraw.GetSRV() : m_ZeroTexU.GetSRV(),
            hasCustom ? m_Frame.CustomDepthTex->GetSRV() : fallbackBlack->GetSRV(),
            hasCustom ? m_Frame.CustomStencilTex->GetSRV() : m_ZeroTexU.GetSRV()
        };
        if (!rPool->UpdateTextureRange(srvSet, 0u, 0u, srvs) ||
            !rPool->UpdateStorageTexture(uavSet, 0u, 0u, m_DebugOutTexture.GetUAV())) {
            return RenderPassResult::Failed("MaterialDebugView: resolve descriptor update failed");
        }

        MaterialDebugResolveCB rcb{};
        rcb.Params0 = {
            static_cast<uint32_t>(m_Frame.Mode),
            m_Frame.Width,
            m_Frame.Height,
            1u | (hasCustom ? 2u : 0u) | (hasQuad ? 4u : 0u) | (hasHDR ? 8u : 0u)
        };
        rcb.SunDirAndMax = glm::vec4(m_Frame.SunDirection,
                                     static_cast<float>(std::max(m_LatestTelemetry.MaxInstructionCount, 256u)));
        rcb.NearFarMisc = glm::vec4(0.1f, 1000.0f, 0.0f, 0.0f);
        if (!m_ResolveCB.UpdateData(&rcb, sizeof(rcb))) {
            return RenderPassResult::Failed("MaterialDebugView: resolve CB update failed");
        }

        cmd.SetPipelineLayout(nri::BindPoint::COMPUTE, m_ResolveLayout);
        cmd.SetPipeline(m_ResolvePipeline);
        cmd.SetRootDescriptor(0u, m_ResolveCB.GetCBV(), 0u, nri::BindPoint::COMPUTE);
        rPool->Bind(cmd.GetNative());
        cmd.SetDescriptorSet(nri::BindPoint::COMPUTE, 0u, srvSet);
        cmd.SetDescriptorSet(nri::BindPoint::COMPUTE, 1u, uavSet);
        cmd.Dispatch((m_Frame.Width + 7u) / 8u, (m_Frame.Height + 7u) / 8u, 1u);
        if (m_Frame.DispatchCount) ++(*m_Frame.DispatchCount);
        return {};
    }

    void MaterialDebugViewPass::Finalize(const RenderPassContext&, const RenderPassResult&) {
        m_Recorder.Reset();
        m_Frame = {};
    }

    void MaterialDebugViewPass::StampCompletion(RHICompletionToken token) {
        m_QuadDescRing.StampAllActiveInUse(token);
        m_ClearQuadDescRing.StampAllActiveInUse(token);
        m_ResolveDescRing.StampAllActiveInUse(token);
    }

} // namespace Kite::Passes
