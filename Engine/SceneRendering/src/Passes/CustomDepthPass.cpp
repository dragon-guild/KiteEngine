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

#include "CustomDepthPass.hpp"

#include <Kite/Log.hpp>
#include <Kite/Profiler.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHISkinnedMesh.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>

namespace Kite::Passes {
    using namespace Kite::RHI;

    namespace {
        struct alignas(16) PushConstantsGPU {
            glm::uvec4 DrawMeta{ 0u };
        };
        static_assert(sizeof(PushConstantsGPU) == 16u, "CustomDepth push constants must stay 16 bytes (M54)");

        uint32_t NextPow2(uint32_t v, uint32_t minVal) {
            uint32_t r = minVal;
            while (r < v) {
                r <<= 1u;
            }
            return r;
        }

        void PackMat4To3x4Rows(const glm::mat4& m, std::vector<glm::vec4>& outRows) {
            outRows.emplace_back(m[0][0], m[1][0], m[2][0], m[3][0]);
            outRows.emplace_back(m[0][1], m[1][1], m[2][1], m[3][1]);
            outRows.emplace_back(m[0][2], m[1][2], m[2][2], m[3][2]);
        }
    } // namespace

    bool CustomDepthPass::CompileShaders() {
        std::filesystem::path shaderPath;
        std::string source;
        if (!LoadSceneShaderSource("CustomDepthPass.hlsl", shaderPath, source, "CustomDepthPass")) {
            return false;
        }
        std::vector<SceneShaderBatchItem> batch;
        batch.reserve(3u);
        auto addItem = [&](const char* entry, RHIShaderStage stage, RHIShaderBytecode& out, const char* label) {
            SceneShaderBatchItem item;
            item.Source = &source;
            item.SourcePath = shaderPath;
            item.EntryPoint = entry;
            item.Stage = stage;
            item.TargetBytecode = &out;
            item.DiagnosticLabel = label;
            batch.push_back(std::move(item));
        };
        addItem("VSMain", RHIShaderStage::Vertex, m_VertexShaderStatic, "CustomDepthPass VSMain");
        addItem("VSMainSkinned", RHIShaderStage::Vertex, m_VertexShaderSkinned, "CustomDepthPass VSMainSkinned");
        addItem("PSMain", RHIShaderStage::Fragment, m_PixelShader, "CustomDepthPass PSMain");
        return CompileSceneShaderBatch(*m_Device, batch);
    }

    bool CustomDepthPass::CreatePipelineLayout() {
        nri::RootConstantDesc rc{};
        rc.registerIndex = 0u;
        rc.size = sizeof(PushConstantsGPU);
        rc.shaderStages = nri::StageBits::VERTEX_SHADER;

        nri::DescriptorRangeDesc ranges[3]{};
        ranges[0] = { 0u, 1u, nri::DescriptorType::CONSTANT_BUFFER, nri::StageBits::VERTEX_SHADER, nri::DescriptorRangeBits::NONE };
        ranges[1] = { 1u, 1u, nri::DescriptorType::STRUCTURED_BUFFER, nri::StageBits::VERTEX_SHADER, nri::DescriptorRangeBits::NONE };
        ranges[2] = { 2u, 1u, nri::DescriptorType::STRUCTURED_BUFFER, nri::StageBits::VERTEX_SHADER, nri::DescriptorRangeBits::NONE };

        nri::DescriptorSetDesc space1Set{};
        space1Set.registerSpace = 1u;
        space1Set.ranges = ranges;
        space1Set.rangeNum = 3u;

        nri::PipelineLayoutDesc pl{};
        pl.rootRegisterSpace = 0u;
        pl.rootConstants = &rc;
        pl.rootConstantNum = 1u;
        pl.descriptorSets = &space1Set;
        pl.descriptorSetNum = 1u;
        pl.shaderStages = nri::StageBits::GRAPHICS_SHADERS;
        return m_PipelineLayout.Init(pl);
    }

    bool CustomDepthPass::EnsureSlotBuffers(FrameSlot& slot, uint32_t neededDraws, uint32_t neededBoneRows) {
        if (!slot.PassConstantsBuffer.IsValid()) {
            if (!slot.PassConstantsBuffer.Init(
                    RHIBufferDesc::Constant(sizeof(PassConstantsGPU), RHIMemoryLocation::HostUpload, "CustomDepthPassCB"))) {
                return false;
            }
        }
        const uint32_t targetDraws = NextPow2((std::max)(neededDraws, 1u), 64u);
        if (!slot.DrawRecordsBuffer.IsValid() || slot.DrawRecordCapacity < targetDraws) {
            if (!slot.DrawRecordsBuffer.Init(RHIBufferDesc::Structured(
                    targetDraws, sizeof(DrawRecordGPU), false, RHIMemoryLocation::HostUpload, "CustomDepthDrawRecords"))) {
                return false;
            }
            slot.DrawRecordCapacity = targetDraws;
        }
        const uint32_t targetBoneRows = NextPow2((std::max)(neededBoneRows, 3u), 64u);
        if (!slot.SkinBonesBuffer.IsValid() || slot.SkinBoneRowCapacity < targetBoneRows) {
            if (!slot.SkinBonesBuffer.Init(RHIBufferDesc::Structured(
                    targetBoneRows, sizeof(glm::vec4), false, RHIMemoryLocation::HostUpload, "CustomDepthSkinBones"))) {
                return false;
            }
            slot.SkinBoneRowCapacity = targetBoneRows;
        }
        return true;
    }

    bool CustomDepthPass::Init(RHIDevice& device) {
        if (m_Initialized) return true;
        m_Device = &device;
        if (!CompileShaders() || !CreatePipelineLayout()) {
            Shutdown();
            return false;
        }
        for (size_t i = 0u; i < m_Slots.size(); ++i) {
            auto& slot = m_Slots[i];
            RHIDescriptorPoolDesc poolDesc{};
            poolDesc.MaxDescriptorSets = 4u;
            poolDesc.MaxConstantBuffers = 4u;
            poolDesc.MaxStructuredBuffers = 8u;
            poolDesc.DebugName = "CustomDepthPool_" + std::to_string(i);
            if (!slot.DescriptorPool.Init(poolDesc)) {
                Shutdown();
                return false;
            }
            slot.Space1Set = slot.DescriptorPool.AllocateDescriptorSet(m_PipelineLayout, 0u);
            if (!slot.Space1Set) {
                Shutdown();
                return false;
            }
        }
        m_ShadersReady = true;
        m_Initialized = true;
        return true;
    }

    void CustomDepthPass::Shutdown() {
        m_Initialized = false;
        m_ShadersReady = false;
        m_Frame.reset();
        m_PreparedRecords.clear();
        m_PreparedBoneRows.clear();
        m_PreparedDraws.clear();
        m_PipelineCache.clear();
        m_FallbackDepth.reset();
        m_FallbackStencil.reset();
        for (auto& slot : m_Slots) {
            slot.Space1Set = nullptr;
            slot.PassConstantsBuffer.Shutdown();
            slot.DrawRecordsBuffer.Shutdown();
            slot.SkinBonesBuffer.Shutdown();
            slot.DrawRecordCapacity = 0u;
            slot.SkinBoneRowCapacity = 0u;
            slot.DescriptorPool.Shutdown();
        }
        m_PipelineLayout.Shutdown();
        m_VertexShaderStatic = {};
        m_VertexShaderSkinned = {};
        m_PixelShader = {};
        m_Device = nullptr;
        m_LastStats = {};
    }

    RHITexture* CustomDepthPass::EnsureFallbackDepthTarget(uint32_t width, uint32_t height) {
        if (!m_Device || width == 0u || height == 0u) return nullptr;
        if (m_FallbackDepth && m_FallbackDepth->IsValid() &&
            m_FallbackDepth->GetWidth() == width && m_FallbackDepth->GetHeight() == height) {
            return m_FallbackDepth.get();
        }
        auto desc = RHITextureDesc::DepthStencil2D(width, height, RHITextureFormat::D32_FLOAT, "CustomDepthFallback");
        desc.Usage = desc.Usage | RHITextureUsage::CopySource;
        auto tex = std::make_unique<RHITexture>();
        if (!tex->Init(desc)) {
            return nullptr;
        }
        m_FallbackDepth = std::move(tex);
        return m_FallbackDepth.get();
    }

    RHITexture* CustomDepthPass::EnsureFallbackStencilTarget(uint32_t width, uint32_t height) {
        if (!m_Device || width == 0u || height == 0u) return nullptr;
        if (m_FallbackStencil && m_FallbackStencil->IsValid() &&
            m_FallbackStencil->GetWidth() == width && m_FallbackStencil->GetHeight() == height) {
            return m_FallbackStencil.get();
        }
        auto desc = RHITextureDesc::RenderTarget2D(width, height, RHITextureFormat::R8_UINT, "CustomStencilFallback");
        desc.Usage = desc.Usage | RHITextureUsage::ShaderResource | RHITextureUsage::CopySource;
        auto tex = std::make_unique<RHITexture>();
        if (!tex->Init(desc)) {
            return nullptr;
        }
        m_FallbackStencil = std::move(tex);
        return m_FallbackStencil.get();
    }

    nri::Pipeline* CustomDepthPass::GetOrCreatePipeline(CullMode cullMode, bool reverseWinding, bool skinned) {
        if (!m_PipelineLayout.IsValid() || !m_PixelShader.IsValid()) return nullptr;
        const RHIShaderBytecode& vs = skinned ? m_VertexShaderSkinned : m_VertexShaderStatic;
        if (!vs.IsValid()) return nullptr;

        const uint64_t epoch = m_Device ? m_Device->GetEpoch() : 0ull;
        if (epoch != m_PipelineCacheEpoch) {
            m_PipelineCache.clear();
            m_PipelineCacheEpoch = epoch;
        }
        const uint64_t key =
            (static_cast<uint64_t>(cullMode) & 0x7ull) |
            (reverseWinding ? (1ull << 3u) : 0ull) |
            (skinned ? (1ull << 4u) : 0ull);
        if (const auto it = m_PipelineCache.find(key); it != m_PipelineCache.end()) {
            if (nri::Pipeline* cached = it->second.Get()) {
                return cached;
            }
        }

        RHIGraphicsPipelineDesc desc{};
        desc.Layout = &m_PipelineLayout;
        desc.Shaders = { vs, m_PixelShader };
        desc.Rasterizer.FillMode = nri::FillMode::SOLID;
        desc.Rasterizer.CullMode =
            (cullMode == CullMode::None) ? nri::CullMode::NONE
            : ((cullMode == CullMode::Front) ? nri::CullMode::FRONT : nri::CullMode::BACK);
        desc.Rasterizer.FrontCounterClockwise = !reverseWinding;
        desc.DepthStencil.DepthTestEnable = true;
        desc.DepthStencil.DepthWriteEnable = true;
        desc.DepthStencil.DepthCompareOp = nri::CompareOp::GREATER;
        desc.DepthStencil.StencilEnable = false;
        desc.DepthStencil.DepthStencilFormat = nri::Format::D32_SFLOAT;
        desc.SampleCount = 1u;
        desc.ColorAttachments = { RHIBlendAttachmentDesc::Opaque() };
        desc.ColorAttachmentFormats = { nri::Format::R8_UINT };
        desc.VertexInput = skinned
            ? VertexLayoutContract::GetCanonicalSkinnedVertexInputDesc()
            : VertexLayoutContract::GetCanonicalVertexInputDesc();

        nri::Pipeline* created = RHIPipelineCache::Get().GetOrCreateGraphicsPipeline(desc);
        if (created) {
            m_PipelineCache[key] = created;
        }
        return created;
    }

    RenderPassResult CustomDepthPass::Configure(const RenderPassContext& context) {
        m_Diagnostic.clear();
        if (!m_Frame || !m_Frame->Resources.UseCustomDepth || !m_Frame->World) {
            m_LastStats = {};
            return RenderPassResult{ RenderPassStatus::Disabled, "untagged_scene" };
        }
        if (!IsInitialized()) {
            m_Diagnostic = "CustomDepthPass not initialized";
            return RenderPassResult::Failed(m_Diagnostic);
        }
        (void)context;
        return RenderPassResult{};
    }

    void CustomDepthPass::Declare(RenderGraph& graph) {
        if (!m_Frame || !m_Frame->Resources.UseCustomDepth) return;
        const auto& r = m_Frame->Resources;
        if (r.CustomDepth == UINT32_MAX || r.CustomStencil == UINT32_MAX) return;
        graph.AddPass("CustomDepthPass", {
            { r.CustomDepth, RHI::RHIResourceLayout::DepthStencilWrite, RenderGraph::Access::Write, RenderGraph::Load::Clear },
            { r.CustomStencil, RHI::RHIResourceLayout::ColorAttachment, RenderGraph::Access::Write, RenderGraph::Load::Clear }
        });
    }

    RenderPassResult CustomDepthPass::Prepare(const RenderPassContext& context) {
        KITE_PROFILE_SCOPE_CAT("CustomDepthPass::Prepare", "Render");
        if (!m_Frame || !m_Frame->Resources.UseCustomDepth || !m_Frame->World) {
            return RenderPassResult{ RenderPassStatus::Disabled, "untagged_scene" };
        }
        const auto& b = *m_Frame;
        if (!b.CustomDepthTexture || !b.CustomDepthTexture->IsValid() || !b.CustomDepthTexture->GetDSV() ||
            !b.CustomStencilTexture || !b.CustomStencilTexture->IsValid() || !b.CustomStencilTexture->GetRTV()) {
            return RenderPassResult::Failed("CustomDepthPass: invalid CustomDepth or CustomStencil target");
        }

        m_PreparedRecords.clear();
        m_PreparedBoneRows.clear();
        m_PreparedDraws.clear();

        // Reserve 3 identity rows at offset 0 so static draws reference valid buffer memory cleanly.
        m_PreparedBoneRows.emplace_back(1.0f, 0.0f, 0.0f, 0.0f);
        m_PreparedBoneRows.emplace_back(0.0f, 1.0f, 0.0f, 0.0f);
        m_PreparedBoneRows.emplace_back(0.0f, 0.0f, 1.0f, 0.0f);

        const auto& world = *b.World;
        uint32_t naniteCount = 0u;
        uint32_t skinnedCount = 0u;
        uint32_t staticCount = 0u;

        const auto resolveCull = [&](uint32_t matIdx) -> CullMode {
            if (matIdx != kInvalidRenderTableIndex && matIdx < world.MaterialTable.size() &&
                world.MaterialTable[matIdx].RHIMaterialAsset) {
                return world.MaterialTable[matIdx].RHIMaterialAsset->GetDesc().CullMode;
            }
            return CullMode::Back;
        };

        for (const auto& inst : world.Meshes) {
            if (!inst.RenderCustomDepth) continue;
            if (inst.MeshIndex == kInvalidRenderTableIndex || inst.MeshIndex >= world.MeshTable.size()) continue;
            const auto& meshRec = world.MeshTable[inst.MeshIndex];
            auto meshView = meshRec.NativeView ? meshRec.NativeView
                : (meshRec.NativeMesh ? meshRec.NativeMesh->CaptureView() : nullptr);
            if (!meshView || !meshView->IsValid()) continue;

            const bool isNanite = (meshRec.InMemoryVPAG != nullptr) || !meshRec.StreamingKitebinPath.empty() ||
                                  (meshRec.OptionalMeshlets != nullptr);
            const uint32_t lodIdx = 0u;
            const uint32_t lodIndexCount = meshView->GetLODIndexCount(lodIdx);
            if (lodIndexCount == 0u) continue;

            nri::Pipeline* pipe = GetOrCreatePipeline(resolveCull(inst.MaterialIndex), b.ReverseWinding, false);
            if (!pipe) {
                return RenderPassResult::Failed("CustomDepthPass: failed creating static graphics pipeline");
            }

            const uint32_t recIdx = static_cast<uint32_t>(m_PreparedRecords.size());
            DrawRecordGPU rec{};
            rec.WorldMatrix = inst.WorldTransform;
            rec.Meta = { std::min<uint32_t>(inst.CustomDepthStencilValue, 255u), 0u, 0u, 0u };
            m_PreparedRecords.push_back(rec);

            PreparedDraw draw{};
            draw.Kind = PreparedDraw::GeometryKind::StaticOrNaniteLOD;
            draw.Pipeline = pipe;
            draw.RecordIndex = recIdx;
            draw.StaticMesh = std::move(meshView);
            draw.IndexCount = lodIndexCount;
            draw.IsNaniteIndexed = isNanite;
            m_PreparedDraws.push_back(std::move(draw));

            ++staticCount;
            if (isNanite) ++naniteCount;
        }

        for (size_t si = 0u; si < world.Skins.size(); ++si) {
            const auto& skin = world.Skins[si];
            if (!skin.RenderCustomDepth || !skin.Visible) continue;
            auto skinView = skin.NativeView ? skin.NativeView
                : (skin.NativeMesh ? skin.NativeMesh->CaptureView() : nullptr);
            if (!skinView || !skinView->IsValid()) continue;

            CullMode skinCull = CullMode::Back;
            if (!skin.SubmeshMaterials.empty() && skin.SubmeshMaterials.front().RHIMaterialAsset) {
                skinCull = skin.SubmeshMaterials.front().RHIMaterialAsset->GetDesc().CullMode;
            }

            const uint32_t stencilVal = std::min<uint32_t>(skin.CustomDepthStencilValue, 255u);
            nri::Pipeline* pipe = GetOrCreatePipeline(skinCull, b.ReverseWinding, true);
            if (!pipe) {
                return RenderPassResult::Failed("CustomDepthPass: failed creating skinned graphics pipeline");
            }
            const uint32_t boneRowOffset = static_cast<uint32_t>(m_PreparedBoneRows.size());
            uint32_t jointCount = 0u;
            if (!skin.CurrPalette.empty()) {
                jointCount = static_cast<uint32_t>(skin.CurrPalette.size());
                for (const auto& mat : skin.CurrPalette) {
                    m_PreparedBoneRows.push_back(mat.Row0);
                    m_PreparedBoneRows.push_back(mat.Row1);
                    m_PreparedBoneRows.push_back(mat.Row2);
                }
            } else if (!skin.BoneMatrices.empty()) {
                jointCount = static_cast<uint32_t>(skin.BoneMatrices.size());
                for (const auto& mat : skin.BoneMatrices) {
                    PackMat4To3x4Rows(mat, m_PreparedBoneRows);
                }
            }

            const uint32_t recIdx = static_cast<uint32_t>(m_PreparedRecords.size());
            DrawRecordGPU rec{};
            rec.WorldMatrix = skin.WorldTransform;
            rec.Meta = { stencilVal, boneRowOffset, jointCount, 2u };
            m_PreparedRecords.push_back(rec);

            PreparedDraw draw{};
            draw.Kind = PreparedDraw::GeometryKind::SkinnedVertexShader;
            draw.Pipeline = pipe;
            draw.RecordIndex = recIdx;
            draw.SkinnedMesh = std::move(skinView);
            draw.IndexCount = draw.SkinnedMesh->GetIndexCount();
            m_PreparedDraws.push_back(std::move(draw));
            ++skinnedCount;
        }

        m_RingIndex = (m_RingIndex + 1u) % static_cast<uint32_t>(m_Slots.size());
        auto& slot = m_Slots[m_RingIndex];
        if (!EnsureSlotBuffers(slot,
                               static_cast<uint32_t>(m_PreparedRecords.size()),
                               static_cast<uint32_t>(m_PreparedBoneRows.size()))) {
            return RenderPassResult::Failed("CustomDepthPass: failed ensuring host buffers");
        }

        PassConstantsGPU cb{};
        cb.ViewProjection = b.ViewProjectionZO;
        cb.PassParams = {
            static_cast<uint32_t>(m_PreparedDraws.size()),
            b.Viewport.Width,
            b.Viewport.Height,
            0u
        };
        if (!slot.PassConstantsBuffer.UpdateData(&cb, sizeof(cb), 0ull)) {
            return RenderPassResult::Failed("CustomDepthPass: PassConstantsBuffer upload failed");
        }
        if (!m_PreparedRecords.empty()) {
            const uint64_t drawBytes = static_cast<uint64_t>(m_PreparedRecords.size()) * sizeof(DrawRecordGPU);
            if (!slot.DrawRecordsBuffer.UpdateData(m_PreparedRecords.data(), drawBytes, 0ull)) {
                return RenderPassResult::Failed("CustomDepthPass: DrawRecordsBuffer upload failed");
            }
        }
        if (!m_PreparedBoneRows.empty()) {
            const uint64_t boneBytes = static_cast<uint64_t>(m_PreparedBoneRows.size()) * sizeof(glm::vec4);
            if (!slot.SkinBonesBuffer.UpdateData(m_PreparedBoneRows.data(), boneBytes, 0ull)) {
                return RenderPassResult::Failed("CustomDepthPass: SkinBonesBuffer upload failed");
            }
        }

        const std::array<RHIDescriptorPool::RHISingleDescriptorRangeUpdate, 3> updates = {{
            { 0u, slot.PassConstantsBuffer.GetCBV() },
            { 1u, slot.DrawRecordsBuffer.GetSRV() },
            { 2u, slot.SkinBonesBuffer.GetSRV() }
        }};
        if (!slot.DescriptorPool.UpdateSingleDescriptorRanges(slot.Space1Set, updates)) {
            return RenderPassResult::Failed("CustomDepthPass: Space1 descriptor update failed");
        }
        if (context.Graph) {
            if (!context.Graph->DeclareRead("CustomDepthPass", slot.Space1Set)) {
                return RenderPassResult::Failed("CustomDepthPass: RenderGraph DeclareRead(Space1Set) failed");
            }
            for (const auto& draw : m_PreparedDraws) {
                if (draw.Kind == PreparedDraw::GeometryKind::StaticOrNaniteLOD && draw.StaticMesh) {
                    if (!context.Graph->DeclareBuffer("CustomDepthPass", draw.StaticMesh->AcquireVertexLease(), RHIAccess::VertexBuffer) ||
                        !context.Graph->DeclareBuffer("CustomDepthPass", draw.StaticMesh->AcquireIndexLease(), RHIAccess::IndexBuffer)) {
                        return RenderPassResult::Failed("CustomDepthPass: RenderGraph DeclareBuffer(StaticMesh) failed");
                    }
                } else if (draw.Kind == PreparedDraw::GeometryKind::SkinnedVertexShader && draw.SkinnedMesh) {
                    if (!context.Graph->DeclareBuffer("CustomDepthPass", draw.SkinnedMesh->AcquireVertexLease(), RHIAccess::VertexBuffer) ||
                        !context.Graph->DeclareBuffer("CustomDepthPass", draw.SkinnedMesh->AcquireIndexLease(), RHIAccess::IndexBuffer)) {
                        return RenderPassResult::Failed("CustomDepthPass: RenderGraph DeclareBuffer(SkinnedMesh) failed");
                    }
                }
            }
        }

        const uint64_t w = static_cast<uint64_t>(b.CustomDepthTexture->GetWidth());
        const uint64_t h = static_cast<uint64_t>(b.CustomDepthTexture->GetHeight());
        m_LastStats = {};
        m_LastStats.Active = true;
        m_LastStats.TaggedMeshDraws = staticCount;
        m_LastStats.NaniteIndexedDraws = naniteCount;
        m_LastStats.SkinnedDraws = skinnedCount;
        // D32_FLOAT (4 B/px) + R8_UINT (1 B/px) = 5 B/px
        m_LastStats.AllocatedBytes = w * h * 5ull;
        return RenderPassResult{};
    }

    RenderPassResult CustomDepthPass::Record(const RenderPassContext& context) {
        KITE_PROFILE_SCOPE_CAT("CustomDepthPass::Record", "Render");
        if (!m_Frame || !m_Frame->Resources.UseCustomDepth || !context.Commands) {
            return RenderPassResult{ RenderPassStatus::Disabled, "untagged_scene" };
        }
        const auto cpuStart = std::chrono::steady_clock::now();
        const auto& b = *m_Frame;
        auto& commands = *context.Commands;

        m_Recorder.Reset(&context);
        if (!m_Recorder.BeginPass("CustomDepthPass")) {
            return RenderPassResult::Failed("CustomDepthPass: BeginPass failed");
        }

        nri::AttachmentDesc colorAttach{};
        colorAttach.descriptor = b.CustomStencilTexture->GetRTV();
        colorAttach.loadOp = nri::LoadOp::CLEAR;
        colorAttach.storeOp = nri::StoreOp::STORE;
        colorAttach.clearValue.color.ui = { 0u, 0u, 0u, 0u };

        nri::AttachmentDesc depthAttach{};
        depthAttach.descriptor = b.CustomDepthTexture->GetDSV();
        depthAttach.loadOp = nri::LoadOp::CLEAR;
        depthAttach.storeOp = nri::StoreOp::STORE;
        depthAttach.clearValue.depthStencil = { 0.0f, 0u };

        nri::RenderingDesc renderDesc{};
        renderDesc.colors = &colorAttach;
        renderDesc.colorNum = 1u;
        renderDesc.depth = depthAttach;
        m_Recorder.BeginRendering(renderDesc);

        const ViewPixelRect vp = b.Viewport;
        commands.SetViewport({
            static_cast<float>(vp.X),
            static_cast<float>(vp.Y),
            static_cast<float>(vp.Width),
            static_cast<float>(vp.Height),
            0.0f,
            1.0f
        });
        commands.SetScissor({
            static_cast<int16_t>(vp.X),
            static_cast<int16_t>(vp.Y),
            static_cast<nri::Dim_t>(vp.Width),
            static_cast<nri::Dim_t>(vp.Height)
        });

        auto& slot = m_Slots[m_RingIndex];
        commands.KeepAlive(b.CustomDepthTexture->AcquireLease());
        commands.KeepAlive(b.CustomStencilTexture->AcquireLease());
        commands.KeepAlive(slot.DescriptorPool.AcquireLease());
        commands.KeepAlive(slot.PassConstantsBuffer.AcquireLease());
        commands.KeepAlive(slot.DrawRecordsBuffer.AcquireLease());
        commands.KeepAlive(slot.SkinBonesBuffer.AcquireLease());

        commands.SetPipelineLayout(nri::BindPoint::GRAPHICS, m_PipelineLayout);
        slot.DescriptorPool.Bind(commands.GetNative());
        if (!m_Recorder.BindDescriptor(0u, slot.Space1Set, nri::BindPoint::GRAPHICS)) {
            m_Recorder.EndRendering();
            m_Recorder.Reset();
            return RenderPassResult::Failed("CustomDepthPass: BindDescriptor(Space1Set) failed");
        }

        nri::Pipeline* activePipe = nullptr;
        const RHIMeshView* boundStaticMesh = nullptr;
        const RHISkinnedMeshView* boundSkinnedMesh = nullptr;
        uint32_t drawCalls = 0u;

        for (const auto& draw : m_PreparedDraws) {
            if (!draw.Pipeline || draw.IndexCount == 0u) continue;
            if (draw.Pipeline != activePipe) {
                commands.SetPipeline(draw.Pipeline);
                activePipe = draw.Pipeline;
            }
            const PushConstantsGPU pc{ glm::uvec4(draw.RecordIndex, 0u, 0u, 0u) };
            commands.SetRootConstants(0u, &pc, sizeof(pc));

            if (draw.Kind == PreparedDraw::GeometryKind::StaticOrNaniteLOD && draw.StaticMesh) {
                if (boundStaticMesh != draw.StaticMesh.get()) {
                    draw.StaticMesh->Bind(commands);
                    boundStaticMesh = draw.StaticMesh.get();
                    boundSkinnedMesh = nullptr;
                }
                commands.KeepAlive(draw.StaticMesh->AcquireVertexLease());
                commands.KeepAlive(draw.StaticMesh->AcquireIndexLease());
                draw.StaticMesh->DrawLOD(commands, 0u, 1u);
                ++drawCalls;
            } else if (draw.Kind == PreparedDraw::GeometryKind::SkinnedVertexShader && draw.SkinnedMesh) {
                if (boundSkinnedMesh != draw.SkinnedMesh.get()) {
                    draw.SkinnedMesh->Bind(commands);
                    boundSkinnedMesh = draw.SkinnedMesh.get();
                    boundStaticMesh = nullptr;
                }
                commands.KeepAlive(draw.SkinnedMesh->AcquireVertexLease());
                commands.KeepAlive(draw.SkinnedMesh->AcquireIndexLease());
                draw.SkinnedMesh->Draw(commands, 1u);
                ++drawCalls;
            }
        }

        m_Recorder.EndRendering();
        m_Recorder.Reset();
        if (b.DrawCallCount) {
            *b.DrawCallCount += drawCalls;
        }
        m_LastStats.PassCpuMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - cpuStart).count();
        return RenderPassResult{};
    }

    void CustomDepthPass::Finalize(const RenderPassContext&, const RenderPassResult&) {
        m_PreparedRecords.clear();
        m_PreparedBoneRows.clear();
        m_PreparedDraws.clear();
    }

} // namespace Kite::Passes
