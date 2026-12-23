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

#include <Kite/AssetLinter.hpp>
#include <Kite/Components.hpp>
#include <Kite/CookGraph.hpp>
#include <Kite/CustomShaderInterface.hpp>
#include <Kite/Entity.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/MaterialPostProcessDomain.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/PostProcessVolumeComponent.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/SceneSerializer.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDescriptorPool.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIDiagnostics.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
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

    MaterialGraphNode MakeConstFloat(uint64_t id, float v) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "Constant";
        n.Properties.push_back({ "value", MaterialValue{ MaterialValueType::Float, { v } }, {} });
        n.Outputs.push_back({ "value", MaterialValueType::Float, std::nullopt });
        return n;
    }

    MaterialGraphNode MakeConstFloat3(uint64_t id, float r, float g, float b) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "Constant";
        n.Properties.push_back({ "value", MaterialValue{ MaterialValueType::Float3, { r, g, b } }, {} });
        n.Outputs.push_back({ "value", MaterialValue{ MaterialValueType::Float3, {} }.Type, std::nullopt });
        return n;
    }

    MaterialGraphNode MakeSceneTextureNode(uint64_t id,
                                           std::string_view slotName,
                                           std::string_view fallback = "Error",
                                           bool filtered = true) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "SceneTexture";
        n.Properties.push_back({ "texture", std::string(slotName), {} });
        n.Properties.push_back({ "fallback", std::string(fallback), {} });
        n.Properties.push_back({ "filtered", filtered, {} });
        n.Outputs.push_back({ "Color", MaterialValueType::Float4, std::nullopt });
        n.Outputs.push_back({ "RGB", MaterialValueType::Float3, std::nullopt });
        n.Outputs.push_back({ "R", MaterialValueType::Float, std::nullopt });
        n.Outputs.push_back({ "Size", MaterialValueType::Float2, std::nullopt });
        n.Outputs.push_back({ "InvSize", MaterialValueType::Float2, std::nullopt });
        return n;
    }

    MaterialGraphDocument MakePostProcessBeforeTranslucencyBaseColorTintGraph() {
        auto doc = MaterialGraph::Create("PP_BeforeTranslucency_BaseColor");
        doc.Domain = "PostProcess";
        doc.PostProcess.Location = "BeforeTranslucency";
        doc.PostProcess.Priority = 0;

        doc.Nodes.push_back(MakeSceneTextureNode(2, "BaseColor", "Error", true));
        doc.Nodes.push_back(MakeConstFloat3(3, 0.1f, 0.25f, 0.85f));
        MaterialGraphNode lerpN{};
        lerpN.ID = 4;
        lerpN.Type = "Lerp";
        lerpN.Inputs.push_back({ "a", MaterialValueType::Float3, std::nullopt, {} });
        lerpN.Inputs.push_back({ "b", MaterialValueType::Float3, std::nullopt, {} });
        lerpN.Inputs.push_back({ "alpha", MaterialValueType::Float, MaterialValue{ MaterialValueType::Float, { 0.8f } }, {} });
        lerpN.Outputs.push_back({ "result", MaterialValueType::Float3, std::nullopt });
        doc.Nodes.push_back(std::move(lerpN));

        doc.Connections.push_back({ { 2, "RGB" }, { 4, "a" } });
        doc.Connections.push_back({ { 3, "value" }, { 4, "b" } });
        doc.Connections.push_back({ { 4, "result" }, { 1, "Emission" } });
        return doc;
    }

    MaterialGraphDocument MakePostProcessBeforeBloomStencilRedGraph() {
        auto doc = MaterialGraph::Create("PP_BeforeBloom_StencilRed");
        doc.Domain = "PostProcess";
        doc.PostProcess.Location = "BeforeBloom";
        doc.PostProcess.Priority = 0;

        doc.Nodes.push_back(MakeSceneTextureNode(2, "PostProcessInput0", "Error", true));
        doc.Nodes.push_back(MakeSceneTextureNode(3, "CustomStencil", "Constant", false));
        doc.Nodes.push_back(MakeConstFloat3(5, 0.98f, 0.04f, 0.04f));

        MaterialGraphNode stepN{};
        stepN.ID = 6;
        stepN.Type = "Step";
        stepN.Inputs.push_back({ "edge", MaterialValueType::Float, MaterialValue{ MaterialValueType::Float, { 6.5f } }, {} });
        stepN.Inputs.push_back({ "x", MaterialValueType::Float, std::nullopt, {} });
        stepN.Outputs.push_back({ "result", MaterialValueType::Float, std::nullopt });
        doc.Nodes.push_back(std::move(stepN));

        MaterialGraphNode lerpN{};
        lerpN.ID = 7;
        lerpN.Type = "Lerp";
        lerpN.Inputs.push_back({ "a", MaterialValueType::Float3, std::nullopt, {} });
        lerpN.Inputs.push_back({ "b", MaterialValueType::Float3, std::nullopt, {} });
        lerpN.Inputs.push_back({ "alpha", MaterialValueType::Float, std::nullopt, {} });
        lerpN.Outputs.push_back({ "result", MaterialValueType::Float3, std::nullopt });
        doc.Nodes.push_back(std::move(lerpN));

        doc.Connections.push_back({ { 3, "R" }, { 6, "x" } });
        doc.Connections.push_back({ { 2, "RGB" }, { 7, "a" } });
        doc.Connections.push_back({ { 5, "value" }, { 7, "b" } });
        doc.Connections.push_back({ { 6, "result" }, { 7, "alpha" } });
        doc.Connections.push_back({ { 7, "result" }, { 1, "Emission" } });
        return doc;
    }

    MaterialGraphDocument MakePostProcessReplacingTonemapperGraph() {
        auto doc = MaterialGraph::Create("PP_ReplacingTonemapper");
        doc.Domain = "PostProcess";
        doc.PostProcess.Location = "ReplacingTonemapper";
        doc.PostProcess.Priority = 0;

        doc.Nodes.push_back(MakeSceneTextureNode(2, "PostProcessInput0", "Error", true));
        doc.Nodes.push_back(MakeConstFloat3(3, 0.12f, 0.88f, 0.24f));

        MaterialGraphNode lerpN{};
        lerpN.ID = 4;
        lerpN.Type = "Lerp";
        lerpN.Inputs.push_back({ "a", MaterialValueType::Float3, std::nullopt, {} });
        lerpN.Inputs.push_back({ "b", MaterialValueType::Float3, std::nullopt, {} });
        lerpN.Inputs.push_back({ "alpha", MaterialValueType::Float, MaterialValue{ MaterialValueType::Float, { 0.85f } }, {} });
        lerpN.Outputs.push_back({ "result", MaterialValueType::Float3, std::nullopt });
        doc.Nodes.push_back(std::move(lerpN));

        doc.Connections.push_back({ { 2, "RGB" }, { 4, "a" } });
        doc.Connections.push_back({ { 3, "value" }, { 4, "b" } });
        doc.Connections.push_back({ { 4, "result" }, { 1, "Emission" } });
        return doc;
    }

    MaterialGraphDocument MakePostProcessAfterTonemappingInvertGraph() {
        auto doc = MaterialGraph::Create("PP_AfterTonemapping_Invert");
        doc.Domain = "PostProcess";
        doc.PostProcess.Location = "AfterTonemapping";
        doc.PostProcess.Priority = 0;

        doc.Nodes.push_back(MakeSceneTextureNode(2, "PostProcessInput0", "Error", true));
        doc.Nodes.push_back(MakeConstFloat3(3, 1.0f, 1.0f, 1.0f));

        MaterialGraphNode subN{};
        subN.ID = 4;
        subN.Type = "Subtract";
        subN.Inputs.push_back({ "a", MaterialValueType::Float3, std::nullopt, {} });
        subN.Inputs.push_back({ "b", MaterialValueType::Float3, std::nullopt, {} });
        subN.Outputs.push_back({ "result", MaterialValueType::Float3, std::nullopt });
        doc.Nodes.push_back(std::move(subN));

        doc.Connections.push_back({ { 3, "value" }, { 4, "a" } });
        doc.Connections.push_back({ { 2, "RGB" }, { 4, "b" } });
        doc.Connections.push_back({ { 4, "result" }, { 1, "Emission" } });
        return doc;
    }

    MaterialGraphDocument MakePostProcessSolidBlueGraph() {
        auto doc = MaterialGraph::Create("PP_AfterTonemapping_BlueTint");
        doc.Domain = "PostProcess";
        doc.PostProcess.Location = "AfterTonemapping";
        doc.PostProcess.Priority = 5;

        doc.Nodes.push_back(MakeConstFloat3(2, 0.0f, 0.0f, 1.0f));
        doc.Connections.push_back({ { 2, "value" }, { 1, "Emission" } });
        return doc;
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

    bool ReadbackColorTextureRGBA8(RHI::RHITexture& tex, std::vector<glm::vec4>& outPixels) {
        auto& device = RHI::RHIDevice::Get();
        const uint32_t w = tex.GetWidth();
        const uint32_t h = tex.GetHeight();
        if (w == 0u || h == 0u || !tex.IsValid() || !tex.GetSRV()) return false;

        const char* hlsl = R"(
Texture2D<float4> u_Src : register(t0, space0);
RWStructuredBuffer<float4> g_Out : register(u1, space0);
[numthreads(8, 8, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID) {
    uint w, h;
    u_Src.GetDimensions(w, h);
    if (dtid.x >= w || dtid.y >= h) return;
    g_Out[dtid.y * w + dtid.x] = u_Src.Load(int3(dtid.xy, 0));
}
)";
        RHI::RHIShaderCompileDesc sdesc{};
        sdesc.Source = hlsl;
        sdesc.SourcePath = "pp_readback_rgba8.hlsl";
        sdesc.Stage = RHI::RHIShaderStage::Compute;
        sdesc.EntryPoint = "CSMain";
        sdesc.ShaderModel = "6_0";
        sdesc.HLSLVersion = "2021";
        sdesc.Format = (device.GetCapabilities().ActiveBackend == RHI::RHIType::Vulkan)
            ? RHI::RHIShaderFormat::SPIRV
            : RHI::RHIShaderFormat::DXIL;
        const auto compiled = RHI::RHIShaderCompiler::Get().Compile(sdesc);
        if (!compiled.Success || !compiled.Bytecode.IsValid()) return false;

        nri::DescriptorRangeDesc ranges[2]{};
        ranges[0] = { 0u, 1u, nri::DescriptorType::TEXTURE, nri::StageBits::COMPUTE_SHADER, nri::DescriptorRangeBits::NONE };
        ranges[1] = { 1u, 1u, nri::DescriptorType::STORAGE_STRUCTURED_BUFFER, nri::StageBits::COMPUTE_SHADER, nri::DescriptorRangeBits::NONE };
        nri::DescriptorSetDesc setDesc{};
        setDesc.registerSpace = 0u;
        setDesc.ranges = ranges;
        setDesc.rangeNum = 2u;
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
                count, sizeof(glm::vec4), true, RHI::RHIMemoryLocation::Device, "PPReadbackGPU"))) {
            return false;
        }
        RHI::RHIBufferDesc hostDesc{};
        hostDesc.Size = static_cast<uint64_t>(count) * sizeof(glm::vec4);
        hostDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
        hostDesc.DebugName = "PPReadbackHost";
        if (!hostOut.Init(hostDesc)) return false;

        RHI::RHIDescriptorPool pool;
        RHI::RHIDescriptorPoolDesc poolDesc{};
        poolDesc.MaxDescriptorSets = 2u;
        poolDesc.MaxTextures = 2u;
        poolDesc.MaxStorageStructuredBuffers = 2u;
        poolDesc.DebugName = "PPReadbackPool";
        if (!pool.Init(poolDesc)) return false;

        nri::DescriptorSet* ds = pool.AllocateDescriptorSet(layout, 0u);
        if (!ds) return false;
        const std::array<RHI::RHIDescriptorPool::RHISingleDescriptorRangeUpdate, 2> updates = {{
            { 0u, tex.GetSRV() },
            { 1u, gpuOut.GetUAV() }
        }};
        if (!pool.UpdateSingleDescriptorRanges(ds, updates)) return false;

        const auto lease = device.GetResources().AcquireNative(tex.GetNative());
        const auto curState = lease ? device.GetResources().GetTextureState(lease.GetHandle(), 0u, 0u, nri::PlaneBits::COLOR) : std::nullopt;
        const auto curLayout = curState.has_value() ? FromNRILayout(curState->layout) : RHI::RHIResourceLayout::ShaderResource;

        RHI::RHICommandBuffer cmd;
        if (!cmd.Init(device.GetGraphicsQueue()) || !cmd.Begin()) return false;
        cmd.KeepAlive(tex.AcquireLease());
        cmd.KeepAlive(gpuOut.AcquireLease());
        cmd.KeepAlive(hostOut.AcquireLease());
        cmd.KeepAlive(pool.AcquireLease());
        cmd.TransitionTexture(tex.GetNative(), curLayout, RHI::RHIResourceLayout::ShaderResource);
        cmd.SetPipelineLayout(nri::BindPoint::COMPUTE, layout);
        cmd.SetPipeline(pipe);
        pool.Bind(cmd.GetNative());
        cmd.SetDescriptorSet(nri::BindPoint::COMPUTE, 0u, ds);
        cmd.Dispatch((w + 7u) / 8u, (h + 7u) / 8u, 1u);
        cmd.TransitionBuffer(gpuOut.GetNative(), RHI::RHIAccess::ShaderResourceStorage, RHI::RHIAccess::CopySource);
        cmd.CopyBuffer(*hostOut.GetNative(), 0ull, *gpuOut.GetNative(), 0ull, hostDesc.Size);
        if (!cmd.End()) return false;

        RHI::RHICompletionToken tok{};
        if (!cmd.SubmitAsync(tok, device.GetGraphicsQueue()) || !device.WaitForCompletion(tok, 4000u)) return false;
        const void* mapped = hostOut.Map();
        if (!mapped) return false;
        outPixels.resize(count);
        std::memcpy(outPixels.data(), mapped, hostDesc.Size);
        hostOut.Unmap();
        return true;
    }

    std::shared_ptr<RHI::RHIMesh> CreateFrontQuadMesh(float halfW, float halfH, const char* name) {
        std::vector<RHI::RHIVertex3D> verts(4u);
        const glm::vec3 n(0.0f, 0.0f, 1.0f);
        const glm::vec4 t(1.0f, 0.0f, 0.0f, 1.0f);
        const glm::vec4 c(1.0f, 1.0f, 1.0f, 1.0f);
        verts[0] = { { -halfW, -halfH, 0.0f }, n, t, { 0.0f, 1.0f }, c };
        verts[1] = { {  halfW, -halfH, 0.0f }, n, t, { 1.0f, 1.0f }, c };
        verts[2] = { {  halfW,  halfH, 0.0f }, n, t, { 1.0f, 0.0f }, c };
        verts[3] = { { -halfW,  halfH, 0.0f }, n, t, { 0.0f, 0.0f }, c };
        std::vector<uint32_t> indices = { 0u, 1u, 2u, 0u, 2u, 3u };
        auto mesh = std::make_shared<RHI::RHIMesh>();
        if (!mesh->Init(verts, indices, name)) return nullptr;
        return mesh;
    }

    bool TestCpuPostProcessDomain() {
        std::cout << "[S20_CPU] Running CPU PostProcess Domain tests...\n";
        bool ok = true;

        // 1. SceneTexture enum parsing & location availability contract
        {
            MaterialSceneTextureId id{};
            ok &= Check(TryParseMaterialSceneTextureId("PostProcessInput0", id) && id == MaterialSceneTextureId::PostProcessInput0,
                        "TryParse PostProcessInput0");
            ok &= Check(TryParseMaterialSceneTextureId("CustomStencil", id) && id == MaterialSceneTextureId::CustomStencil,
                        "TryParse CustomStencil");
            ok &= Check(!TryParseMaterialSceneTextureId("NonExistentBuffer", id),
                        "Unknown SceneTexture must fail parsing");

            std::string reason;
            ok &= Check(IsSceneTextureAvailableAtLocation(MaterialSceneTextureId::BaseColor, "BeforeBloom", true, true, true, &reason),
                        "BaseColor must be available at BeforeBloom on VisibilityBuffer");
            ok &= Check(!IsSceneTextureAvailableAtLocation(MaterialSceneTextureId::BaseColor, "BeforeBloom", false, true, true, &reason),
                        "BaseColor must be unavailable on Forward route");
            ok &= Check(!IsSceneTextureAvailableAtLocation(MaterialSceneTextureId::BaseColor, "AfterTonemapping", true, true, true, &reason),
                        "BaseColor must be unavailable at AfterTonemapping");
            ok &= Check(!IsSceneTextureAvailableAtLocation(MaterialSceneTextureId::WorldNormal, "AfterTonemapping", true, true, true, &reason),
                        "WorldNormal must be unavailable at AfterTonemapping");
            ok &= Check(IsSceneTextureAvailableAtLocation(MaterialSceneTextureId::PostProcessInput0, "AfterTonemapping", false, false, false, &reason),
                        "PostProcessInput0 must be available at AfterTonemapping");
        }

        // 2. PostProcessVolumeComponent weight math (Box/Sphere/Unbound/BlendRadius/Priority/Sanitize)
        {
            PostProcessVolumeComponent boxVol{};
            boxVol.Shape = PostProcessVolumeShape::Box;
            boxVol.BoxExtents = { 2.0f, 2.0f, 2.0f };
            boxVol.BlendRadius = 2.0f;
            boxVol.BlendWeight = 1.0f;
            const glm::mat4 world = glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, 0.0f, 0.0f));

            ok &= Check(std::abs(ComputePostProcessVolumeWeight(boxVol, world, { 10.0f, 0.0f, 0.0f }) - 1.0f) < 1e-4f,
                        "Box volume interior must have weight 1.0");
            ok &= Check(std::abs(ComputePostProcessVolumeWeight(boxVol, world, { 13.0f, 0.0f, 0.0f }) - 0.5f) < 1e-4f,
                        "Box volume midpoint of BlendRadius must have weight 0.5");
            ok &= Check(ComputePostProcessVolumeWeight(boxVol, world, { 15.0f, 0.0f, 0.0f }) == 0.0f,
                        "Box volume outside BlendRadius must have weight 0.0");

            boxVol.Unbound = true;
            boxVol.BlendWeight = 0.75f;
            ok &= Check(std::abs(ComputePostProcessVolumeWeight(boxVol, world, { 999.0f, 0.0f, 0.0f }) - 0.75f) < 1e-4f,
                        "Unbound volume must return BlendWeight everywhere");

            boxVol.Enabled = false;
            ok &= Check(ComputePostProcessVolumeWeight(boxVol, world, { 10.0f, 0.0f, 0.0f }) == 0.0f,
                        "Disabled volume must return 0.0");

            PostProcessVolumeComponent sphVol{};
            sphVol.Shape = PostProcessVolumeShape::Sphere;
            sphVol.SphereRadius = 3.0f;
            sphVol.BlendRadius = 2.0f;
            ok &= Check(std::abs(ComputePostProcessVolumeWeight(sphVol, glm::mat4(1.0f), { 0.0f, 4.0f, 0.0f }) - 0.5f) < 1e-4f,
                        "Sphere volume midpoint of BlendRadius must have weight 0.5");

            for (int i = 0; i < 12; ++i) {
                sphVol.Blendables.push_back({ "mat_" + std::to_string(i), Kite::UUID(0), 2.5f, true });
            }
            SanitizePostProcessVolumeComponent(sphVol);
            ok &= Check(sphVol.Blendables.size() == kMaxPostProcessBlendablesPerVolume &&
                        sphVol.Blendables[0].Weight == 1.0f,
                        "SanitizePostProcessVolumeComponent must cap Blendables at 8 and clamp Weight");
        }

        // 3. YAML serialization round-trip + Scene::Copy
        {
            Scene src;
            auto ent = src.CreateEntity("PPVolumeEnt");
            auto& vol = ent.AddComponent<PostProcessVolumeComponent>();
            vol.Enabled = true;
            vol.Unbound = true;
            vol.Shape = PostProcessVolumeShape::Sphere;
            vol.SphereRadius = 12.5f;
            vol.BlendRadius = 3.0f;
            vol.Priority = 7;
            vol.BlendWeight = 0.65f;
            vol.Blendables.push_back({ "materials/PostBloomTint.kiteasset", Kite::UUID(123456ull), 0.8f, true });
            vol.Blendables.push_back({ "materials/PostAfterInvert.kiteasset", Kite::UUID(789012ull), 0.5f, false });

            const std::string yaml = SceneSerializer(&src).SerializeToString();
            ok &= Check(yaml.find("PostProcessVolumeComponent:") != std::string::npos &&
                        yaml.find("materials/PostBloomTint.kiteasset") != std::string::npos,
                        "Serialized YAML must contain PostProcessVolumeComponent and Blendables");

            Scene loaded;
            ok &= Check(SceneSerializer(&loaded).DeserializeFromString(yaml),
                        "SceneSerializer DeserializeFromString must succeed");
            auto found = loaded.GetEntityByUUID(ent.GetUUID());
            ok &= Check(found && found.HasComponent<PostProcessVolumeComponent>(),
                        "Deserialized scene must contain PPVolumeEnt with PostProcessVolumeComponent");
            if (found && found.HasComponent<PostProcessVolumeComponent>()) {
                const auto& lvol = found.GetComponent<PostProcessVolumeComponent>();
                ok &= Check(vol.AuthoredEquals(lvol),
                            "PostProcessVolumeComponent YAML round-trip must preserve all fields and Blendables");
            }

            std::shared_ptr<Scene> holder = std::make_shared<Scene>();
            auto hEnt = holder->CreateEntity("CopySrc");
            hEnt.AddComponent<PostProcessVolumeComponent>() = vol;
            auto copied = Scene::Copy(holder);
            ok &= Check(copied != nullptr, "Scene::Copy must succeed");
            if (copied) {
                auto cEnt = copied->GetEntityByUUID(hEnt.GetUUID());
                ok &= Check(cEnt && cEnt.HasComponent<PostProcessVolumeComponent>() &&
                            cEnt.GetComponent<PostProcessVolumeComponent>().AuthoredEquals(vol),
                            "Scene::Copy must preserve PostProcessVolumeComponent");
            }
        }

        // 4. MaterialGraphProgram::Compile (DXIL + SPIR-V) with SceneTexture + MaterialParameters
        {
            const std::filesystem::path shaderDir = std::filesystem::path(KITE_SOURCE_DIR) / "Engine" / "Resources" / "Shaders";
            RHI::RHIShaderLibrary::Get().SetShaderRootDirectory(shaderDir.string());
            if (!Check(RHI::RHIShaderCompiler::Get().Init(), "RHIShaderCompiler::Init failed")) {
                return false;
            }

            auto doc = MakePostProcessBeforeBloomStencilRedGraph();
            MaterialGraphParameter scalarParam{};
            scalarParam.Name = "BoostIntensity";
            scalarParam.Default = { MaterialValueType::Float, { 1.0f } };
            doc.Parameters.push_back(scalarParam);

            MaterialGraphNode paramNode{};
            paramNode.ID = 8;
            paramNode.Type = "ParameterRef";
            paramNode.Attributes.push_back({ "parameter", std::string("BoostIntensity"), {} });
            paramNode.Outputs.push_back({ "value", MaterialValueType::Float, std::nullopt });
            doc.Nodes.push_back(std::move(paramNode));

            MaterialGraphNode mulN{};
            mulN.ID = 9;
            mulN.Type = "Multiply";
            mulN.Inputs.push_back({ "a", MaterialValueType::Float3, std::nullopt, {} });
            mulN.Inputs.push_back({ "b", MaterialValueType::Float, std::nullopt, {} });
            mulN.Outputs.push_back({ "result", MaterialValueType::Float3, std::nullopt });
            doc.Nodes.push_back(std::move(mulN));

            // Rewire Lerp -> Multiply(Emission) * BoostIntensity -> PBRMasterOutput.Emission
            doc.Connections.pop_back();
            doc.Connections.push_back({ { 7, "result" }, { 9, "a" } });
            doc.Connections.push_back({ { 8, "value" }, { 9, "b" } });
            doc.Connections.push_back({ { 9, "result" }, { 1, "Emission" } });

            MaterialGraphDiagnostic diag{};
            CompiledMaterialGraphProgram dxilProg{}, spirvProg{};
            ok &= Check(MaterialGraphProgram::Compile(doc, RHI::RHIShaderFormat::DXIL, dxilProg, &diag),
                        "PostProcess DXIL compile failed: " + diag.Message);
            ok &= Check(MaterialGraphProgram::Compile(doc, RHI::RHIShaderFormat::SPIRV, spirvProg, &diag),
                        "PostProcess SPIRV compile failed: " + diag.Message);
            ok &= Check(dxilProg.Domain == "PostProcess" && spirvProg.Domain == "PostProcess" &&
                        dxilProg.Vertex.IsValid() && dxilProg.Fragment.IsValid() &&
                        spirvProg.Vertex.IsValid() && spirvProg.Fragment.IsValid(),
                        "Both DXIL & SPIR-V PostProcess shaders must compile cleanly");
            ok &= Check((dxilProg.SceneTextureMask & MaterialSceneTextureBit(MaterialSceneTextureId::CustomStencil)) != 0u &&
                        (dxilProg.SceneTextureMask & MaterialSceneTextureBit(MaterialSceneTextureId::PostProcessInput0)) != 0u &&
                        dxilProg.Reflection.FindConstantBuffer("MaterialParameters") != nullptr &&
                        !dxilProg.DefaultProperties.empty(),
                        "PostProcess Reflection must include SceneTextures & MaterialParameters");

            std::string collision;
            ok &= Check(!CustomShaderInterface::HasVulkanBindingCollision(spirvProg.Reflection, collision),
                        "PostProcess SPIR-V reflection must have 0 Vulkan binding collisions: " + collision);

            RHI::RHIShaderCompiler::Get().Shutdown();
        }

        // 5. Cooker M018 lint verification (unavailable BaseColor at AfterTonemapping -> Error)
        {
            const std::filesystem::path tempRoot = std::filesystem::temp_directory_path() / "kite_s20_m018_lint_test";
            std::filesystem::remove_all(tempRoot);
            std::filesystem::create_directories(tempRoot);
            const std::filesystem::path badMatPath = tempRoot / "BadAfterToneGBuffer.kiteasset";

            auto badDoc = MakePostProcessAfterTonemappingInvertGraph();
            badDoc.Nodes[1] = MakeSceneTextureNode(2, "BaseColor", "Error", true);
            badDoc.Nodes.erase(badDoc.Nodes.begin() + 2, badDoc.Nodes.end());
            badDoc.Connections.clear();
            badDoc.Connections.push_back({ { 2, "RGB" }, { 1, "Emission" } });

            MaterialGraphDiagnostic saveErr{};
            ok &= Check(MaterialGraph::Save(badMatPath, badDoc, &saveErr),
                        "Failed to save temp PostProcess asset: " + saveErr.Message);

            CookSnapshot snap{};
            snap.AssetDirectory = tempRoot;
            snap.ProjectDirectory = tempRoot;
            CookSnapshotFile sf{};
            sf.RelativePath = "BadAfterToneGBuffer.kiteasset";
            sf.NormalizedPath = "badaftertonegbuffer.kiteasset";
            sf.AbsolutePath = badMatPath;
            snap.FileIndexByKey[sf.NormalizedPath] = 0u;
            snap.Files.push_back(sf);

            CookGraph graph{};
            graph.ReachableRuntimeAssets.push_back(sf.RelativePath);

            AssetLintOptions opts{};
            opts.ValidateTextures = false;
            opts.ValidateNaniteGeometry = false;
            opts.ValidateLightingAndColorAssets = false;
            opts.ValidateM37ShaderPrewarm = false;
            const auto report = AssetLinter::LintSnapshot(snap, graph, opts);
            bool hasM018 = false;
            for (const auto& d : report.Diagnostics) {
                if (d.Code == "M018" && d.Severity == CookGraphDiagnosticSeverity::Error) {
                    hasM018 = true;
                }
            }
            ok &= Check(hasM018, "Cooker AssetLinter must emit M018 Error for unavailable SceneTexture in PostProcess");
            std::filesystem::remove_all(tempRoot);
        }

        return ok;
    }

    void CleanupGpuSubsystems() {
        RenderService::Get().Shutdown();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool TestGpuPostProcessDomain(RHI::RHIType backend, const char* tag, bool enableValidation) {
        std::cout << "[S20_GPU] Starting " << tag << "\n";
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
        auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S20Col");
        colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
        ok &= Check(colTex.Init(colDesc) &&
                    depTex.Init(RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S20Dep")),
                    std::string(tag) + ": RenderTarget init failed");

        auto quadBg = CreateFrontQuadMesh(6.0f, 6.0f, "S20BgQuad");
        auto quadFront = CreateFrontQuadMesh(0.75f, 0.75f, "S20FrontQuad");
        ok &= Check(quadBg && quadFront, std::string(tag) + ": Geometry init failed");

        auto* renderer = svc.GetSceneRendererForTest();
        renderer->RegisterPostProcessMaterialGraph("pp/before_translucency_basecolor.kiteasset",
                                                 MakePostProcessBeforeTranslucencyBaseColorTintGraph());
        renderer->RegisterPostProcessMaterialGraph("pp/before_bloom_stencil_red.kiteasset",
                                                 MakePostProcessBeforeBloomStencilRedGraph());
        renderer->RegisterPostProcessMaterialGraph("pp/replacing_tonemapper.kiteasset",
                                                 MakePostProcessReplacingTonemapperGraph());
        renderer->RegisterPostProcessMaterialGraph("pp/after_tonemapping_invert.kiteasset",
                                                 MakePostProcessAfterTonemappingInvertGraph());
        renderer->RegisterPostProcessMaterialGraph("pp/after_tonemapping_blue.kiteasset",
                                                 MakePostProcessSolidBlueGraph());

        PerspectiveCamera cam;
        cam.SetPerspective(45.0f, 1.0f, 0.1f, 50.0f);
        cam.SetPosition({ 0.0f, 0.0f, 4.0f });

        auto buildBaseWorld = [&](bool tagFrontCustomDepth, uint32_t stencilVal) {
            RenderWorld w;
            auto addMesh = [&](uint32_t eid, const std::shared_ptr<RHI::RHIMesh>& mesh,
                               const glm::vec3& pos, const glm::vec4& color,
                               bool renderCD, uint32_t cdStencil) {
                const uint32_t mIdx = static_cast<uint32_t>(w.MeshTable.size());
                RenderMeshRecord rec{};
                rec.NativeMesh = mesh;
                rec.NativeView = mesh->CaptureView();
                w.MeshTable.push_back(std::move(rec));

                const uint32_t matIdx = static_cast<uint32_t>(w.MaterialTable.size());
                RenderMaterialRecord matRec{};
                RHI::RHIMaterialDesc md{};
                md.SurfaceType = SurfaceType::Opaque;
                md.MaterialShadingModel = MaterialShadingModel::DefaultLit;
                md.BaseColor = color;
                matRec.RHIMaterialAsset = std::make_shared<RHI::RHIMaterial>(md);
                w.MaterialTable.push_back(std::move(matRec));

                RenderMeshInstance inst{};
                inst.EntityID = eid;
                inst.WorldTransform = glm::translate(glm::mat4(1.0f), pos);
                inst.MeshIndex = mIdx;
                inst.MaterialIndex = matIdx;
                inst.CastsShadows = false;
                inst.RenderCustomDepth = renderCD;
                inst.CustomDepthStencilValue = cdStencil;
                w.Meshes.push_back(inst);
            };
            addMesh(1u, quadBg, { 0.0f, 0.0f, -4.0f }, { 0.35f, 0.35f, 0.35f, 1.0f }, false, 0u);
            addMesh(2u, quadFront, { 0.0f, 0.0f, -0.5f }, { 0.40f, 0.40f, 0.40f, 1.0f }, tagFrontCustomDepth, stencilVal);

            RenderDirectionalLight sun{};
            sun.Direction = glm::normalize(glm::vec3(0.3f, 0.7f, 0.6f));
            sun.Color = { 1.0f, 1.0f, 1.0f };
            sun.Intensity = 3.0f;
            w.DirectionalLight = sun;
            w.Camera.Position = cam.GetPosition();
            return w;
        };

        auto baseSettings = [&](float renderScale = 1.0f) {
            SceneRenderSettings s = TestSupport::MakeMinimalRenderSettings();
            s.EnableShadows = false;
            s.EnableVirtualShadowMaps = false;
            s.EnableTAA = false;
            s.EnableSkybox = false;
            s.EnableVolumetricFog = false;
            s.EnableToneMapping = true;
            s.ToneMappingMode = 3;
            s.RenderScale = renderScale;
            s.GeometryRouteMode = GeometryVisibilityMode::VisibilityIndexed;
            return s;
        };

        uint64_t frameNum = 100ull;
        auto sampleCenter = [&](const std::vector<glm::vec4>& px) {
            return px[(kH / 2u) * kW + (kW / 2u)];
        };
        auto sampleCorner = [&](const std::vector<glm::vec4>& px) {
            return px[12u * kW + 12u];
        };

        // ---------------------------------------------------------------------
        // Test 1: Inactive / Zero-Overhead baseline
        // ---------------------------------------------------------------------
        std::vector<glm::vec4> baselinePixels;
        {
            RenderWorld w = buildBaseWorld(false, 0u);
            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = baseSettings();
            req.ColorTarget = &colTex;
            req.DepthTarget = &depTex;
            req.ViewInstanceKey = 0x532001ull;
            req.CameraCut = true;
            req.ProfilerFrameIndex = frameNum++;
            ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                        std::string(tag) + ": Inactive baseline render failed");
            ok &= Check(ReadbackColorTextureRGBA8(colTex, baselinePixels),
                        std::string(tag) + ": Baseline readback failed");
            const auto stats = renderer->GetLastPostProcessMaterialStats();
            ok &= Check(stats.ActiveVolumeCount == 0u && stats.ActiveBlendableCount == 0u &&
                        !stats.GBufferLifetimeExtended && !stats.ScreenNormalLifetimeExtended &&
                        !stats.CustomDepthLifetimeExtended && !stats.ReplacingTonemapperActive,
                        std::string(tag) + ": Inactive scene must report zero PostProcess material stats");
            renderer->RetireView(0x532001ull);
        }

        // ---------------------------------------------------------------------
        // Test 2: BeforeTranslucency + BaseColor (M54 GBuffer lifetime extension)
        // ---------------------------------------------------------------------
        {
            RenderWorld w = buildBaseWorld(false, 0u);
            RenderPostProcessVolume vol{};
            vol.EntityID = 50u;
            vol.Enabled = true;
            vol.Unbound = true;
            vol.BlendWeight = 1.0f;
            vol.EffectiveWeight = 1.0f;
            vol.Blendables.push_back({ "pp/before_translucency_basecolor.kiteasset", Kite::UUID(0), 1.0f, true });
            w.PostProcessVolumes.push_back(std::move(vol));

            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = baseSettings();
            req.ColorTarget = &colTex;
            req.DepthTarget = &depTex;
            req.ViewInstanceKey = 0x532002ull;
            req.CameraCut = true;
            req.ProfilerFrameIndex = frameNum++;
            ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                        std::string(tag) + ": BeforeTranslucency render failed");
            std::vector<glm::vec4> px;
            ok &= Check(ReadbackColorTextureRGBA8(colTex, px), std::string(tag) + ": BT readback failed");
            const auto stats = renderer->GetLastPostProcessMaterialStats();
            const glm::vec4 c = sampleCenter(px);
            std::cout << "[PP_BEFORE_TRANSLUCENCY_GBUFFER_M54] " << tag
                      << " passes=" << stats.BeforeTranslucencyPasses
                      << " gbExt=" << (stats.GBufferLifetimeExtended ? 1 : 0)
                      << " centerRGB=(" << c.r << "," << c.g << "," << c.b << ")\n";
            ok &= Check(stats.BeforeTranslucencyPasses == 1u && stats.GBufferLifetimeExtended &&
                        c.b > c.r + 0.10f,
                        std::string(tag) + ": BeforeTranslucency BaseColor tint must boost blue channel under M54 aliasing");
            renderer->RetireView(0x532002ull);
        }

        // ---------------------------------------------------------------------
        // Test 3: BeforeBloom + CustomStencil=7 mask + CustomDepth
        // ---------------------------------------------------------------------
        {
            RenderWorld w = buildBaseWorld(true, 7u);
            RenderPostProcessVolume vol{};
            vol.EntityID = 51u;
            vol.Enabled = true;
            vol.Unbound = true;
            vol.BlendWeight = 1.0f;
            vol.EffectiveWeight = 1.0f;
            vol.Blendables.push_back({ "pp/before_bloom_stencil_red.kiteasset", Kite::UUID(0), 1.0f, true });
            w.PostProcessVolumes.push_back(std::move(vol));

            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = baseSettings();
            req.ColorTarget = &colTex;
            req.DepthTarget = &depTex;
            req.ViewInstanceKey = 0x532003ull;
            req.CameraCut = true;
            req.ProfilerFrameIndex = frameNum++;
            ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                        std::string(tag) + ": BeforeBloom render failed");
            std::vector<glm::vec4> px;
            ok &= Check(ReadbackColorTextureRGBA8(colTex, px), std::string(tag) + ": BB readback failed");
            const auto stats = renderer->GetLastPostProcessMaterialStats();
            const glm::vec4 c = sampleCenter(px);
            const glm::vec4 bg = sampleCorner(px);
            std::cout << "[PP_BEFORE_BLOOM_CUSTOM_STENCIL_OUTLINE] " << tag
                      << " passes=" << stats.BeforeBloomPasses
                      << " cdExt=" << (stats.CustomDepthLifetimeExtended ? 1 : 0)
                      << " centerRGB=(" << c.r << "," << c.g << "," << c.b << ")"
                      << " cornerRGB=(" << bg.r << "," << bg.g << "," << bg.b << ")\n";
            ok &= Check(stats.BeforeBloomPasses == 1u && stats.CustomDepthLifetimeExtended &&
                        c.r > 0.65f && c.r > c.g + 0.35f &&
                        std::abs(bg.r - bg.g) < 0.08f,
                        std::string(tag) + ": BeforeBloom CustomStencil=7 must isolate red tint to tagged mesh");
            renderer->RetireView(0x532003ull);
        }

        // ---------------------------------------------------------------------
        // Test 4: ReplacingTonemapper
        // ---------------------------------------------------------------------
        {
            RenderWorld w = buildBaseWorld(false, 0u);
            RenderPostProcessVolume vol{};
            vol.EntityID = 52u;
            vol.Enabled = true;
            vol.Unbound = true;
            vol.BlendWeight = 1.0f;
            vol.EffectiveWeight = 1.0f;
            vol.Blendables.push_back({ "pp/replacing_tonemapper.kiteasset", Kite::UUID(0), 1.0f, true });
            w.PostProcessVolumes.push_back(std::move(vol));

            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = baseSettings();
            req.ColorTarget = &colTex;
            req.DepthTarget = &depTex;
            req.ViewInstanceKey = 0x532004ull;
            req.CameraCut = true;
            req.ProfilerFrameIndex = frameNum++;
            ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                        std::string(tag) + ": ReplacingTonemapper render failed");
            std::vector<glm::vec4> px;
            ok &= Check(ReadbackColorTextureRGBA8(colTex, px), std::string(tag) + ": RT readback failed");
            const auto stats = renderer->GetLastPostProcessMaterialStats();
            const glm::vec4 c = sampleCenter(px);
            std::cout << "[PP_REPLACING_TONEMAPPER] " << tag
                      << " active=" << (stats.ReplacingTonemapperActive ? 1 : 0)
                      << " centerRGB=(" << c.r << "," << c.g << "," << c.b << ")\n";
            ok &= Check(stats.ReplacingTonemapperActive && c.g > c.r + 0.30f && c.g > 0.65f,
                        std::string(tag) + ": ReplacingTonemapper must replace ACES output");
            renderer->RetireView(0x532004ull);
        }

        // ---------------------------------------------------------------------
        // Test 5: AfterTonemapping + Dynamic Resolution Scaling (128x128 -> 256x256)
        // ---------------------------------------------------------------------
        {
            RenderWorld w = buildBaseWorld(false, 0u);
            RenderPostProcessVolume vol{};
            vol.EntityID = 53u;
            vol.Enabled = true;
            vol.Unbound = true;
            vol.BlendWeight = 1.0f;
            vol.EffectiveWeight = 1.0f;
            vol.Blendables.push_back({ "pp/after_tonemapping_invert.kiteasset", Kite::UUID(0), 1.0f, true });
            w.PostProcessVolumes.push_back(std::move(vol));

            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = baseSettings(0.5f);
            req.ColorTarget = &colTex;
            req.DepthTarget = &depTex;
            req.ViewInstanceKey = 0x532005ull;
            req.CameraCut = true;
            req.ProfilerFrameIndex = frameNum++;
            ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                        std::string(tag) + ": AfterTonemapping DRS render failed");
            std::vector<glm::vec4> px;
            ok &= Check(ReadbackColorTextureRGBA8(colTex, px), std::string(tag) + ": AT readback failed");
            const auto stats = renderer->GetLastPostProcessMaterialStats();
            const glm::vec4 cBase = sampleCenter(baselinePixels);
            const glm::vec4 cInv = sampleCenter(px);
            std::cout << "[PP_AFTER_TONEMAPPING_DRS] " << tag
                      << " passes=" << stats.AfterTonemappingPasses
                      << " baseR=" << cBase.r << " invR=" << cInv.r << "\n";
            ok &= Check(stats.AfterTonemappingPasses == 1u &&
                        std::abs((cBase.r + cInv.r) - 1.0f) < 0.08f,
                        std::string(tag) + ": AfterTonemapping invert under DRS must invert Tonemapped color cleanly");
            renderer->RetireView(0x532005ull);
        }

        // ---------------------------------------------------------------------
        // Test 6: Volume BlendWeight (0.0, 0.5, 1.0)
        // ---------------------------------------------------------------------
        {
            std::array<float, 3> centerGreen{};
            const std::array<float, 3> weights{ 0.0f, 0.5f, 1.0f };
            for (size_t wi = 0u; wi < weights.size(); ++wi) {
                RenderWorld w = buildBaseWorld(false, 0u);
                if (weights[wi] > 0.0f) {
                    RenderPostProcessVolume vol{};
                    vol.EntityID = 54u;
                    vol.Enabled = true;
                    vol.Unbound = true;
                    vol.BlendWeight = weights[wi];
                    vol.EffectiveWeight = weights[wi];
                    vol.Blendables.push_back({ "pp/after_tonemapping_blue.kiteasset", Kite::UUID(0), 1.0f, true });
                    w.PostProcessVolumes.push_back(std::move(vol));
                }
                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = kW;
                req.Height = kH;
                req.Camera = cam;
                req.Settings = baseSettings();
                req.ColorTarget = &colTex;
                req.DepthTarget = &depTex;
                req.ViewInstanceKey = 0x532006ull;
                req.CameraCut = (wi == 0u);
                req.ProfilerFrameIndex = frameNum++;
                ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                            std::string(tag) + ": Volume blend weight render failed");
                std::vector<glm::vec4> px;
                ok &= Check(ReadbackColorTextureRGBA8(colTex, px), std::string(tag) + ": Weight readback failed");
                centerGreen[wi] = sampleCenter(px).g;
            }
            renderer->RetireView(0x532006ull);
            std::cout << "[PP_VOLUME_BLEND_WEIGHTS] " << tag
                      << " g0=" << centerGreen[0] << " g0.5=" << centerGreen[1] << " g1=" << centerGreen[2] << "\n";
            const float expectedMid = 0.5f * (centerGreen[0] + centerGreen[2]);
            ok &= Check(centerGreen[0] > centerGreen[1] + 0.1f &&
                        centerGreen[1] > centerGreen[2] + 0.1f &&
                        std::abs(centerGreen[1] - expectedMid) < 0.06f,
                        std::string(tag) + ": PostProcessVolume BlendWeight 0.5 must linearly interpolate output");
        }

        const uint64_t valAfter = RHI::GetRHIValidationErrorCount();
        ok &= Check(valAfter == valBefore,
                    std::string(tag) + ": Expected 0 new RHI validation errors (got " +
                    std::to_string(valAfter - valBefore) + ")");

        renderer->ClearPostProcessMaterialGraphs();
        colTex.Shutdown();
        depTex.Shutdown();
        quadBg.reset();
        quadFront.reset();
        CleanupGpuSubsystems();
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    bool runCpu = true;
    bool runGpu = true;
    bool enableValidation = true;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--cpu-only") {
            runCpu = true;
            runGpu = false;
        } else if (arg == "--gpu") {
            runCpu = false;
            runGpu = true;
        } else if (arg == "--no-validation") {
            enableValidation = false;
        }
    }

    bool ok = true;
    if (runCpu) {
        ok &= TestCpuPostProcessDomain();
    }
    if (runGpu) {
        ok &= TestGpuPostProcessDomain(RHI::RHIType::Direct3D12, "D3D12", enableValidation);
        ok &= TestGpuPostProcessDomain(RHI::RHIType::Vulkan, "Vulkan", enableValidation);
    }

    if (ok) {
        std::cout << "[PASS] KiteM53PostProcessDomainTests\n";
        return 0;
    }
    std::cerr << "[FAIL] KiteM53PostProcessDomainTests\n";
    return 1;
}
