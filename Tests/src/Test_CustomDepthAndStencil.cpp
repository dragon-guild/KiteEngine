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

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

#include "Test_MinimalRenderSettings.hpp"

#include <Kite/AnimationComponents.hpp>
#include <Kite/Components.hpp>
#include <Kite/Entity.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneExtraction.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/SceneSerializer.hpp>
#include <Kite/StaticMeshlet.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIDescriptorPool.hpp>
#include <Kite/RHI/RHIDiagnostics.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>
#include <Kite/RHI/RHISkinnedMesh.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {
    using namespace Kite;

    bool Check(bool cond, const std::string& msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
        }
        return cond;
    }

    RHI::RHIResourceLayout FromNRILayout(nri::Layout layout) {
        switch (layout) {
            case nri::Layout::SHADER_RESOURCE:          return RHI::RHIResourceLayout::ShaderResource;
            case nri::Layout::SHADER_RESOURCE_STORAGE:  return RHI::RHIResourceLayout::ShaderResourceStorage;
            case nri::Layout::COLOR_ATTACHMENT:         return RHI::RHIResourceLayout::ColorAttachment;
            case nri::Layout::DEPTH_STENCIL_ATTACHMENT: return RHI::RHIResourceLayout::DepthStencilWrite;
            case nri::Layout::DEPTH_STENCIL_READONLY:   return RHI::RHIResourceLayout::DepthStencilRead;
            case nri::Layout::COPY_SOURCE:              return RHI::RHIResourceLayout::CopySource;
            case nri::Layout::COPY_DESTINATION:         return RHI::RHIResourceLayout::CopyDest;
            default:                                    return RHI::RHIResourceLayout::ShaderResource;
        }
    }

    std::shared_ptr<RHI::RHIMesh> CreateFrontQuadMesh(float halfW, float halfH, const char* name) {
        std::vector<RHI::RHIVertex3D> verts(4u);
        const glm::vec3 n(0.0f, 0.0f, 1.0f);
        const glm::vec4 t(1.0f, 0.0f, 0.0f, 1.0f);
        const glm::vec4 c(1.0f, 1.0f, 1.0f, 1.0f);
        verts[0] = { {-halfW, -halfH, 0.0f}, n, t, {0.0f, 1.0f}, c };
        verts[1] = { { halfW, -halfH, 0.0f}, n, t, {1.0f, 1.0f}, c };
        verts[2] = { { halfW,  halfH, 0.0f}, n, t, {1.0f, 0.0f}, c };
        verts[3] = { {-halfW,  halfH, 0.0f}, n, t, {0.0f, 0.0f}, c };
        std::vector<uint32_t> indices = { 0u, 1u, 2u, 0u, 2u, 3u };
        auto mesh = std::make_shared<RHI::RHIMesh>();
        if (!mesh->Init(verts, indices, name)) return nullptr;
        return mesh;
    }

    std::shared_ptr<RHI::RHISkinnedMesh> CreateSkinnedBox(float halfExtent) {
        using namespace Kite::RHI;
        std::vector<RHISkinnedVertex3D> verts;
        std::vector<uint32_t> indices;
        auto pushFace = [&](glm::vec3 n, glm::vec4 t, glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3) {
            const uint32_t base = static_cast<uint32_t>(verts.size());
            auto mk = [&](glm::vec3 p, glm::vec2 uv) {
                RHISkinnedVertex3D v{};
                v.Position = p;
                v.SetNormal(n);
                v.SetTangent(t);
                v.SetTexCoord(uv);
                v.SetColor({ 1, 1, 1, 1 });
                v.SetJointIndices({ 0u, 0u, 0u, 0u });
                v.SetJointWeights({ 1.0f, 0.0f, 0.0f, 0.0f });
                return v;
            };
            verts.push_back(mk(p0, { 0, 0 }));
            verts.push_back(mk(p1, { 1, 0 }));
            verts.push_back(mk(p2, { 1, 1 }));
            verts.push_back(mk(p3, { 0, 1 }));
            indices.insert(indices.end(), { base + 0, base + 1, base + 2, base + 0, base + 2, base + 3 });
        };
        const float h = halfExtent;
        pushFace({ 0, 0, 1 }, { 1, 0, 0, 1 }, { -h, -h,  h }, {  h, -h,  h }, {  h,  h,  h }, { -h,  h,  h });
        pushFace({ 0, 0,-1 }, { -1, 0, 0, 1 }, {  h, -h, -h }, { -h, -h, -h }, { -h,  h, -h }, {  h,  h, -h });
        pushFace({ 0, 1, 0 }, { 1, 0, 0, 1 }, { -h,  h,  h }, {  h,  h,  h }, {  h,  h, -h }, { -h,  h, -h });
        pushFace({ 0,-1, 0 }, { 1, 0, 0, 1 }, { -h, -h, -h }, {  h, -h, -h }, {  h, -h,  h }, { -h, -h,  h });
        pushFace({ 1, 0, 0 }, { 0, 0,-1, 1 }, {  h, -h,  h }, {  h, -h, -h }, {  h,  h, -h }, {  h,  h,  h });
        pushFace({-1, 0, 0 }, { 0, 0, 1, 1 }, { -h, -h, -h }, { -h, -h,  h }, { -h,  h,  h }, { -h,  h, -h });

        RHISkinnedSubmesh sub{};
        sub.Name = "SkinnedBox";
        sub.SlotId = "slot0";
        sub.MaterialSlotIndex = 0u;
        sub.IndexOffset = 0u;
        sub.IndexCount = static_cast<uint32_t>(indices.size());
        sub.VertexOffset = 0u;
        sub.VertexCount = static_cast<uint32_t>(verts.size());
        sub.BoundingMin = glm::vec3(-h);
        sub.BoundingMax = glm::vec3(h);

        auto sk = std::make_shared<RHISkinnedMesh>();
        if (!sk->Init(verts, indices, { &sub, 1 }, "S19CustomDepthSkinnedBox")) return nullptr;
        return sk;
    }

    bool ReadbackR8UintTexture(RHI::RHIDevice& device, const RHI::RHITexture& tex, std::vector<uint8_t>& outBytes) {
        if (!tex.IsValid()) return false;
        const uint32_t w = tex.GetWidth();
        const uint32_t h = tex.GetHeight();
        const uint32_t rowAlign = (std::max)(1u, device.GetNRICore().GetDeviceDesc(*device.GetNRIDevice()).memoryAlignment.uploadBufferTextureRow);
        const uint32_t rowPitch = (w + rowAlign - 1u) & ~(rowAlign - 1u);
        const uint64_t bufSize = static_cast<uint64_t>(rowPitch) * h;

        RHI::RHIBuffer rb;
        RHI::RHIBufferDesc rbDesc{};
        rbDesc.Size = bufSize;
        rbDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
        rbDesc.DebugName = "S19StencilReadback";
        if (!rb.Init(rbDesc)) return false;

        const auto lease = device.GetResources().AcquireNative(tex.GetNative());
        const auto state = lease
            ? device.GetResources().GetTextureState(lease.GetHandle(), 0u, 0u, nri::PlaneBits::COLOR)
            : std::nullopt;
        const auto curLayout = state.has_value() ? FromNRILayout(state->layout) : RHI::RHIResourceLayout::ShaderResource;

        RHI::RHICommandBuffer cmd;
        if (!cmd.Init(device.GetGraphicsQueue()) || !cmd.Begin()) return false;
        cmd.KeepAlive(tex.AcquireLease());
        cmd.KeepAlive(rb.AcquireLease());
        cmd.TransitionTexture(tex.GetNative(), curLayout, RHI::RHIResourceLayout::CopySource);
        nri::TextureRegionDesc region{};
        region.width = static_cast<nri::Dim_t>(w);
        region.height = static_cast<nri::Dim_t>(h);
        region.depth = 1u;
        nri::TextureDataLayoutDesc dstLayout{};
        dstLayout.rowPitch = rowPitch;
        dstLayout.slicePitch = bufSize;
        cmd.ReadbackTextureToBuffer(*rb.GetNative(), dstLayout, *tex.GetNative(), region);
        cmd.TransitionTexture(tex.GetNative(), RHI::RHIResourceLayout::CopySource, RHI::RHIResourceLayout::ShaderResource);
        if (!cmd.End()) return false;
        RHI::RHICompletionToken tok{};
        if (!cmd.SubmitAsync(tok, device.GetGraphicsQueue()) || !device.WaitForCompletion(tok, 4000u)) return false;

        const void* mapped = rb.Map();
        if (!mapped) return false;
        const auto* src = static_cast<const uint8_t*>(mapped);
        outBytes.resize(static_cast<size_t>(w) * h);
        for (uint32_t y = 0u; y < h; ++y) {
            std::memcpy(outBytes.data() + static_cast<size_t>(y) * w, src + static_cast<size_t>(y) * rowPitch, w);
        }
        rb.Unmap();
        return true;
    }

    struct SampledCustomPixel {
        float Depth = 0.0f;
        uint32_t Stencil = 0u;
    };

    bool SampleCustomDepthAndStencilSRVs(
        RHI::RHIDevice& device,
        const RHI::RHITexture& customDepth,
        const RHI::RHITexture& customStencil,
        std::vector<SampledCustomPixel>& outPixels) {
        if (!customDepth.IsValid() || !customDepth.GetSRV() ||
            !customStencil.IsValid() || !customStencil.GetSRV()) {
            return false;
        }
        const uint32_t w = customDepth.GetWidth();
        const uint32_t h = customDepth.GetHeight();
        if (w == 0u || h == 0u || customStencil.GetWidth() != w || customStencil.GetHeight() != h) {
            return false;
        }

        static constexpr const char* kComputeHLSL = R"(
Texture2D<float> g_CustomDepth   : register(t0, space0);
Texture2D<uint>  g_CustomStencil : register(t1, space0);
struct OutPixel {
    float Depth;
    uint  Stencil;
};
RWStructuredBuffer<OutPixel> g_Out : register(u2, space0);

[numthreads(8, 8, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID) {
    uint w = 0u, h = 0u;
    g_CustomDepth.GetDimensions(w, h);
    if (dtid.x >= w || dtid.y >= h) return;
    uint idx = dtid.y * w + dtid.x;
    OutPixel px;
    px.Depth = g_CustomDepth.Load(int3(int2(dtid.xy), 0));
    px.Stencil = g_CustomStencil.Load(int3(int2(dtid.xy), 0)) & 0xFFu;
    g_Out[idx] = px;
}
)";
        RHI::RHIShaderCompileDesc cDesc{};
        cDesc.Source = kComputeHLSL;
        cDesc.SourcePath = "S19SampleCustomDepth.hlsl";
        cDesc.EntryPoint = "CSMain";
        cDesc.Stage = RHI::RHIShaderStage::Compute;
        cDesc.HLSLVersion = "2021";
        cDesc.ShaderModel = "6_0";
        cDesc.Format = (device.GetCapabilities().ActiveBackend == RHI::RHIType::Vulkan)
            ? RHI::RHIShaderFormat::SPIRV
            : RHI::RHIShaderFormat::DXIL;
        cDesc.EnableVulkanDXLayout = true;
        cDesc.VulkanTargetEnv = "vulkan1.3";
        cDesc.Optimization = true;
        const auto compiled = RHI::RHIShaderCompiler::Get().Compile(cDesc);
        if (!compiled.Success || !compiled.Bytecode.IsValid()) {
            std::cerr << "[FAIL] S19 compute readback compile failed: " << compiled.ErrorMessage << "\n";
            return false;
        }

        nri::DescriptorRangeDesc ranges[3]{};
        ranges[0] = { 0u, 1u, nri::DescriptorType::TEXTURE, nri::StageBits::COMPUTE_SHADER, nri::DescriptorRangeBits::NONE };
        ranges[1] = { 1u, 1u, nri::DescriptorType::TEXTURE, nri::StageBits::COMPUTE_SHADER, nri::DescriptorRangeBits::NONE };
        ranges[2] = { 2u, 1u, nri::DescriptorType::STORAGE_STRUCTURED_BUFFER, nri::StageBits::COMPUTE_SHADER, nri::DescriptorRangeBits::NONE };

        nri::DescriptorSetDesc setDesc{};
        setDesc.registerSpace = 0u;
        setDesc.ranges = ranges;
        setDesc.rangeNum = 3u;

        nri::PipelineLayoutDesc plDesc{};
        plDesc.rootRegisterSpace = 0u;
        plDesc.descriptorSets = &setDesc;
        plDesc.descriptorSetNum = 1u;
        plDesc.shaderStages = nri::StageBits::COMPUTE_SHADER;

        RHI::RHIPipelineLayout layout;
        if (!layout.Init(plDesc)) return false;

        RHI::RHIComputePipelineDesc cpDesc{};
        cpDesc.Layout = &layout;
        cpDesc.ComputeShader = compiled.Bytecode;
        nri::Pipeline* pipe = RHI::RHIPipelineCache::Get().GetOrCreateComputePipeline(cpDesc);
        if (!pipe) return false;

        const uint32_t count = w * h;
        RHI::RHIBuffer gpuOut, hostOut;
        if (!gpuOut.Init(RHI::RHIBufferDesc::Structured(
                count, sizeof(SampledCustomPixel), true, RHI::RHIMemoryLocation::Device, "S19SampleOutGPU"))) {
            return false;
        }
        RHI::RHIBufferDesc hostDesc{};
        hostDesc.Size = static_cast<uint64_t>(count) * sizeof(SampledCustomPixel);
        hostDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
        hostDesc.DebugName = "S19SampleOutHost";
        if (!hostOut.Init(hostDesc)) return false;

        RHI::RHIDescriptorPool pool;
        RHI::RHIDescriptorPoolDesc poolDesc{};
        poolDesc.MaxDescriptorSets = 2u;
        poolDesc.MaxTextures = 4u;
        poolDesc.MaxStorageBuffers = 2u;
        poolDesc.DebugName = "S19SamplePool";
        if (!pool.Init(poolDesc)) return false;

        nri::DescriptorSet* ds = pool.AllocateDescriptorSet(layout, 0u);
        if (!ds) return false;
        const std::array<RHI::RHIDescriptorPool::RHISingleDescriptorRangeUpdate, 3> updates = {{
            { 0u, customDepth.GetSRV() },
            { 1u, customStencil.GetSRV() },
            { 2u, gpuOut.GetUAV() }
        }};
        if (!pool.UpdateSingleDescriptorRanges(ds, updates)) return false;

        const auto queryLayout = [&](const RHI::RHITexture& t, nri::PlaneBits plane) {
            const auto l = device.GetResources().AcquireNative(t.GetNative());
            const auto s = l ? device.GetResources().GetTextureState(l.GetHandle(), 0u, 0u, plane) : std::nullopt;
            return s.has_value() ? FromNRILayout(s->layout) : RHI::RHIResourceLayout::ShaderResource;
        };
        const auto depthCur = queryLayout(customDepth, nri::PlaneBits::DEPTH);
        const auto stencilCur = queryLayout(customStencil, nri::PlaneBits::COLOR);

        RHI::RHICommandBuffer cmd;
        if (!cmd.Init(device.GetGraphicsQueue()) || !cmd.Begin()) return false;
        cmd.KeepAlive(customDepth.AcquireLease());
        cmd.KeepAlive(customStencil.AcquireLease());
        cmd.KeepAlive(gpuOut.AcquireLease());
        cmd.KeepAlive(hostOut.AcquireLease());
        cmd.KeepAlive(pool.AcquireLease());
        cmd.TransitionTexture(customDepth.GetNative(), depthCur, RHI::RHIResourceLayout::ShaderResource);
        cmd.TransitionTexture(customStencil.GetNative(), stencilCur, RHI::RHIResourceLayout::ShaderResource);
        cmd.SetPipelineLayout(nri::BindPoint::COMPUTE, layout);
        cmd.SetPipeline(pipe);
        pool.Bind(cmd.GetNative());
        cmd.SetDescriptorSet(nri::BindPoint::COMPUTE, 0u, ds);
        cmd.Dispatch((w + 7u) / 8u, (h + 7u) / 8u, 1u);
        cmd.TransitionBuffer(gpuOut.GetNative(), RHI::RHIAccess::ShaderResourceStorage, RHI::RHIAccess::CopySource);
        cmd.CopyBuffer(*hostOut.GetNative(), 0ull, *gpuOut.GetNative(), 0ull, hostDesc.Size);
        if (!cmd.End()) return false;

        RHI::RHICompletionToken tok{};
        if (!cmd.SubmitAsync(tok, device.GetGraphicsQueue()) || !device.WaitForCompletion(tok, 4000u)) {
            return false;
        }
        const void* mapped = hostOut.Map();
        if (!mapped) return false;
        outPixels.resize(count);
        std::memcpy(outPixels.data(), mapped, hostDesc.Size);
        hostOut.Unmap();
        return true;
    }

    bool TestCpuCustomDepthAndStencil() {
        std::cout << "[S19_CPU] Running CPU CustomDepth & CustomStencil tests...\n";
        bool ok = true;

        // 1. Default component fields
        {
            MeshInstance3D mesh{};
            SkeletalMeshComponent skel{};
            ok &= Check(!mesh.RenderCustomDepth && mesh.CustomDepthStencilValue == 0u,
                        "MeshInstance3D defaults must disable CustomDepth and zero StencilValue");
            ok &= Check(!skel.RenderCustomDepth && skel.CustomDepthStencilValue == 0u,
                        "SkeletalMeshComponent defaults must disable CustomDepth and zero StencilValue");
        }

        // 2. SceneSerializer YAML roundtrip (omission on untagged, preservation on tagged)
        {
            Scene src;
            auto untaggedMesh = src.CreateEntity("UntaggedMesh");
            untaggedMesh.AddComponent<MeshInstance3D>();
            auto taggedMesh = src.CreateEntity("TaggedMesh");
            auto& tm = taggedMesh.AddComponent<MeshInstance3D>();
            tm.RenderCustomDepth = true;
            tm.CustomDepthStencilValue = 42u;

            auto untaggedSkel = src.CreateEntity("UntaggedSkel");
            untaggedSkel.AddComponent<SkeletalMeshComponent>();
            auto taggedSkel = src.CreateEntity("TaggedSkel");
            auto& ts = taggedSkel.AddComponent<SkeletalMeshComponent>();
            ts.RenderCustomDepth = true;
            ts.CustomDepthStencilValue = 213u;

            const std::string yaml = SceneSerializer(&src).SerializeToString();
            ok &= Check(yaml.find("RenderCustomDepth") != std::string::npos &&
                        yaml.find("CustomDepthStencilValue") != std::string::npos,
                        "Serialized YAML must persist tagged CustomDepth fields");

            // Check that untagged entities do not emit RenderCustomDepth keys inside their YAML blocks
            const size_t taggedMeshPos = yaml.find("TaggedMesh");
            const size_t untaggedSkelPos = yaml.find("UntaggedSkel");
            const size_t taggedSkelPos = yaml.find("TaggedSkel");
            ok &= Check(taggedMeshPos != std::string::npos && untaggedSkelPos != std::string::npos && taggedSkelPos != std::string::npos,
                        "Serialized YAML missing test entities");
            if (untaggedSkelPos != std::string::npos && taggedSkelPos > untaggedSkelPos) {
                const std::string untaggedSkelBlock = yaml.substr(untaggedSkelPos, taggedSkelPos - untaggedSkelPos);
                ok &= Check(untaggedSkelBlock.find("RenderCustomDepth") == std::string::npos &&
                            untaggedSkelBlock.find("CustomDepthStencilValue") == std::string::npos,
                            "Untagged SkeletalMeshComponent must omit CustomDepth YAML keys by default");
            }

            Scene dst;
            ok &= Check(SceneSerializer(&dst).DeserializeFromString(yaml),
                        "SceneSerializer failed deserializing CustomDepth YAML");
            if (auto e = dst.GetEntityByUUID(untaggedMesh.GetUUID()); e && e.HasComponent<MeshInstance3D>()) {
                const auto& c = e.GetComponent<MeshInstance3D>();
                ok &= Check(!c.RenderCustomDepth && c.CustomDepthStencilValue == 0u, "UntaggedMesh YAML mismatch");
            } else {
                ok &= Check(false, "Missing UntaggedMesh after YAML roundtrip");
            }
            if (auto e = dst.GetEntityByUUID(taggedMesh.GetUUID()); e && e.HasComponent<MeshInstance3D>()) {
                const auto& c = e.GetComponent<MeshInstance3D>();
                ok &= Check(c.RenderCustomDepth && c.CustomDepthStencilValue == 42u, "TaggedMesh YAML mismatch");
            } else {
                ok &= Check(false, "Missing TaggedMesh after YAML roundtrip");
            }
            if (auto e = dst.GetEntityByUUID(untaggedSkel.GetUUID()); e && e.HasComponent<SkeletalMeshComponent>()) {
                const auto& c = e.GetComponent<SkeletalMeshComponent>();
                ok &= Check(!c.RenderCustomDepth && c.CustomDepthStencilValue == 0u, "UntaggedSkel YAML mismatch");
            } else {
                ok &= Check(false, "Missing UntaggedSkel after YAML roundtrip");
            }
            if (auto e = dst.GetEntityByUUID(taggedSkel.GetUUID()); e && e.HasComponent<SkeletalMeshComponent>()) {
                const auto& c = e.GetComponent<SkeletalMeshComponent>();
                ok &= Check(c.RenderCustomDepth && c.CustomDepthStencilValue == 213u, "TaggedSkel YAML mismatch");
            } else {
                ok &= Check(false, "Missing TaggedSkel after YAML roundtrip");
            }
        }

        // 3. SceneExtraction propagation & 0..255 clamping
        {
            Scene sc;
            auto e = sc.CreateEntity("ClampedMesh");
            auto& mc = e.AddComponent<MeshInstance3D>();
            mc.AssetPath = "builtin://Cube";
            mc.RenderCustomDepth = true;
            mc.CustomDepthStencilValue = 999u;
            const RenderWorld rw = ExtractRenderWorld(sc);
            ok &= Check(rw.Meshes.size() == 1u, "ExtractRenderWorld expected 1 mesh");
            if (!rw.Meshes.empty()) {
                ok &= Check(rw.Meshes[0].RenderCustomDepth && rw.Meshes[0].CustomDepthStencilValue == 255u,
                            "ExtractRenderWorld must propagate RenderCustomDepth and clamp stencil to 255");
            }
        }

        // 4. RHITexture R8_UINT helpers
        {
            ok &= Check(RHI::ComputeTextureRowPitchBytes(RHI::RHITextureFormat::R8_UINT, 128u) == 128u,
                        "R8_UINT row pitch mismatch");
            ok &= Check(RHI::ComputeTextureSliceSizeBytes(RHI::RHITextureFormat::R8_UINT, 128u, 64u) == 8192ull,
                        "R8_UINT slice size mismatch");
            ok &= Check(RHI::FromNRIFormat(RHI::ToNRIFormat(RHI::RHITextureFormat::R8_UINT)) == RHI::RHITextureFormat::R8_UINT,
                        "R8_UINT NRI format roundtrip mismatch");
        }

        // 5. CustomDepthPass.hlsl DXIL + SPIR-V compilation across all entrypoints
        {
            JobSystem::Init();
            const std::filesystem::path shaderDir = std::filesystem::path(KITE_SOURCE_DIR) / "Engine" / "Resources" / "Shaders";
            RHI::RHIShaderLibrary::Get().SetShaderRootDirectory(shaderDir.string());
            if (Check(RHI::RHIShaderCompiler::Get().Init(), "RHIShaderCompiler::Init failed")) {
                RHI::LoadedShaderSource loaded{};
                std::string loadErr;
                ok &= Check(RHI::RHIShaderLibrary::Get().LoadShader("CustomDepthPass.hlsl", loaded, &loadErr),
                            "Failed loading CustomDepthPass.hlsl: " + loadErr);
                if (!loaded.Source.empty()) {
                    const auto compileEntry = [&](const char* entry, RHI::RHIShaderStage stage, RHI::RHIShaderFormat fmt, const char* fmtName) {
                        RHI::RHIShaderCompileDesc d{};
                        d.Source = loaded.Source;
                        d.SourcePath = loaded.VirtualPath;
                        d.IncludeDirs = loaded.IncludeDirs;
                        d.EntryPoint = entry;
                        d.Stage = stage;
                        d.HLSLVersion = "2021";
                        d.ShaderModel = "6_0";
                        d.Format = fmt;
                        d.EnableVulkanDXLayout = true;
                        d.VulkanTargetEnv = "vulkan1.3";
                        d.Optimization = true;
                        const auto res = RHI::RHIShaderCompiler::Get().Compile(d);
                        return Check(res.Success && res.Bytecode.IsValid(),
                                     std::string("CustomDepthPass.hlsl ") + entry + " [" + fmtName + "] compile failed: " + res.ErrorMessage);
                    };
                    ok &= compileEntry("VSMain", RHI::RHIShaderStage::Vertex, RHI::RHIShaderFormat::DXIL, "DXIL");
                    ok &= compileEntry("VSMainSkinned", RHI::RHIShaderStage::Vertex, RHI::RHIShaderFormat::DXIL, "DXIL");
                    ok &= compileEntry("PSMain", RHI::RHIShaderStage::Fragment, RHI::RHIShaderFormat::DXIL, "DXIL");
                    ok &= compileEntry("VSMain", RHI::RHIShaderStage::Vertex, RHI::RHIShaderFormat::SPIRV, "SPIR-V");
                    ok &= compileEntry("VSMainSkinned", RHI::RHIShaderStage::Vertex, RHI::RHIShaderFormat::SPIRV, "SPIR-V");
                    ok &= compileEntry("PSMain", RHI::RHIShaderStage::Fragment, RHI::RHIShaderFormat::SPIRV, "SPIR-V");
                }
                RHI::RHIShaderCompiler::Get().Shutdown();
            }
            if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) {
                JobSystem::Shutdown();
            }
        }

        std::cout << (ok ? "[PASS] TestCpuCustomDepthAndStencil\n" : "[FAIL] TestCpuCustomDepthAndStencil\n");
        return ok;
    }

    void CleanupGpuSubsystems() {
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool TestGpuCustomDepthAndStencil(
        RHI::RHIType backend,
        const char* tag,
        bool enableValidation,
        std::vector<uint8_t>* outHeroStencil) {
        std::cout << "[S19_GPU] Starting " << tag << "\n";
        auto& device = RHI::RHIDevice::Get();
        RHI::RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = backend;
        devDesc.AllowFallback = false;
        devDesc.Headless = true;
        devDesc.EnableValidation = enableValidation;
        if (!device.Init(devDesc)) {
            std::cerr << "[WARN] Headless " << tag << " unavailable; skipping\n";
            return true;
        }
        JobSystem::Init();
        const std::filesystem::path shaderDir = std::filesystem::path(KITE_SOURCE_DIR) / "Engine" / "Resources" / "Shaders";
        RHI::RHIShaderLibrary::Get().SetShaderRootDirectory(shaderDir.string());
        if (!Check(RHI::RHIShaderCompiler::Get().Init(), std::string(tag) + ": RHIShaderCompiler::Init failed")) {
            CleanupGpuSubsystems();
            return false;
        }
        const uint64_t valBefore = RHI::GetRHIValidationErrorCount();
        bool ok = true;

        auto& svc = RenderService::Get();
        if (!Check(svc.Init(), std::string(tag) + ": RenderService::Init failed")) {
            CleanupGpuSubsystems();
            return false;
        }

        constexpr uint32_t kW = 256u, kH = 256u;
        RHI::RHITexture colTex, depTex;
        auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S19Col");
        colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
        ok &= Check(colTex.Init(colDesc) &&
                    depTex.Init(RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S19Dep")),
                    std::string(tag) + ": RenderTarget init failed");

        auto quadBg = CreateFrontQuadMesh(6.0f, 6.0f, "S19BgQuad");
        auto quadBack = CreateFrontQuadMesh(1.8f, 1.8f, "S19BackQuad");
        auto quadFront = CreateFrontQuadMesh(0.7f, 0.7f, "S19FrontQuad");
        auto quadNanite = CreateFrontQuadMesh(0.55f, 0.55f, "S19NaniteQuad");
        auto skinnedBox = CreateSkinnedBox(0.50f);
        ok &= Check(quadBg && quadBack && quadFront && quadNanite && skinnedBox,
                    std::string(tag) + ": Geometry init failed");

        PerspectiveCamera cam;
        cam.SetPerspective(45.0f, 1.0f, 0.1f, 50.0f);
        cam.SetPosition({ 0.0f, 0.0f, 4.0f });

        auto addStatic = [&](RenderWorld& w,
                             uint32_t entityId,
                             const std::shared_ptr<RHI::RHIMesh>& mesh,
                             const glm::vec3& pos,
                             bool renderCustomDepth,
                             uint32_t stencilVal,
                             bool markNanite) {
            const uint32_t meshIdx = static_cast<uint32_t>(w.MeshTable.size());
            RenderMeshRecord rec{};
            rec.NativeMesh = mesh;
            rec.NativeView = mesh->CaptureView();
            if (markNanite) {
                rec.OptionalMeshlets = std::make_shared<StaticMeshletData>();
            }
            w.MeshTable.push_back(std::move(rec));

            const uint32_t matIdx = static_cast<uint32_t>(w.MaterialTable.size());
            RenderMaterialRecord matRec{};
            RHI::RHIMaterialDesc md{};
            md.SurfaceType = SurfaceType::Opaque;
            md.MaterialShadingModel = MaterialShadingModel::DefaultLit;
            md.BaseColor = glm::vec4(0.6f, 0.6f, 0.6f, 1.0f);
            matRec.RHIMaterialAsset = std::make_shared<RHI::RHIMaterial>(md);
            w.MaterialTable.push_back(std::move(matRec));

            RenderMeshInstance inst{};
            inst.EntityID = entityId;
            inst.WorldTransform = glm::translate(glm::mat4(1.0f), pos);
            inst.MeshIndex = meshIdx;
            inst.MaterialIndex = matIdx;
            inst.CastsShadows = false;
            inst.RenderCustomDepth = renderCustomDepth;
            inst.CustomDepthStencilValue = stencilVal;
            w.Meshes.push_back(inst);
        };

        auto baseSettings = [&]() {
            SceneRenderSettings s = TestSupport::MakeMinimalRenderSettings();
            s.EnableShadows = false;
            s.EnableVirtualShadowMaps = false;
            s.EnableTAA = false;
            s.EnableSkybox = false;
            s.EnableVolumetricFog = false;
            s.EnableToneMapping = true;
            s.ToneMappingMode = 3;
            s.GeometryRouteMode = GeometryVisibilityMode::VisibilityIndexed;
            return s;
        };

        auto* renderer = svc.GetSceneRendererForTest();
        uint64_t frameNum = 10ull;

        // ---------------------------------------------------------------------
        // GPU Test 1: [CUSTOM_DEPTH_UNTAGGED_ZERO_ALLOC]
        // ---------------------------------------------------------------------
        {
            RenderWorld w;
            addStatic(w, 1u, quadBg, { 0.0f, 0.0f, -4.0f }, false, 0u, false);
            addStatic(w, 2u, quadBack, { 0.0f, 0.0f, -1.5f }, false, 77u, false);

            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = baseSettings();
            req.ColorTarget = &colTex;
            req.DepthTarget = &depTex;
            req.ViewInstanceKey = 0x531901ull;

            bool rendered = true;
            for (uint32_t i = 0u; i < 2u; ++i) {
                req.CameraCut = (i == 0u);
                req.ProfilerFrameIndex = frameNum++;
                rendered &= svc.RenderView(w, req).Success;
            }
            rendered &= device.WaitIdle(15000u);

            const auto stats = renderer->GetLastCustomDepthStats();
            const bool noTextures = (renderer->GetLastCustomDepthTexture() == nullptr) &&
                                    (renderer->GetLastCustomStencilTexture() == nullptr);
            renderer->RetireView(0x531901ull);

            std::cout << "[CUSTOM_DEPTH_UNTAGGED_ZERO_ALLOC] " << tag
                      << " active=" << (stats.Active ? 1 : 0)
                      << " allocBytes=" << stats.AllocatedBytes
                      << " noTextures=" << (noTextures ? 1 : 0) << "\n";

            ok &= Check(rendered && noTextures && !stats.Active &&
                        stats.AllocatedBytes == 0ull &&
                        stats.TaggedMeshDraws == 0u &&
                        stats.NaniteIndexedDraws == 0u &&
                        stats.SkinnedDraws == 0u,
                        std::string(tag) + ": Untagged scene must allocate 0 CustomDepth bytes and keep pass inactive");
        }

        // ---------------------------------------------------------------------
        // GPU Test 2: [CUSTOM_DEPTH_TAGGED_OVERLAP_NANITE_SKINNED]
        // ---------------------------------------------------------------------
        {
            RenderWorld w;
            addStatic(w, 10u, quadBg, { 0.0f, 0.0f, -4.0f }, false, 0u, false);
            addStatic(w, 11u, quadBack, { 0.0f, 0.0f, -1.5f }, true, 42u, false);
            addStatic(w, 12u, quadFront, { 0.9f, 0.0f, -0.2f }, true, 255u, false);
            addStatic(w, 13u, quadNanite, { -0.9f, 0.9f, 0.2f }, true, 200u, true);

            RenderSkinInstance skin{};
            skin.EntityID = 14u;
            skin.StableUUID = 531914ull;
            skin.NativeMesh = skinnedBox;
            skin.NativeView = skinnedBox->CaptureView();
            skin.WorldTransform = glm::translate(glm::mat4(1.0f), { -0.9f, -0.9f, 0.2f });
            skin.PrevWorldTransform = skin.WorldTransform;
            skin.Visible = true;
            skin.CastsShadows = false;
            skin.ActiveBoneCount = 1u;
            skin.BoneMatrices = { glm::mat4(1.0f) };
            skin.RenderCustomDepth = true;
            skin.CustomDepthStencilValue = 77u;
            RenderMaterialData sm{};
            RHI::RHIMaterialDesc md{};
            md.SurfaceType = SurfaceType::Opaque;
            sm.RHIMaterialAsset = std::make_shared<RHI::RHIMaterial>(md);
            skin.SubmeshMaterials = { sm };
            w.Skins.push_back(std::move(skin));

            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = baseSettings();
            req.ColorTarget = &colTex;
            req.DepthTarget = &depTex;
            req.ViewInstanceKey = 0x531902ull;

            bool rendered = true;
            for (uint32_t i = 0u; i < 2u; ++i) {
                req.CameraCut = (i == 0u);
                req.ProfilerFrameIndex = frameNum++;
                rendered &= svc.RenderView(w, req).Success;
            }
            rendered &= device.WaitIdle(15000u);

            const auto stats = renderer->GetLastCustomDepthStats();
            const RHI::RHITexture* cdTex = renderer->GetLastCustomDepthTexture();
            const RHI::RHITexture* csTex = renderer->GetLastCustomStencilTexture();
            ok &= Check(rendered && stats.Active &&
                        stats.AllocatedBytes == static_cast<uint64_t>(kW) * kH * 5ull &&
                        stats.TaggedMeshDraws >= 3u &&
                        stats.NaniteIndexedDraws >= 1u &&
                        stats.SkinnedDraws >= 1u &&
                        cdTex != nullptr && csTex != nullptr,
                        std::string(tag) + ": Tagged CustomDepth render or telemetry mismatch");

            std::vector<uint8_t> rawStencil;
            std::vector<SampledCustomPixel> sampled;
            if (cdTex && csTex) {
                ok &= Check(ReadbackR8UintTexture(device, *csTex, rawStencil),
                            std::string(tag) + ": ReadbackR8UintTexture failed");
                ok &= Check(SampleCustomDepthAndStencilSRVs(device, *cdTex, *csTex, sampled),
                            std::string(tag) + ": SampleCustomDepthAndStencilSRVs failed");
            }
            renderer->RetireView(0x531902ull);

            if (rawStencil.size() == static_cast<size_t>(kW) * kH &&
                sampled.size() == static_cast<size_t>(kW) * kH) {
                uint32_t directMatches = 0u;
                for (size_t i = 0u; i < rawStencil.size(); ++i) {
                    if (rawStencil[i] == sampled[i].Stencil) {
                        ++directMatches;
                    }
                }
                ok &= Check(directMatches == rawStencil.size(),
                            std::string(tag) + ": Direct R8_UINT readback and SRV sample diverged");

                auto pxAt = [&](uint32_t x, uint32_t y) { return sampled[static_cast<size_t>(y) * kW + x]; };
                const auto untaggedCorner = pxAt(240u, 16u);
                const auto backSample = pxAt(95u, 128u);
                const auto overlapSample = pxAt(180u, 128u);
                const auto naniteSample = pxAt(55u, 55u);
                const auto skinnedSample = pxAt(55u, 195u);

                std::cout << "[CUSTOM_DEPTH_SAMPLES] " << tag
                          << " bg=(" << untaggedCorner.Stencil << "," << std::fixed << std::setprecision(4) << untaggedCorner.Depth << ")"
                          << " back=(" << backSample.Stencil << "," << backSample.Depth << ")"
                          << " overlap=(" << overlapSample.Stencil << "," << overlapSample.Depth << ")"
                          << " nanite=(" << naniteSample.Stencil << "," << naniteSample.Depth << ")"
                          << " skinned=(" << skinnedSample.Stencil << "," << skinnedSample.Depth << ")\n";

                ok &= Check(untaggedCorner.Stencil == 0u && untaggedCorner.Depth == 0.0f,
                            std::string(tag) + ": Untagged background must keep stencil=0 depth=0.0");
                ok &= Check(backSample.Stencil == 42u && backSample.Depth > 0.0f,
                            std::string(tag) + ": Back tagged quad expected stencil=42");
                ok &= Check(overlapSample.Stencil == 255u && overlapSample.Depth > backSample.Depth,
                            std::string(tag) + ": Reverse-Z overlap expected front stencil=255 and greater depth");
                ok &= Check(naniteSample.Stencil == 200u && naniteSample.Depth > overlapSample.Depth,
                            std::string(tag) + ": Nanite indexed LOD expected stencil=200");
                ok &= Check(skinnedSample.Stencil == 77u && skinnedSample.Depth > 0.0f,
                            std::string(tag) + ": Skinned box expected stencil=77");

                if (outHeroStencil) {
                    *outHeroStencil = std::move(rawStencil);
                }
            }
        }

        // ---------------------------------------------------------------------
        // GPU Test 3: [CUSTOM_DEPTH_50_PRIMS_M54_ALIAS_BUDGET]
        // ---------------------------------------------------------------------
        {
            RenderWorld w;
            addStatic(w, 100u, quadBg, { 0.0f, 0.0f, -4.0f }, false, 0u, false);
            for (uint32_t i = 0u; i < 50u; ++i) {
                const float col = static_cast<float>(i % 10u) - 4.5f;
                const float row = static_cast<float>(i / 10u) - 2.0f;
                addStatic(w, 200u + i, quadFront, { col * 0.25f, row * 0.25f, -0.5f - static_cast<float>(i) * 0.01f },
                          true, 1u + (i % 250u), (i % 5u) == 0u);
            }

            SceneRenderSettings s = baseSettings();
            s.EnableBloom = true; // Exercise M54 transient aliasing alongside CustomDepth + CustomStencil
            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = s;
            req.ColorTarget = &colTex;
            req.DepthTarget = &depTex;
            req.ViewInstanceKey = 0x531903ull;

            bool rendered = true;
            double totalCpuMs = 0.0;
            constexpr uint32_t kFrames = 8u;
            CustomDepthFrameStats lastStats{};
            for (uint32_t i = 0u; i < kFrames; ++i) {
                req.CameraCut = (i == 0u);
                req.ProfilerFrameIndex = frameNum++;
                rendered &= svc.RenderView(w, req).Success;
                lastStats = renderer->GetLastCustomDepthStats();
                totalCpuMs += lastStats.PassCpuMs;
            }
            rendered &= device.WaitIdle(15000u);
            renderer->RetireView(0x531903ull);

            const double avgCpuMs = totalCpuMs / static_cast<double>(kFrames);
            const double limitMs = enableValidation ? 4.0 : 2.0;
            std::cout << "[CUSTOM_DEPTH_50_PRIMS_BUDGET] " << tag
                      << " validation=" << (enableValidation ? "on" : "off")
                      << " draws=" << lastStats.TaggedMeshDraws
                      << " allocBytes=" << lastStats.AllocatedBytes
                      << " avgCpuMs=" << std::fixed << std::setprecision(3) << avgCpuMs
                      << " (limit<=" << limitMs << " ms)\n";

            ok &= Check(rendered && lastStats.Active &&
                        lastStats.TaggedMeshDraws >= 50u &&
                        lastStats.NaniteIndexedDraws >= 10u &&
                        lastStats.AllocatedBytes > 0ull &&
                        avgCpuMs <= limitMs,
                        std::string(tag) + ": 50-primitive CustomDepth budget or telemetry check failed");
        }

        colTex.Shutdown();
        depTex.Shutdown();
        ok &= Check(device.WaitIdle(15000u), std::string(tag) + ": Final WaitIdle failed");
        ok &= Check(RHI::GetRHIValidationErrorCount() == valBefore,
                    std::string(tag) + ": NRI validation errors detected");
        svc.Shutdown();
        CleanupGpuSubsystems();
        std::cout << (ok ? "[PASS] TestGpuCustomDepthAndStencil(" : "[FAIL] TestGpuCustomDepthAndStencil(") << tag << ")\n";
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    bool runCpu = true;
    bool runGpu = true;
    bool enableValidation = true;
    bool runD3D12 = true;
    bool runVulkan = true;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--cpu-only") runGpu = false;
        else if (arg == "--gpu") runCpu = false;
        else if (arg == "--no-validation") enableValidation = false;
        else if (arg == "--backend" && (i + 1) < argc) {
            const std::string_view be(argv[++i]);
            runD3D12 = (be == "d3d12");
            runVulkan = (be == "vulkan");
        }
    }

    bool ok = true;
    if (runCpu) {
        ok &= Check(TestCpuCustomDepthAndStencil(), "TestCpuCustomDepthAndStencil");
    }
    if (runGpu) {
        std::vector<uint8_t> d3dStencil, vkStencil;
        if (runD3D12) {
            ok &= Check(TestGpuCustomDepthAndStencil(
                            RHI::RHIType::Direct3D12, "D3D12", enableValidation, &d3dStencil),
                        "TestGpuCustomDepthAndStencil(D3D12)");
        }
        if (runVulkan) {
            ok &= Check(TestGpuCustomDepthAndStencil(
                            RHI::RHIType::Vulkan, "Vulkan", enableValidation, &vkStencil),
                        "TestGpuCustomDepthAndStencil(Vulkan)");
        }
        if (runD3D12 && runVulkan && !d3dStencil.empty() && !vkStencil.empty() &&
            d3dStencil.size() == vkStencil.size()) {
            size_t mismatches = 0u;
            for (size_t i = 0u; i < d3dStencil.size(); ++i) {
                if (d3dStencil[i] != vkStencil[i]) {
                    ++mismatches;
                }
            }
            std::cout << "[S19_STENCIL_CROSS_BACKEND] totalPixels=" << d3dStencil.size()
                      << " mismatches=" << mismatches << "\n";
            ok &= Check(mismatches == 0u,
                        "D3D12 vs Vulkan CustomStencil readback must match bit-exact across all pixels");
        }
    }
    return ok ? 0 : 1;
}
