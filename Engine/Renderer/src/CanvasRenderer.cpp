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

#include "CanvasRenderer_Internal.hpp"
#include <Kite/ImageTextureCache.hpp>
#include <Kite/Log.hpp>
#include <Kite/RuntimeRenderTargetRegistry.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace Kite {
using namespace RHI;
namespace {

    struct alignas(16) CanvasUIFrameConstants {
        glm::vec4 ViewportAndTime{ 0.0f };
        glm::vec4 Reserved[15]{};
    };
    static_assert(sizeof(CanvasUIFrameConstants) == 256, "CanvasUIFrameCB must be 256 bytes");

    bool BatchScissorEqual(const glm::vec4& a, const glm::vec4& b) noexcept {
        return static_cast<int32_t>(a.x) == static_cast<int32_t>(b.x) &&
               static_cast<int32_t>(a.y) == static_cast<int32_t>(b.y) &&
               static_cast<int32_t>(a.z) == static_cast<int32_t>(b.z) &&
               static_cast<int32_t>(a.w) == static_cast<int32_t>(b.w);
    }

} // namespace

    CanvasRenderer::Storage::~Storage() {
        auto* dev = (RHIDevice::Get().IsInitialized() && RHIDevice::Get().GetEpoch() == Epoch) ? &RHIDevice::Get() : nullptr;
        DestroyTimestampRing(dev);
    }

    void CanvasRenderer::Storage::InitTimestampRing(RHIDevice& device) {
        DestroyTimestampRing(&device);
        if (device.GetCapabilities().TimestampFrequencyHz == 0u || !device.GetNRICore().CreateQueryPool) {
            return;
        }
        nri::QueryPoolDesc qpDesc{};
        qpDesc.queryType = nri::QueryType::TIMESTAMP;
        qpDesc.capacity = 2u;
        for (size_t i = 0; i < TimestampRing.size(); ++i) {
            auto& slot = TimestampRing[i];
            RHIBufferDesc rbDesc{};
            rbDesc.Size = 2u * sizeof(uint64_t);
            rbDesc.MemoryLocation = RHIMemoryLocation::HostReadback;
            rbDesc.DebugName = "CanvasUITimestampReadback";
            if (device.GetNRICore().CreateQueryPool(*device.GetNRIDevice(), qpDesc, slot.Pool) != nri::Result::SUCCESS ||
                !slot.Pool || !slot.Readback.Init(rbDesc)) {
                slot.Readback.Shutdown();
                if (slot.Pool && device.GetNRICore().DestroyQueryPool) {
                    device.GetNRICore().DestroyQueryPool(slot.Pool);
                }
                slot.Pool = nullptr;
            }
            slot.Pending = false;
            slot.Completion = {};
        }
    }

    void CanvasRenderer::Storage::DestroyTimestampRing(RHIDevice* device) {
        for (auto& slot : TimestampRing) {
            slot.Readback.Shutdown();
            if (slot.Pool && device && device->GetNRICore().DestroyQueryPool) {
                device->GetNRICore().DestroyQueryPool(slot.Pool);
            }
            slot.Pool = nullptr;
            slot.Pending = false;
            slot.Completion = {};
        }
    }

    void CanvasRenderer::Storage::PollCompletedTimestamps(RHIDevice& device) {
        const uint64_t freq = device.GetCapabilities().TimestampFrequencyHz;
        if (freq == 0u) return;
        for (auto& slot : TimestampRing) {
            if (!slot.Pending || !slot.Completion || !device.IsCompleted(slot.Completion)) continue;
            uint64_t ticks[2] = { 0ull, 0ull };
            if (void* mapped = slot.Readback.Map()) {
                std::memcpy(ticks, mapped, sizeof(ticks));
                slot.Readback.Unmap();
                if (ticks[1] >= ticks[0]) {
                    LastCompletedGpuMs = static_cast<double>(ticks[1] - ticks[0]) * 1000.0 / static_cast<double>(freq);
                    HasCompletedGpuTiming = true;
                }
            }
            slot.Pending = false;
            slot.Completion = {};
        }
    }

    bool CanvasRenderer::Storage::InitNative() {
        auto& device = RHIDevice::Get();
        Epoch = device.GetEpoch();
        if (!Frame.Init() || !Sampler.Init(RHISamplerDesc::Bilinear(RHIAddressMode::ClampToEdge))) return false;
        if (!InitMaterialSamplers()) return false;
        BufferRing.resize(3);
        InitTimestampRing(device);

        nri::RootDescriptorDesc root{};
        root.registerIndex = 0;
        root.descriptorType = nri::DescriptorType::CONSTANT_BUFFER;
        root.shaderStages = nri::StageBits::VERTEX_SHADER;

        nri::DescriptorRangeDesc range{};
        range.baseRegisterIndex = 0;
        range.descriptorNum = 1;
        range.descriptorType = nri::DescriptorType::TEXTURE;
        range.shaderStages = nri::StageBits::FRAGMENT_SHADER;

        nri::DescriptorSetDesc set{};
        set.registerSpace = 1;
        set.ranges = &range;
        set.rangeNum = 1;

        nri::RootSamplerDesc sampler{};
        sampler.registerIndex = 0;
        sampler.shaderStages = nri::StageBits::FRAGMENT_SHADER;
        sampler.desc = RHISamplerDesc::Bilinear(RHIAddressMode::ClampToEdge).ToNRIDesc();

        nri::PipelineLayoutDesc desc{};
        desc.rootDescriptors = &root;
        desc.rootDescriptorNum = 1;
        desc.descriptorSets = &set;
        desc.descriptorSetNum = 1;
        desc.rootSamplers = &sampler;
        desc.rootSamplerNum = 1;
        desc.shaderStages = nri::StageBits::VERTEX_SHADER | nri::StageBits::FRAGMENT_SHADER;
        if (!Layout.Init(desc)) return false;

        RHIShaderCompileDesc shader;
        LoadedShaderSource loadedShader;
        std::string loadError;
        if (!RHIShaderLibrary::Get().LoadShader("Canvas2D.hlsl", loadedShader, &loadError)) {
            KITE_CORE_ERROR("CanvasRenderer: Failed to load Canvas2D.hlsl: {0}", loadError);
            return false;
        }
        shader.Source = std::move(loadedShader.Source);
        shader.SourcePath = loadedShader.VirtualPath;
        shader.IncludeDirs = std::move(loadedShader.IncludeDirs);
        shader.Format = (device.GetBackend() == RHIType::Vulkan) ? RHIShaderFormat::SPIRV : RHIShaderFormat::DXIL;
        shader.Stage = RHIShaderStage::Vertex;
        shader.EntryPoint = "VSMain";
        auto vertex = RHIShaderCompiler::Get().Compile(shader);
        if (!vertex.Success) return false;
        VS = std::move(vertex.Bytecode);

        shader.Stage = RHIShaderStage::Fragment;
        shader.EntryPoint = "PSMain";
        auto pixel = RHIShaderCompiler::Get().Compile(shader);
        if (!pixel.Success) return false;
        PS = std::move(pixel.Bytecode);
        return true;
    }

    CanvasRenderer::Storage::BufferSlot* CanvasRenderer::Storage::AcquireIdleBufferSlot(RHIDevice& device) {
        if (BufferRing.empty()) BufferRing.resize(3);
        const size_t count = BufferRing.size();
        for (size_t step = 0; step < count; ++step) {
            const size_t idx = (ActiveBufferSlot + 1 + step) % count;
            auto& slot = BufferRing[idx];
            if (!slot.NeedsCompletionStamp || device.IsCompleted(slot.LastUsedToken)) {
                ActiveBufferSlot = idx;
                return &BufferRing[idx];
            }
        }
        if (count < 8) {
            BufferRing.emplace_back();
            ActiveBufferSlot = BufferRing.size() - 1;
            return &BufferRing[ActiveBufferSlot];
        }
        const size_t fallbackIdx = (ActiveBufferSlot + 1) % BufferRing.size();
        auto& waitSlot = BufferRing[fallbackIdx];
        if (waitSlot.NeedsCompletionStamp) {
            device.WaitForCompletion(waitSlot.LastUsedToken);
        }
        ActiveBufferSlot = fallbackIdx;
        return &BufferRing[ActiveBufferSlot];
    }

    CanvasRenderer::CanvasRenderer() = default;
    CanvasRenderer::~CanvasRenderer() = default;

    uint32_t CanvasRenderer::GetBufferRingSlotCount() const {
        return m_Storage ? static_cast<uint32_t>(m_Storage->BufferRing.size()) : 0u;
    }

    size_t CanvasRenderer::GetActiveBufferRingSlotIndex() const {
        return m_Storage ? m_Storage->ActiveBufferSlot : 0u;
    }

    CanvasSubmission CanvasRenderer::Storage::SubmitBatchedPacket(
        std::unique_ptr<Storage>& storage,
        const glm::vec2& extent,
        std::span<const CanvasVertex> vertices,
        std::span<const uint32_t> indices,
        std::span<const ImageSourceData> images,
        std::span<const std::string> runtimeTargets,
        std::span<const CanvasMaterialInstanceSpec> materials,
        std::span<const CanvasDrawBatch> batches,
        float timeSeconds,
        bool clearTarget,
        const glm::vec4& clearColor,
        RHITexture* target
    ) {
        const auto cpuStart = std::chrono::steady_clock::now();
        if (extent.x <= 0.0f || extent.y <= 0.0f || extent.x > 65535.0f || extent.y > 65535.0f ||
            !std::isfinite(extent.x) || !std::isfinite(extent.y)) {
            return {};
        }
        const auto width = static_cast<uint32_t>(extent.x);
        const auto height = static_cast<uint32_t>(extent.y);
        if (batches.empty() && !clearTarget) {
            CanvasSubmission ok{};
            ok.Success = true;
            return ok;
        }

        auto& device = RHIDevice::Get();
        if (!device.IsNativeReady() || !device.CanSubmit() || !target || !target->IsValid() || !target->GetRTV() ||
            target->GetWidth() != width || target->GetHeight() != height) {
            return {};
        }
        if (!storage || storage->Epoch != device.GetEpoch()) {
            auto candidate = std::make_unique<Storage>();
            if (!candidate->InitNative()) return {};
            storage = std::move(candidate);
        }
        auto& state = *storage;
        state.PollCompletedTimestamps(device);

        if (!state.Frame.Begin()) return {};
        bool submitted = false;
        auto cleanup = std::unique_ptr<Storage, std::function<void(Storage*)>>(
            &state, [&](auto*) { if (!submitted) state.Frame.Abandon(); });

        const RHIShaderFormat shaderFmt = (device.GetBackend() == RHIType::Vulkan) ? RHIShaderFormat::SPIRV : RHIShaderFormat::DXIL;
        const nri::Format targetFmt = ToNRIFormat(target->GetFormat());

        Storage::BufferSlot* bufSlot = nullptr;
        RHIDescriptorPool* descriptorPool = nullptr;
        std::unordered_map<uint32_t, nri::DescriptorSet*> texSetMap;
        std::vector<ResolvedBatchMaterial> resolvedMaterials;
        CanvasSubmission result{};

        if (!batches.empty()) {
            if (vertices.empty() || indices.empty()) return {};
            bufSlot = state.AcquireIdleBufferSlot(device);
            if (!bufSlot) return {};

            const uint64_t vertexBytes = vertices.size() * sizeof(CanvasVertex);
            const uint64_t indexBytes = indices.size() * sizeof(uint32_t);
            if (!bufSlot->Vertices.IsValid() || bufSlot->Vertices.GetSize() < vertexBytes) {
                const uint64_t allocBytes = std::max<uint64_t>(vertexBytes, 256ull * sizeof(CanvasVertex));
                if (!bufSlot->Vertices.Init(RHIBufferDesc::Vertex(allocBytes, RHIMemoryLocation::HostUpload, "Canvas ring vertices"), nullptr)) return {};
            }
            if (!bufSlot->Vertices.UpdateData(vertices.data(), vertexBytes, 0)) return {};

            if (!bufSlot->Indices.IsValid() || bufSlot->Indices.GetSize() < indexBytes) {
                const uint64_t allocBytes = std::max<uint64_t>(indexBytes, 256ull * 6ull * sizeof(uint32_t));
                if (!bufSlot->Indices.Init(RHIBufferDesc::Index(allocBytes, RHIMemoryLocation::HostUpload, "Canvas ring indices"), nullptr)) return {};
            }
            if (!bufSlot->Indices.UpdateData(indices.data(), indexBytes, 0)) return {};

            if (!bufSlot->UIFrameCB.IsValid()) {
                if (!bufSlot->UIFrameCB.Init(RHIBufferDesc::Constant(sizeof(CanvasUIFrameConstants), RHIMemoryLocation::HostUpload, "CanvasUIFrameCB"), nullptr)) return {};
            }
            CanvasUIFrameConstants frameCB{};
            frameCB.ViewportAndTime = glm::vec4(static_cast<float>(width), static_cast<float>(height), 1.0f, timeSeconds);
            if (!bufSlot->UIFrameCB.UpdateData(&frameCB, sizeof(frameCB), 0)) return {};

            state.Images.clear();
            state.Images.push_back(RHIMaterial::GetDefaultWhiteTexture());
            for (const auto& source : images) {
                auto image = ImageTextureCache::GetNative(source);
                if (!image) return {};
                state.Images.push_back(std::move(image));
            }

            std::vector<std::shared_ptr<RHITexture>> runtimeImages;
            runtimeImages.reserve(runtimeTargets.size());
            for (const auto& rtId : runtimeTargets) {
                auto rt = RuntimeRenderTargetRegistry::Get().FindNativeColor(rtId);
                if (!rt || !rt->IsValid() || rt.get() == target) {
                    runtimeImages.push_back(RHIMaterial::GetDefaultWhiteTexture());
                } else {
                    state.Images.push_back(rt);
                    runtimeImages.push_back(std::move(rt));
                }
            }

            std::vector<CanvasMaterialProgram> matPrograms;
            std::vector<MaterialPipelineEntry*> matPipelines;
            std::vector<bool> matValid;
            uint32_t matSets = 0u, matTextures = 0u, matSamplers = 0u;
            state.ResolveFrameMaterials(materials, shaderFmt, targetFmt, *bufSlot,
                matPrograms, matPipelines, matValid, result.FallbackMaterialCount,
                matSets, matTextures, matSamplers);

            std::vector<uint32_t> uniqueTexIds;
            uniqueTexIds.reserve(batches.size());
            for (const auto& batch : batches) {
                const bool usesCustomMat = (batch.MaterialIndex > 0u) &&
                    ((batch.MaterialIndex - 1u) < matValid.size()) && matValid[batch.MaterialIndex - 1u];
                if (!usesCustomMat && !texSetMap.contains(batch.TextureIndex)) {
                    texSetMap.emplace(batch.TextureIndex, nullptr);
                    uniqueTexIds.push_back(batch.TextureIndex);
                }
            }

            const uint32_t reqSets = std::max<uint32_t>(64u, static_cast<uint32_t>(uniqueTexIds.size()) + matSets);
            const uint32_t reqTex = std::max<uint32_t>(64u, static_cast<uint32_t>(uniqueTexIds.size()) + matTextures);
            const uint32_t reqSamplers = std::max<uint32_t>(256u, matSamplers);
            if (!state.DescriptorRing.IsValid()) {
                RHIDescriptorRingDesc ringDesc{};
                ringDesc.PoolDesc.MaxDescriptorSets = reqSets;
                ringDesc.PoolDesc.MaxTextures = reqTex;
                ringDesc.PoolDesc.MaxSamplers = reqSamplers;
                ringDesc.MinSlots = 3;
                ringDesc.MaxSlots = 8;
                ringDesc.LinearResetOnAcquire = true;
                ringDesc.DebugName = "CanvasDescriptorRing";
                if (!state.DescriptorRing.Init(ringDesc)) return {};
            } else if (!state.DescriptorRing.EnsureActiveCapacity(reqSets, std::max(reqTex, reqSamplers))) {
                return {};
            }
            if (!state.DescriptorRing.EnsureIdleSlot(false)) return {};
            descriptorPool = state.DescriptorRing.GetActivePool();
            if (!descriptorPool || !descriptorPool->IsValid()) return {};

            for (uint32_t texIdx : uniqueTexIds) {
                RHITexture* boundTex = nullptr;
                if (texIdx & kCanvasRuntimeTargetFlag) {
                    const uint32_t rtIdx = texIdx & ~kCanvasRuntimeTargetFlag;
                    if (rtIdx >= runtimeImages.size() || !runtimeImages[rtIdx]) return {};
                    boundTex = runtimeImages[rtIdx].get();
                } else {
                    if (texIdx >= state.Images.size() || !state.Images[texIdx]) return {};
                    boundTex = state.Images[texIdx].get();
                }
                auto* set = descriptorPool->AllocateDescriptorSet(state.Layout, 0);
                if (!set || !descriptorPool->UpdateTextureRange(set, 0, 0, { boundTex->GetSRV() })) return {};
                texSetMap[texIdx] = set;
            }

            if (!state.PopulateFrameMaterialDescriptors(materials, matPrograms, matPipelines, matValid,
                                                        *bufSlot, *descriptorPool, resolvedMaterials)) {
                return {};
            }
        }

        // Acquire an idle timestamp query slot (never stalls)
        TimestampSlot* tsSlot = nullptr;
        for (size_t step = 0; step < state.TimestampRing.size(); ++step) {
            const size_t idx = (state.ActiveTimestampSlot + 1 + step) % state.TimestampRing.size();
            auto& cand = state.TimestampRing[idx];
            if (cand.Pool && !cand.Pending) {
                state.ActiveTimestampSlot = idx;
                tsSlot = &cand;
                break;
            }
        }

        auto& commands = *state.Frame.GetCommands();
        if (tsSlot && device.GetNRICore().ResetQueries && device.GetNRICore().CmdEndQuery) {
            device.GetNRICore().ResetQueries(*tsSlot->Pool, 0u, 2u);
            device.GetNRICore().CmdEndQuery(*commands.GetNative(), *tsSlot->Pool, 0u);
        }

        commands.TransitionTexture(
            target->GetNative(),
            clearTarget ? RHIResourceLayout::Undefined : RHIResourceLayout::ShaderResource,
            RHIResourceLayout::ColorAttachment);

        nri::AttachmentDesc color{};
        color.descriptor = target->GetRTV();
        color.loadOp = clearTarget ? nri::LoadOp::CLEAR : nri::LoadOp::LOAD;
        color.storeOp = nri::StoreOp::STORE;
        if (clearTarget) {
            color.clearValue.color.f = { clearColor.r, clearColor.g, clearColor.b, clearColor.a };
        }
        nri::RenderingDesc rendering{};
        rendering.colors = &color;
        rendering.colorNum = 1;

        if (!batches.empty()) {
            RHIGraphicsPipelineDesc defaultPipe{};
            defaultPipe.Layout = &state.Layout;
            defaultPipe.Shaders = { state.VS, state.PS };
            defaultPipe.Rasterizer.CullMode = nri::CullMode::NONE;
            defaultPipe.DepthStencil.DepthTestEnable = false;
            defaultPipe.DepthStencil.DepthWriteEnable = false;
            defaultPipe.DepthStencil.DepthStencilFormat = nri::Format::UNKNOWN;
            defaultPipe.ColorAttachmentFormats = { targetFmt };
            defaultPipe.ColorAttachments = { RHIBlendAttachmentDesc::AlphaBlend() };
            defaultPipe.VertexInput.Streams = { { 0, sizeof(CanvasVertex), nri::VertexStreamStepRate::PER_VERTEX } };
            defaultPipe.VertexInput.Attributes = {
                { "POSITION", 0, 0, 0, nri::Format::RG32_SFLOAT, 0 },
                { "TEXCOORD", 0, 1, 8, nri::Format::RG32_SFLOAT, 0 },
                { "COLOR", 0, 2, 16, nri::Format::RGBA32_SFLOAT, 0 },
                { "COLOR", 1, 3, 32, nri::Format::RGBA32_SFLOAT, 0 },
                { "TEXCOORD", 1, 4, 48, nri::Format::RG32_SFLOAT, 0 },
                { "RADIUS", 0, 5, 56, nri::Format::R32_SFLOAT, 0 },
                { "BORDER", 0, 6, 60, nri::Format::R32_SFLOAT, 0 },
                { "ANGLERANGE", 0, 7, 64, nri::Format::RG32_SFLOAT, 0 },
                { "TEXINDEX", 0, 8, 72, nri::Format::R32_UINT, 0 },
                { "PRIMTYPE", 0, 9, 76, nri::Format::R32_UINT, 0 }
            };
            auto* defaultPSO = RHIPipelineCache::Get().GetOrCreateGraphicsPipeline(defaultPipe);
            if (!defaultPSO) return {};

            descriptorPool->Bind(commands.GetNative());
            commands.SetVertexBuffer(0, bufSlot->Vertices, 0, sizeof(CanvasVertex));
            commands.SetIndexBuffer(bufSlot->Indices, 0, nri::IndexType::UINT32);
            commands.BeginRendering(rendering);
            commands.SetViewport({ 0.0f, 0.0f, float(width), float(height), 0.0f, 1.0f });

            uint32_t boundMatKey = std::numeric_limits<uint32_t>::max();
            uint32_t boundTexIndex = std::numeric_limits<uint32_t>::max();
            glm::vec4 prevScissor{ -1.0f };
            bool hasPrevBatch = false;
            uint32_t prevMatKey = 0u;
            uint32_t prevTexKey = 0u;

            for (const auto& batch : batches) {
                if (batch.ScissorRect.z <= 0.0f || batch.ScissorRect.w <= 0.0f || batch.IndexCount == 0) continue;
                const bool hasValidCustom = (batch.MaterialIndex > 0u) &&
                    ((batch.MaterialIndex - 1u) < resolvedMaterials.size()) &&
                    resolvedMaterials[batch.MaterialIndex - 1u].Valid;
                const uint32_t effectiveMatKey = hasValidCustom ? batch.MaterialIndex : 0u;

                if (hasPrevBatch) {
                    if (effectiveMatKey != prevMatKey) ++result.MaterialBatchBreaks;
                    if (!BatchScissorEqual(batch.ScissorRect, prevScissor)) ++result.ScissorBatchBreaks;
                    if (effectiveMatKey == 0u && prevMatKey == 0u && batch.TextureIndex != prevTexKey) ++result.TextureBatchBreaks;
                }
                hasPrevBatch = true;
                prevMatKey = effectiveMatKey;
                prevTexKey = batch.TextureIndex;
                prevScissor = batch.ScissorRect;

                commands.SetScissor({
                    static_cast<int16_t>(batch.ScissorRect.x),
                    static_cast<int16_t>(batch.ScissorRect.y),
                    static_cast<uint16_t>(batch.ScissorRect.z),
                    static_cast<uint16_t>(batch.ScissorRect.w)
                });

                if (effectiveMatKey == 0u) {
                    const auto texIt = texSetMap.find(batch.TextureIndex);
                    if (texIt == texSetMap.end() || !texIt->second) continue;
                    if (boundMatKey != 0u) {
                        commands.SetPipelineLayout(nri::BindPoint::GRAPHICS, state.Layout);
                        commands.SetPipeline(defaultPSO);
                        commands.SetRootDescriptor(0, bufSlot->UIFrameCB.GetCBV());
                        boundMatKey = 0u;
                        boundTexIndex = std::numeric_limits<uint32_t>::max();
                    }
                    if (boundTexIndex != batch.TextureIndex) {
                        RHIDescriptorPool::BindDescriptorSet(commands.GetNative(), 0, texIt->second);
                        boundTexIndex = batch.TextureIndex;
                    }
                    commands.DrawIndexed(batch.IndexCount, 1, batch.IndexStart, 0, 0);
                    ++result.DefaultPathDrawCalls;
                } else {
                    const auto& rm = resolvedMaterials[effectiveMatKey - 1u];
                    if (boundMatKey != effectiveMatKey) {
                        auto& entry = *rm.PipelineEntry;
                        commands.SetPipelineLayout(nri::BindPoint::GRAPHICS, entry.Layout);
                        commands.SetPipeline(entry.Pipeline);
                        commands.SetRootDescriptor(static_cast<uint32_t>(entry.FrameCBRootSlot), bufSlot->UIFrameCB.GetCBV());
                        if (entry.ParamCBRootSlot >= 0 && rm.ParamCB) {
                            commands.SetRootDescriptor(static_cast<uint32_t>(entry.ParamCBRootSlot), rm.ParamCB->GetCBV());
                        }
                        if (entry.Space1SetIndex >= 0 && rm.Space1Set) {
                            RHIDescriptorPool::BindDescriptorSet(commands.GetNative(), static_cast<uint32_t>(entry.Space1SetIndex), rm.Space1Set);
                        }
                        boundMatKey = effectiveMatKey;
                        boundTexIndex = std::numeric_limits<uint32_t>::max();
                    }
                    commands.DrawIndexed(batch.IndexCount, 1, batch.IndexStart, 0, 0);
                    ++result.MaterialDrawCalls;
                }
                ++result.DrawCalls;
            }
            commands.EndRendering();
        } else {
            commands.BeginRendering(rendering);
            commands.EndRendering();
        }

        commands.TransitionTexture(target->GetNative(), RHIResourceLayout::ColorAttachment, RHIResourceLayout::ShaderResource);

        if (tsSlot && device.GetNRICore().CmdEndQuery && device.GetNRICore().CmdCopyQueries) {
            device.GetNRICore().CmdEndQuery(*commands.GetNative(), *tsSlot->Pool, 1u);
            device.GetNRICore().CmdCopyQueries(*commands.GetNative(), *tsSlot->Pool, 0u, 2u, *tsSlot->Readback.GetNative(), 0ull);
            commands.KeepAlive(tsSlot->Readback.AcquireLease());
        }

        if (!state.Frame.End() || !state.Frame.Submit()) return {};

        const RHICompletionToken token = state.Frame.GetCompletion();
        if (bufSlot) {
            bufSlot->LastUsedToken = token;
            bufSlot->NeedsCompletionStamp = true;
        }
        if (!batches.empty()) {
            state.DescriptorRing.StampActiveCompletion(token);
        }
        if (tsSlot) {
            tsSlot->Completion = token;
            tsSlot->Pending = true;
        }
        submitted = true;
        result.Success = true;
        result.CpuSubmitMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - cpuStart).count();
        result.GpuMs = state.LastCompletedGpuMs;
        result.GpuTimingValid = state.HasCompletedGpuTiming;
        return result;
    }

    CanvasSubmission CanvasRenderer::Submit(const CanvasDrawData& canvas, RHITexture* target) {
        const auto batches = UICanvasPacketBuilder::BuildBatches(
            canvas.Vertices, canvas.Indices, canvas.Clips, canvas.Extent, canvas.QuadMaterials);
        return Storage::SubmitBatchedPacket(
            m_Storage,
            canvas.Extent,
            canvas.Vertices,
            canvas.Indices,
            canvas.Images,
            canvas.RuntimeTargets,
            canvas.Materials,
            batches,
            canvas.TimeSeconds,
            canvas.ClearTarget,
            canvas.ClearColor,
            target);
    }

    CanvasSubmission CanvasRenderer::Submit(const CanvasRenderPacket& packet, RHITexture* target) {
        return Storage::SubmitBatchedPacket(
            m_Storage,
            packet.Extent,
            packet.Vertices,
            packet.Indices,
            packet.Images,
            packet.RuntimeTargets,
            packet.Materials,
            packet.Batches,
            packet.TimeSeconds,
            packet.ClearTarget,
            packet.ClearColor,
            target);
    }

} // namespace Kite
