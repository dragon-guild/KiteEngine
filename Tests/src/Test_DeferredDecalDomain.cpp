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
#include <Kite/CustomShaderInterface.hpp>
#include <Kite/DecalData.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/MaterialDecalDomain.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/SceneRenderSettings.hpp>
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
#include <chrono>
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
        n.Outputs.push_back({ "value", MaterialValueType::Float3, std::nullopt });
        return n;
    }

    MaterialGraphNode MakeCustomHLSLDecalPattern(uint64_t id, std::string code, bool animated) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "CustomHLSL";
        n.Properties.push_back({ "code", code, {} });
        n.Inputs.push_back({ "uv", MaterialValueType::Float2, std::nullopt, {} });
        n.Inputs.push_back({ "time", MaterialValueType::Float, MaterialValue{ MaterialValueType::Float, { animated ? 0.0f : 0.0f } }, {} });
        n.Outputs.push_back({ "result", MaterialValueType::Float3, std::nullopt });
        return n;
    }

    void AddMasterOpacityPin(MaterialGraphDocument& doc, float defOpacity = 1.0f) {
        if (!doc.Nodes.empty()) {
            doc.Nodes[0].Inputs.push_back({ "Opacity", MaterialValueType::Float, MaterialValue{ MaterialValueType::Float, { defOpacity } }, {} });
        }
    }

    MaterialGraphDocument MakeFixedRecordDecalGraph(std::string name, glm::vec3 color, float rough = 0.4f, float opacity = 1.0f) {
        auto doc = MaterialGraph::Create(std::move(name));
        doc.Domain = "DeferredDecal";
        doc.SurfaceType = "Opaque";
        doc.Usage = { "Decal" };
        AddMasterOpacityPin(doc, 1.0f);
        doc.Nodes.push_back(MakeConstFloat3(2, color.r, color.g, color.b));
        doc.Nodes.push_back(MakeConstFloat(3, rough));
        doc.Nodes.push_back(MakeConstFloat(4, opacity));
        doc.Connections.push_back({ { 2, "value" }, { 1, "BaseColor" } });
        doc.Connections.push_back({ { 3, "value" }, { 1, "Roughness" } });
        doc.Connections.push_back({ { 4, "value" }, { 1, "Opacity" } });
        return doc;
    }

    // Animated procedural tire-mark / grime graph (Time + SimplexNoise + CustomHLSL stripes -> FullGraph).
    MaterialGraphDocument MakeAnimatedTireMarkGraph(std::string name = "S21_AnimatedTireMark") {
        auto doc = MaterialGraph::Create(std::move(name));
        doc.Domain = "DeferredDecal";
        doc.SurfaceType = "Transparent";
        doc.BlendMode = "Translucent";
        doc.Usage = { "Decal" };
        doc.Decal.OutputMask = static_cast<uint32_t>(MaterialDecalOutputMask::Color) |
                               static_cast<uint32_t>(MaterialDecalOutputMask::RoughnessMetallicSpecular);
        doc.Decal.SortPriority = 0;
        AddMasterOpacityPin(doc, 1.0f);

        MaterialGraphNode uv{};
        uv.ID = 2;
        uv.Type = "InputUV";
        uv.Outputs.push_back({ "uv", MaterialValueType::Float2, std::nullopt });
        doc.Nodes.push_back(std::move(uv));

        MaterialGraphNode tm{};
        tm.ID = 3;
        tm.Type = "InputTime";
        tm.Outputs.push_back({ "time", MaterialValueType::Float, std::nullopt });
        doc.Nodes.push_back(std::move(tm));

        MaterialGraphNode noise{};
        noise.ID = 4;
        noise.Type = "SimplexNoise";
        noise.Inputs.push_back({ "position", MaterialValueType::Float2, std::nullopt, {} });
        noise.Inputs.push_back({ "scale", MaterialValueType::Float, MaterialValue{ MaterialValueType::Float, { 6.0f } }, {} });
        noise.Outputs.push_back({ "value", MaterialValueType::Float, std::nullopt });
        doc.Nodes.push_back(std::move(noise));

        const std::string code =
            "float phase = saturate(0.5 + 0.45 * sin((time) * 3.14159265 + (uv).x * 6.283185));\n"
            "float tread = (abs((uv).x - 0.35) < 0.12 || abs((uv).x - 0.65) < 0.12) ? 1.0 : 0.35;\n"
            "return float3(phase * tread, 0.18 + 0.65 * (1.0 - phase), 0.15);\n";
        doc.Nodes.push_back(MakeCustomHLSLDecalPattern(5, code, true));
        doc.Nodes.push_back(MakeConstFloat(6, 0.2f));
        doc.Nodes.push_back(MakeConstFloat(7, 1.0f));

        doc.Connections.push_back({ { 2, "uv" }, { 4, "position" } });
        doc.Connections.push_back({ { 2, "uv" }, { 5, "uv" } });
        doc.Connections.push_back({ { 3, "time" }, { 5, "time" } });
        doc.Connections.push_back({ { 5, "result" }, { 1, "BaseColor" } });
        doc.Connections.push_back({ { 6, "value" }, { 1, "Roughness" } });
        doc.Connections.push_back({ { 7, "value" }, { 1, "Opacity" } });
        return doc;
    }

    MaterialGraphDocument MakeProceduralColorGraph(std::string name,
                                                   glm::vec3 color,
                                                   float roughness,
                                                   float metallic,
                                                   uint32_t outputMask,
                                                   int32_t sortPriority,
                                                   glm::vec3 emissive = { 0.0f, 0.0f, 0.0f }) {
        auto doc = MaterialGraph::Create(std::move(name));
        doc.Domain = "DeferredDecal";
        doc.SurfaceType = "Transparent";
        doc.BlendMode = "Translucent";
        doc.Usage = { "Decal" };
        doc.Decal.OutputMask = outputMask;
        doc.Decal.SortPriority = sortPriority;
        AddMasterOpacityPin(doc, 1.0f);

        MaterialGraphNode uv{};
        uv.ID = 2;
        uv.Type = "InputUV";
        uv.Outputs.push_back({ "uv", MaterialValueType::Float2, std::nullopt });
        doc.Nodes.push_back(std::move(uv));

        MaterialGraphNode tm{};
        tm.ID = 3;
        tm.Type = "InputTime";
        tm.Outputs.push_back({ "time", MaterialValueType::Float, std::nullopt });
        doc.Nodes.push_back(std::move(tm));

        // Force FullGraph execution cleanly via Time-modulated CustomHLSL returning exact constant color.
        const std::string code =
            "float zeroT = (time) * 0.0 + (uv).x * 0.0;\n"
            "return float3(" + std::to_string(color.r) + ", " + std::to_string(color.g) + ", " + std::to_string(color.b) + ") + zeroT;\n";
        doc.Nodes.push_back(MakeCustomHLSLDecalPattern(4, code, false));
        doc.Nodes.push_back(MakeConstFloat(5, roughness));
        doc.Nodes.push_back(MakeConstFloat(6, metallic));
        doc.Nodes.push_back(MakeConstFloat3(7, emissive.r, emissive.g, emissive.b));
        doc.Nodes.push_back(MakeConstFloat(8, 1.0f));

        doc.Connections.push_back({ { 2, "uv" }, { 4, "uv" } });
        doc.Connections.push_back({ { 3, "time" }, { 4, "time" } });
        doc.Connections.push_back({ { 4, "result" }, { 1, "BaseColor" } });
        doc.Connections.push_back({ { 5, "value" }, { 1, "Roughness" } });
        doc.Connections.push_back({ { 6, "value" }, { 1, "Metallic" } });
        doc.Connections.push_back({ { 7, "value" }, { 1, "Emission" } });
        doc.Connections.push_back({ { 8, "value" }, { 1, "Opacity" } });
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
        sdesc.SourcePath = "decal_readback_rgba8.hlsl";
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
                count, sizeof(glm::vec4), true, RHI::RHIMemoryLocation::Device, "DecalReadbackGPU"))) {
            return false;
        }
        RHI::RHIBufferDesc hostDesc{};
        hostDesc.Size = static_cast<uint64_t>(count) * sizeof(glm::vec4);
        hostDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
        hostDesc.DebugName = "DecalReadbackHost";
        if (!hostOut.Init(hostDesc)) return false;

        RHI::RHIDescriptorPool pool;
        RHI::RHIDescriptorPoolDesc poolDesc{};
        poolDesc.MaxDescriptorSets = 2u;
        poolDesc.MaxTextures = 2u;
        poolDesc.MaxStorageStructuredBuffers = 2u;
        poolDesc.DebugName = "DecalReadbackPool";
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

    bool TestCpuDeferredDecalDomain() {
        std::cout << "[S21_CPU] Running CPU DeferredDecal Domain tests...\n";
        bool ok = true;

        // 1. OutputMask mapping & Emissive detection
        {
            const uint32_t colorMask = static_cast<uint32_t>(MaterialDecalOutputMask::Color);
            ok &= Check(MaterialDecalOutputMaskToChannelMask(colorMask) == DecalChannelMask::BaseColor,
                        "OutputMask Color must map strictly to BaseColor");
            const uint32_t rmMask = static_cast<uint32_t>(MaterialDecalOutputMask::RoughnessMetallicSpecular);
            ok &= Check(MaterialDecalOutputMaskToChannelMask(rmMask) == (DecalChannelMask::Roughness | DecalChannelMask::Metallic),
                        "OutputMask RoughnessMetallicSpecular must map to Roughness | Metallic");
            ok &= Check(MaterialDecalOutputMaskToChannelMask(static_cast<uint32_t>(MaterialDecalOutputMask::Emissive)) == DecalChannelMask::None,
                        "Emissive-only mask must not write DBuffer BaseColor/Normal/RM channels");

            auto fixedDoc = MakeFixedRecordDecalGraph("CPUFixedDecal", { 0.7f, 0.2f, 0.1f });
            ok &= Check(!HasDecalEmissiveOutput(fixedDoc), "Fixed decal without Emission must report HasDecalEmissiveOutput=false");
            ok &= Check(ResolveDeferredDecalExecutionPath(fixedDoc) == DecalExecutionPath::FastPath,
                        "Fixed-record DeferredDecal without Emission must preserve FastPath");

            auto emissiveDoc = MakeFixedRecordDecalGraph("CPUEmissiveDecal", { 0.0f, 0.0f, 0.0f });
            emissiveDoc.Nodes.push_back(MakeConstFloat3(5, 2.0f, 0.5f, 0.1f));
            emissiveDoc.Connections.push_back({ { 5, "value" }, { 1, "Emission" } });
            ok &= Check(HasDecalEmissiveOutput(emissiveDoc), "Connected Emission with Emissive bit must report true");
            ok &= Check(ResolveDeferredDecalExecutionPath(emissiveDoc) == DecalExecutionPath::FullGraph,
                        "DeferredDecal with Emission must promote to FullGraph");

            emissiveDoc.Decal.OutputMask &= ~static_cast<uint32_t>(MaterialDecalOutputMask::Emissive);
            ok &= Check(!HasDecalEmissiveOutput(emissiveDoc), "Masked-off Emissive output must report false");

            auto animDoc = MakeAnimatedTireMarkGraph();
            ok &= Check(ResolveDeferredDecalExecutionPath(animDoc) == DecalExecutionPath::FullGraph,
                        "Animated CustomHLSL/Noise DeferredDecal must resolve to FullGraph");

            auto surfDoc = MaterialGraph::Create("LegacySurface");
            surfDoc.Domain = "Surface";
            ok &= Check(ResolveDeferredDecalExecutionPath(surfDoc) == DecalExecutionPath::FastPath,
                        "Legacy Surface graph must keep FastPath eligibility");

            auto ppDoc = MaterialGraph::Create("WrongDomainPP");
            ppDoc.Domain = "PostProcess";
            DecalMaterialEligibility wrongElig{};
            ok &= Check(ResolveDeferredDecalExecutionPath(ppDoc, &wrongElig) == DecalExecutionPath::Ineligible &&
                        wrongElig.DiagnosticCode == "DECAL_MAT_WRONG_DOMAIN",
                        "PostProcess domain must fail Decal execution path with DECAL_MAT_WRONG_DOMAIN");
        }

        // 2. Domain validation rejects forbidden Surface/PP/Light nodes in DeferredDecal
        {
            MaterialGraphDocument badWPO = MaterialGraph::Create("BadDecalWPO");
            badWPO.Domain = "DeferredDecal";
            badWPO.Nodes[0].Inputs.push_back({ "WorldPositionOffset", MaterialValueType::Float3, MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f } }, {} });
            badWPO.Nodes.push_back(MakeConstFloat3(2, 0.0f, 1.0f, 0.0f));
            badWPO.Connections.push_back({ { 2, "value" }, { 1, "WorldPositionOffset" } });
            MaterialGraphIR ir{};
            MaterialGraphDiagnostic diag{};
            ok &= Check(!MaterialGraph::Validate(badWPO, ir, &diag) && diag.Code == "MG_DOMAIN_ILLEGAL_OUTPUT",
                        "DeferredDecal writing WPO must fail validation with MG_DOMAIN_ILLEGAL_OUTPUT");

            MaterialGraphDocument badSceneTex = MaterialGraph::Create("BadDecalSceneTex");
            badSceneTex.Domain = "DeferredDecal";
            MaterialGraphNode st{};
            st.ID = 2;
            st.Type = "SceneTexture";
            st.Properties.push_back({ "texture", std::string("PostProcessInput0"), {} });
            st.Properties.push_back({ "fallback", std::string("Error"), {} });
            st.Properties.push_back({ "filtered", true, {} });
            st.Outputs.push_back({ "Color", MaterialValueType::Float4, std::nullopt });
            st.Outputs.push_back({ "RGB", MaterialValueType::Float3, std::nullopt });
            st.Outputs.push_back({ "R", MaterialValueType::Float, std::nullopt });
            st.Outputs.push_back({ "Size", MaterialValueType::Float2, std::nullopt });
            st.Outputs.push_back({ "InvSize", MaterialValueType::Float2, std::nullopt });
            badSceneTex.Nodes.push_back(st);
            badSceneTex.Connections.push_back({ { 2, "RGB" }, { 1, "BaseColor" } });
            ok &= Check(!MaterialGraph::Validate(badSceneTex, ir, &diag),
                        "DeferredDecal must reject PostProcess SceneTexture node");
        }

        // 3. DXIL & SPIR-V compute compilation & zero Vulkan binding collisions
        {
            JobSystem::Init();
            RHI::RHIShaderLibrary::Get().SetShaderRootDirectory(std::string(KITE_SOURCE_DIR) + "/Engine/Resources/Shaders");
            ok &= Check(RHI::RHIShaderCompiler::Get().Init(), "RHIShaderCompiler Init failed in S21 CPU test");

            auto tireDoc = MakeAnimatedTireMarkGraph();
            std::vector<RHI::RHIShaderCompileDesc> descs;
            MaterialGraphDiagnostic diag{};
            ok &= Check(MaterialGraphProgram::EnumerateCompileDescs(
                            tireDoc, RHI::RHIShaderFormat::DXIL, descs, &diag) &&
                        descs.size() == 1u && descs[0].Stage == RHI::RHIShaderStage::Compute &&
                        descs[0].EntryPoint == "CSMain",
                        "DeferredDecal EnumerateCompileDescs must emit 1 compute desc: " + diag.Message);

            CompiledMaterialGraphProgram dxilProg{}, spirvProg{};
            ok &= Check(MaterialGraphProgram::Compile(tireDoc, RHI::RHIShaderFormat::DXIL, dxilProg, &diag) &&
                        dxilProg.DeferredDecalCompute.IsValid(),
                        "DeferredDecal DXIL compile failed: " + diag.Message);
            ok &= Check(MaterialGraphProgram::Compile(tireDoc, RHI::RHIShaderFormat::SPIRV, spirvProg, &diag) &&
                        spirvProg.DeferredDecalCompute.IsValid(),
                        "DeferredDecal SPIR-V compile failed: " + diag.Message);

            std::string collision;
            ok &= Check(!CustomShaderInterface::HasVulkanBindingCollision(spirvProg.Reflection, collision),
                        "DeferredDecal SPIR-V must have zero Vulkan binding collisions: " + collision);

            RHI::RHIShaderCompiler::Get().Shutdown();
            if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        }

        return ok;
    }

    void CleanupGpuSubsystems() {
        RenderService::Get().Shutdown();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool TestGpuDeferredDecalDomain(RHI::RHIType backend, const char* tag, bool enableValidation, bool heavyPerfMode) {
        std::cout << "[S21_GPU] Starting " << tag << "\n";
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
        const auto bindBudget = RHI::RHIBindlessRegistry::EvaluateTierBudget(device.GetCapabilities());
        if (!bindBudget.Supported) {
            std::cerr << "[FAIL] " << tag << ": Bindless space9 required for S21 GPU test\n";
            CleanupGpuSubsystems();
            return false;
        }
        JobSystem::Init();
        const std::filesystem::path shaderDir = std::filesystem::path(KITE_SOURCE_DIR) / "Engine" / "Resources" / "Shaders";
        RHI::RHIShaderLibrary::Get().SetShaderRootDirectory(shaderDir.string());
        if (!Check(RHI::RHIShaderCompiler::Get().Init(),
                   std::string(tag) + ": RHIShaderCompiler::Init failed")) {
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

        const std::filesystem::path tempRoot = std::filesystem::temp_directory_path() / "kite_s21_decal_gpu_assets";
        std::filesystem::remove_all(tempRoot);
        std::filesystem::create_directories(tempRoot);

        auto saveMat = [&](const char* filename, const MaterialGraphDocument& doc) {
            const auto p = tempRoot / filename;
            MaterialGraphDiagnostic err{};
            ok &= Check(MaterialGraph::Save(p, doc, &err), std::string(tag) + ": failed saving temp asset " + filename + ": " + err.Message);
            return p.generic_string();
        };

        const uint32_t maskColor = static_cast<uint32_t>(MaterialDecalOutputMask::Color);
        const uint32_t maskRM = static_cast<uint32_t>(MaterialDecalOutputMask::RoughnessMetallicSpecular);
        const uint32_t maskAll = static_cast<uint32_t>(MaterialDecalOutputMask::All);

        const std::string fastCyanPath = saveMat("FastCyan.kiteasset", MakeFixedRecordDecalGraph("FastCyan", { 0.08f, 0.82f, 0.88f }, 0.35f, 1.0f));
        const std::string tireAnimPath = saveMat("AnimTireMark.kiteasset", MakeAnimatedTireMarkGraph());
        const std::string maskColorRedPath = saveMat("MaskColorRed.kiteasset",
            MakeProceduralColorGraph("MaskColorRed", { 0.92f, 0.08f, 0.08f }, 0.95f, 0.95f, maskColor, 0));
        const std::string maskRMOnlyPath = saveMat("MaskRMOnly.kiteasset",
            MakeProceduralColorGraph("MaskRMOnly", { 0.05f, 0.05f, 0.95f }, 0.06f, 0.96f, maskRM, 0));
        const std::string lowGreenGraphPath = saveMat("LowGreenGraph.kiteasset",
            MakeProceduralColorGraph("LowGreenGraph", { 0.06f, 0.92f, 0.12f }, 0.5f, 0.0f, maskAll, 0));
        const std::string midOrangeFastPath = saveMat("MidOrangeFast.kiteasset",
            MakeFixedRecordDecalGraph("MidOrangeFast", { 0.95f, 0.45f, 0.05f }, 0.5f, 1.0f));
        const std::string highPurpleGraphPath = saveMat("HighPurpleGraph.kiteasset",
            MakeProceduralColorGraph("HighPurpleGraph", { 0.82f, 0.10f, 0.92f }, 0.5f, 0.0f, maskAll, 20));
        const std::string emissiveGlowPath = saveMat("EmissiveGlow.kiteasset",
            MakeProceduralColorGraph("EmissiveGlow", { 0.0f, 0.0f, 0.0f }, 0.5f, 0.0f,
                maskColor | static_cast<uint32_t>(MaterialDecalOutputMask::Emissive), 0, { 3.5f, 1.2f, 0.15f }));
        const std::string occluderBlackPath = saveMat("OccluderBlack.kiteasset",
            MakeFixedRecordDecalGraph("OccluderBlack", { 0.02f, 0.02f, 0.02f }, 0.5f, 1.0f));

        constexpr uint32_t kW = 256u, kH = 256u;
        RHI::RHITexture colTex, depTex;
        auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S21Col");
        colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
        ok &= Check(colTex.Init(colDesc) &&
                    depTex.Init(RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S21Dep")),
                    std::string(tag) + ": RenderTarget init failed");

        auto quadBg = CreateFrontQuadMesh(6.0f, 6.0f, "S21WallQuad");
        ok &= Check(quadBg != nullptr, std::string(tag) + ": Quad mesh init failed");

        PerspectiveCamera cam;
        cam.SetPerspective(45.0f, 1.0f, 0.1f, 50.0f);
        cam.SetPosition({ 0.0f, 0.0f, 4.0f });

        auto buildBaseWorld = [&](float sunIntensity, glm::vec4 wallColor, float roughness, float metallic, float sceneTime = 0.0f) {
            RenderWorld w;
            w.SceneTime = sceneTime;

            RenderMeshRecord rec{};
            rec.NativeMesh = quadBg;
            rec.NativeView = quadBg->CaptureView();
            w.MeshTable.push_back(std::move(rec));

            RenderMaterialRecord matRec{};
            RHI::RHIMaterialDesc md{};
            md.SurfaceType = SurfaceType::Opaque;
            md.MaterialShadingModel = MaterialShadingModel::DefaultLit;
            md.BaseColor = wallColor;
            md.Roughness = roughness;
            md.Metallic = metallic;
            matRec.RHIMaterialAsset = std::make_shared<RHI::RHIMaterial>(md);
            w.MaterialTable.push_back(std::move(matRec));

            RenderMeshInstance inst{};
            inst.EntityID = 1u;
            inst.WorldTransform = glm::translate(glm::mat4(1.0f), { 0.0f, 0.0f, -2.0f });
            inst.MeshIndex = 0u;
            inst.MaterialIndex = 0u;
            inst.CastsShadows = false;
            w.Meshes.push_back(inst);

            RenderDirectionalLight sun{};
            sun.Direction = glm::normalize(glm::vec3(0.55f, 0.55f, 0.63f));
            sun.Color = { 1.0f, 1.0f, 1.0f };
            sun.Intensity = sunIntensity;
            sun.AmbientIntensity = (sunIntensity > 0.0f) ? 0.02f : 0.0f;
            w.DirectionalLight = sun;
            w.Camera.Position = cam.GetPosition();
            return w;
        };

        auto makeCenterDecal = [&](uint32_t id, const std::string& matPath, float halfW = 0.85f, int32_t priority = 0, int32_t sortOrder = 0) {
            RenderDecalVolume d{};
            d.EntityID = id;
            d.StableUUID = static_cast<uint64_t>(id);
            d.MaterialPath = matPath;
            d.Priority = priority;
            d.SortOrder = sortOrder;
            d.LayerMask = 0xFFFFFFFFu;
            d.ChannelMask = DecalChannelMask::All;
            d.AffectStaticMeshes = true;
            d.AffectSkeletalMeshes = true;
            d.WorldTransform = glm::translate(glm::mat4(1.0f), { 0.0f, 0.0f, -2.0f }) *
                               glm::scale(glm::mat4(1.0f), { halfW * 2.0f, halfW * 2.0f, 1.0f });
            d.WorldToLocal = glm::inverse(d.WorldTransform);
            d.BoundsCenter = { 0.0f, 0.0f, -2.0f };
            d.BoundsRadius = halfW * 1.8f;
            return d;
        };

        auto baseSettings = [&](GeometryVisibilityMode route = GeometryVisibilityMode::VisibilityIndexed) {
            SceneRenderSettings s = TestSupport::MakeMinimalRenderSettings();
            s.EnableShadows = false;
            s.EnableVirtualShadowMaps = false;
            s.EnableTAA = false;
            s.EnableSkybox = false;
            s.EnableVolumetricFog = false;
            s.EnableToneMapping = true;
            s.ToneMappingMode = 3;
            s.EnableDecals = true;
            s.GeometryRouteMode = route;
            return s;
        };

        auto* renderer = svc.GetSceneRendererForTest();
        uint64_t frameNum = 100ull;
        auto sampleCenter = [&](const std::vector<glm::vec4>& px) {
            const size_t idx = static_cast<size_t>(kH / 2u) * kW + (kW / 2u);
            return (idx < px.size()) ? px[idx] : glm::vec4(0.0f);
        };
        auto sampleCorner = [&](const std::vector<glm::vec4>& px) {
            const size_t idx = static_cast<size_t>(12u) * kW + 12u;
            return (idx < px.size()) ? px[idx] : glm::vec4(0.0f);
        };

        // 1. DECAL_FAST_PATH_UNCHANGED
        {
            RenderWorld w = buildBaseWorld(0.85f, { 0.4f, 0.4f, 0.4f, 1.0f }, 0.5f, 0.0f);
            w.Decals.push_back(makeCenterDecal(101u, fastCyanPath));
            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = baseSettings();
            req.ColorTarget = &colTex;
            req.DepthTarget = &depTex;
            req.ViewInstanceKey = 0x532101ull;
            req.CameraCut = true;
            req.ProfilerFrameIndex = frameNum++;
            ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                        std::string(tag) + ": FastPath render failed");
            std::vector<glm::vec4> px;
            ok &= Check(ReadbackColorTextureRGBA8(colTex, px), std::string(tag) + ": FastPath readback failed");
            const auto tele = renderer->GetLastDecalOverflowTelemetry();
            const glm::vec4 c = sampleCenter(px);
            const glm::vec4 bg = sampleCorner(px);
            std::cout << "[DECAL_FAST_PATH_UNCHANGED] " << tag
                      << " fast=" << tele.FastPathDecalCount << " graph=" << tele.GraphDecalCount
                      << " centerRGB=(" << c.r << "," << c.g << "," << c.b << ")\n";
            ok &= Check(tele.FastPathDecalCount == 1u && tele.GraphDecalCount == 0u && tele.EmissiveDecalCount == 0u &&
                        c.b > c.r + 0.35f && c.g > c.r + 0.30f &&
                        std::abs(bg.r - bg.b) < 0.05f,
                        std::string(tag) + ": Fast-path DeferredDecal telemetry or cyan tint mismatch");
            renderer->RetireView(0x532101ull);
        }

        // 2. DECAL_ANIMATED_TIREMARK_AND_GRIME
        {
            glm::vec4 cT0{}, cT1{};
            for (int ti = 0; ti < 2; ++ti) {
                RenderWorld w = buildBaseWorld(0.85f, { 0.4f, 0.4f, 0.4f, 1.0f }, 0.5f, 0.0f, ti == 0 ? 0.0f : 0.5f);
                w.Decals.push_back(makeCenterDecal(201u, tireAnimPath));
                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = kW;
                req.Height = kH;
                req.Camera = cam;
                req.Settings = baseSettings();
                req.ColorTarget = &colTex;
                req.DepthTarget = &depTex;
                req.ViewInstanceKey = 0x532102ull;
                req.CameraCut = (ti == 0);
                req.ProfilerFrameIndex = frameNum++;
                ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                            std::string(tag) + ": Animated tiremark render failed");
                std::vector<glm::vec4> px;
                ok &= Check(ReadbackColorTextureRGBA8(colTex, px), std::string(tag) + ": Tiremark readback failed");
                if (ti == 0) cT0 = sampleCenter(px);
                else cT1 = sampleCenter(px);
            }
            const auto tele = renderer->GetLastDecalOverflowTelemetry();
            const float delta = std::abs(cT0.r - cT1.r) + std::abs(cT0.g - cT1.g);
            std::cout << "[DECAL_ANIMATED_TIREMARK_AND_GRIME] " << tag
                      << " graph=" << tele.GraphDecalCount
                      << " t0=(" << cT0.r << "," << cT0.g << "," << cT0.b << ")"
                      << " t0.5=(" << cT1.r << "," << cT1.g << "," << cT1.b << ")\n";
            ok &= Check(tele.GraphDecalCount == 1u && delta > 0.18f,
                        std::string(tag) + ": Animated Time-driven DeferredDecal must vary across SceneTime");
            renderer->RetireView(0x532102ull);
        }

        // 3. DECAL_OUTPUT_MASK_ISOLATION
        {
            // A) Color-only mask must leave Roughness/Metallic DBuffer weight == 0
            {
                RenderWorld w = buildBaseWorld(0.85f, { 0.4f, 0.4f, 0.4f, 1.0f }, 0.4f, 0.0f);
                w.Decals.push_back(makeCenterDecal(301u, maskColorRedPath));
                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = kW;
                req.Height = kH;
                req.Camera = cam;
                req.Settings = baseSettings();
                req.ColorTarget = &colTex;
                req.DepthTarget = &depTex;
                req.ViewInstanceKey = 0x532103ull;
                req.CameraCut = true;
                req.ProfilerFrameIndex = frameNum++;
                ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                            std::string(tag) + ": OutputMask Color render failed");
                const auto* rmTex = renderer->GetLastDecalDBufferRoughMetalTexture();
                std::vector<glm::vec4> rmPx, colPx;
                ok &= Check(rmTex != nullptr && ReadbackColorTextureRGBA8(const_cast<RHI::RHITexture&>(*rmTex), rmPx) &&
                            ReadbackColorTextureRGBA8(colTex, colPx),
                            std::string(tag) + ": OutputMask Color readback failed");
                const glm::vec4 rmC = sampleCenter(rmPx);
                const glm::vec4 c = sampleCenter(colPx);
                std::cout << "[DECAL_OUTPUT_MASK_ISOLATION] " << tag << " ColorOnly centerR=" << c.r
                          << " rmWeights=(" << rmC.g << "," << rmC.a << ")\n";
                ok &= Check(c.r > c.g + 0.40f && rmC.g <= 0.01f && rmC.a <= 0.01f,
                            std::string(tag) + ": OutputMask::Color must write BaseColor and leave Roughness/Metallic untouched");
                renderer->RetireView(0x532103ull);
            }
            // B) RoughnessMetallic-only mask must leave BaseColor DBuffer weight == 0
            {
                RenderWorld w = buildBaseWorld(0.85f, { 0.4f, 0.4f, 0.4f, 1.0f }, 0.9f, 0.0f);
                w.Decals.push_back(makeCenterDecal(302u, maskRMOnlyPath));
                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = kW;
                req.Height = kH;
                req.Camera = cam;
                req.Settings = baseSettings();
                req.ColorTarget = &colTex;
                req.DepthTarget = &depTex;
                req.ViewInstanceKey = 0x532104ull;
                req.CameraCut = true;
                req.ProfilerFrameIndex = frameNum++;
                ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                            std::string(tag) + ": OutputMask RM render failed");
                const auto* bcTex = renderer->GetLastDecalDBufferBaseColorTexture();
                const auto* rmTex = renderer->GetLastDecalDBufferRoughMetalTexture();
                std::vector<glm::vec4> bcPx, rmPx;
                ok &= Check(bcTex != nullptr && rmTex != nullptr &&
                            ReadbackColorTextureRGBA8(const_cast<RHI::RHITexture&>(*bcTex), bcPx) &&
                            ReadbackColorTextureRGBA8(const_cast<RHI::RHITexture&>(*rmTex), rmPx),
                            std::string(tag) + ": OutputMask RM readback failed");
                const glm::vec4 bcC = sampleCenter(bcPx);
                const glm::vec4 rmC = sampleCenter(rmPx);
                std::cout << "[DECAL_OUTPUT_MASK_ISOLATION] " << tag << " RMOnly bcAlpha=" << bcC.a
                          << " rough=" << rmC.r << " metal=" << rmC.b << "\n";
                ok &= Check(bcC.a <= 0.01f && rmC.g > 0.9f && rmC.a > 0.9f && rmC.b > 0.85f,
                            std::string(tag) + ": OutputMask::RoughnessMetallicSpecular must leave BaseColor untouched");
                renderer->RetireView(0x532104ull);
            }
        }

        // 4. DECAL_SORT_PRIORITY_INTERLEAVE (Graph(0) < FastPath(10) < Graph(20))
        {
            RenderWorld w = buildBaseWorld(0.85f, { 0.35f, 0.35f, 0.35f, 1.0f }, 0.5f, 0.0f);
            // Push intentionally out-of-order to verify SortPriority sorting across mixed fast/graph runs
            w.Decals.push_back(makeCenterDecal(403u, highPurpleGraphPath, 0.85f, 0, 0)); // mat.SortPriority = 20
            w.Decals.push_back(makeCenterDecal(401u, lowGreenGraphPath, 0.85f, 0, 0));   // mat.SortPriority = 0
            w.Decals.push_back(makeCenterDecal(402u, midOrangeFastPath, 0.85f, 10, 0));  // comp Priority = 10

            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = baseSettings();
            req.ColorTarget = &colTex;
            req.DepthTarget = &depTex;
            req.ViewInstanceKey = 0x532105ull;
            req.CameraCut = true;
            req.ProfilerFrameIndex = frameNum++;
            ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                        std::string(tag) + ": SortPriority interleave render failed");
            std::vector<glm::vec4> px;
            ok &= Check(ReadbackColorTextureRGBA8(colTex, px), std::string(tag) + ": Interleave readback failed");
            const auto tele = renderer->GetLastDecalOverflowTelemetry();
            const glm::vec4 c = sampleCenter(px);
            std::cout << "[DECAL_SORT_PRIORITY_INTERLEAVE] " << tag
                      << " dispatches=" << tele.GraphDispatchCount
                      << " centerRGB=(" << c.r << "," << c.g << "," << c.b << ")\n";
            ok &= Check(tele.GraphDispatchCount >= 3u && c.r > c.g + 0.35f && c.b > c.g + 0.40f,
                        std::string(tag) + ": Highest-SortPriority purple graph decal must win interleaved overlap");
            renderer->RetireView(0x532105ull);
        }

        // 5. DECAL_EMISSIVE_POST_LIGHTING (VisBuffer + Forward + Opaque Occlusion)
        {
            for (const auto route : { GeometryVisibilityMode::VisibilityIndexed, GeometryVisibilityMode::CPUForward }) {
                RenderWorld w = buildBaseWorld(0.0f, { 0.35f, 0.35f, 0.35f, 1.0f }, 0.5f, 0.0f);
                w.Decals.push_back(makeCenterDecal(501u, emissiveGlowPath, 0.85f, 0, 0));

                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = kW;
                req.Height = kH;
                req.Camera = cam;
                req.Settings = baseSettings(route);
                req.ColorTarget = &colTex;
                req.DepthTarget = &depTex;
                req.ViewInstanceKey = 0x532106ull + static_cast<uint64_t>(route);
                req.CameraCut = true;
                req.ProfilerFrameIndex = frameNum++;
                ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                            std::string(tag) + ": Emissive decal render failed");
                std::vector<glm::vec4> px;
                ok &= Check(ReadbackColorTextureRGBA8(colTex, px), std::string(tag) + ": Emissive readback failed");
                const auto tele = renderer->GetLastDecalOverflowTelemetry();
                const glm::vec4 c = sampleCenter(px);
                const glm::vec4 bg = sampleCorner(px);
                std::cout << "[DECAL_EMISSIVE_POST_LIGHTING] " << tag
                          << (route == GeometryVisibilityMode::VisibilityIndexed ? " Vis" : " Fwd")
                          << " emissiveCnt=" << tele.EmissiveDecalCount
                          << " centerRGB=(" << c.r << "," << c.g << "," << c.b << ")"
                          << " cornerRGB=(" << bg.r << "," << bg.g << "," << bg.b << ")\n";
                ok &= Check(tele.EmissiveDecalCount == 1u && c.r > 0.70f && bg.r < 0.03f && bg.g < 0.03f && bg.b < 0.03f,
                            std::string(tag) + ": Emissive decal must glow in unlit scene while background stays dark");

                // Add opaque black higher-priority decal covering center -> emissive underneath must be occluded
                w.Decals.push_back(makeCenterDecal(502u, occluderBlackPath, 0.35f, 50, 0));
                req.CameraCut = false;
                req.ProfilerFrameIndex = frameNum++;
                ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                            std::string(tag) + ": Emissive occluded render failed");
                ok &= Check(ReadbackColorTextureRGBA8(colTex, px), std::string(tag) + ": Emissive occluded readback failed");
                const glm::vec4 cOcc = sampleCenter(px);
                ok &= Check(cOcc.r < 0.10f,
                            std::string(tag) + ": Opaque decal on top must occlude lower-priority emissive decal");
                renderer->RetireView(req.ViewInstanceKey);
            }
        }

        // 6. DECAL_100_PERF_BUDGET (100 Graph Decals vs 100 Fast-Path Decals)
        {
            const uint32_t perfW = heavyPerfMode ? 1920u : 256u;
            const uint32_t perfH = heavyPerfMode ? 1080u : 256u;
            const int iterations = heavyPerfMode ? 8 : 4;
            RHI::RHITexture pCol, pDep;
            auto pColDesc = RHI::RHITextureDesc::RenderTarget2D(perfW, perfH, RHI::RHITextureFormat::RGBA8_UNORM, "S21PerfCol");
            pColDesc.Usage = pColDesc.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
            ok &= Check(pCol.Init(pColDesc) &&
                        pDep.Init(RHI::RHITextureDesc::DepthStencil2D(perfW, perfH, RHI::RHITextureFormat::D32_FLOAT, "S21PerfDep")),
                        std::string(tag) + ": Perf RT init failed");

            auto run100 = [&](const std::string& matPath, double& outGpuMs, uint32_t& outFast, uint32_t& outGraph) {
                RenderWorld w = buildBaseWorld(0.85f, { 0.4f, 0.4f, 0.4f, 1.0f }, 0.5f, 0.0f, 0.25f);
                for (uint32_t i = 0u; i < 100u; ++i) {
                    const uint32_t colIdx = i % 10u;
                    const uint32_t rowIdx = i / 10u;
                    const float x = -1.35f + 0.30f * static_cast<float>(colIdx);
                    const float y = -1.35f + 0.30f * static_cast<float>(rowIdx);
                    RenderDecalVolume d{};
                    d.EntityID = 1000u + i;
                    d.StableUUID = 1000ull + i;
                    d.MaterialPath = matPath;
                    d.Priority = static_cast<int32_t>(i);
                    d.LayerMask = 0xFFFFFFFFu;
                    d.ChannelMask = DecalChannelMask::All;
                    d.AffectStaticMeshes = true;
                    d.AffectSkeletalMeshes = true;
                    d.WorldTransform = glm::translate(glm::mat4(1.0f), { x, y, -2.0f }) *
                                       glm::scale(glm::mat4(1.0f), { 0.28f, 0.28f, 1.0f });
                    d.WorldToLocal = glm::inverse(d.WorldTransform);
                    d.BoundsCenter = { x, y, -2.0f };
                    d.BoundsRadius = 0.28f;
                    w.Decals.push_back(std::move(d));
                }

                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = perfW;
                req.Height = perfH;
                req.Camera = cam;
                req.Settings = baseSettings();
                req.ColorTarget = &pCol;
                req.DepthTarget = &pDep;
                req.ViewInstanceKey = 0x532199ull;

                double sumDecalProjectMs = 0.0;
                uint32_t gpuSamples = 0u;
                for (int f = 0; f < iterations; ++f) {
                    w.SceneTime = 0.1f * static_cast<float>(f);
                    req.CameraCut = (f == 0);
                    req.ProfilerFrameIndex = frameNum++;
                    ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                                std::string(tag) + ": 100-decal perf render failed");
                    renderer->ConsumeReadyGPUTimestamps();
                    if (f >= 2) {
                        const auto& tf = renderer->GetLastGPUTimingFrame();
                        for (const auto& pass : tf.Passes) {
                            if (pass.Name == "DecalProject") {
                                sumDecalProjectMs += pass.Milliseconds;
                                ++gpuSamples;
                            }
                        }
                    }
                }
                const auto tele = renderer->GetLastDecalOverflowTelemetry();
                outFast = tele.FastPathDecalCount;
                outGraph = tele.GraphDecalCount;
                outGpuMs = gpuSamples > 0u ? (sumDecalProjectMs / static_cast<double>(gpuSamples)) : 0.0;
                renderer->RetireView(0x532199ull);
            };

            double fastMs = 0.0, graphMs = 0.0;
            uint32_t fCntFast = 0u, gCntFast = 0u, fCntGraph = 0u, gCntGraph = 0u;
            run100(fastCyanPath, fastMs, fCntFast, gCntFast);
            run100(tireAnimPath, graphMs, fCntGraph, gCntGraph);
            const double ratio = (fastMs > 1e-4) ? (graphMs / fastMs) : 1.0;
            std::cout << "[DECAL_100_PERF_BUDGET] " << tag
                      << " res=" << perfW << "x" << perfH
                      << " fastCount=" << fCntFast << " graphCount=" << gCntGraph
                      << " fastGpuMs=" << fastMs << " graphGpuMs=" << graphMs << " ratio=" << ratio << "\n";
            ok &= Check(fCntFast == 100u && gCntGraph == 100u,
                        std::string(tag) + ": 100 decals must all execute in respective FastPath and FullGraph modes");
            if (heavyPerfMode && fastMs > 0.0 && graphMs > 0.0) {
                ok &= Check(ratio <= 2.20,
                            std::string(tag) + ": 100 graph decals GPU pass exceeded 2.20x fast-path ratio (" + std::to_string(ratio) + "x)");
                if (backend == RHI::RHIType::Direct3D12) {
                    ok &= Check(graphMs <= 0.50,
                                std::string(tag) + ": 100 graph decals GPU pass exceeded 0.50 ms budget (" + std::to_string(graphMs) + " ms)");
                }
            }
            pCol.Shutdown();
            pDep.Shutdown();
        }

        const uint64_t valAfter = RHI::GetRHIValidationErrorCount();
        ok &= Check(valAfter == valBefore,
                    std::string(tag) + ": Expected 0 new RHI validation errors (got " +
                    std::to_string(valAfter - valBefore) + ")");

        std::filesystem::remove_all(tempRoot);
        colTex.Shutdown();
        depTex.Shutdown();
        quadBg.reset();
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
        ok &= TestCpuDeferredDecalDomain();
    }
    if (runGpu) {
        const bool heavyPerf = !enableValidation;
        ok &= TestGpuDeferredDecalDomain(RHI::RHIType::Direct3D12, "D3D12", enableValidation, heavyPerf);
        ok &= TestGpuDeferredDecalDomain(RHI::RHIType::Vulkan, "Vulkan", enableValidation, heavyPerf);
    }

    if (ok) {
        std::cout << "[PASS] KiteM53DeferredDecalDomainTests\n";
        return 0;
    }
    std::cerr << "[FAIL] KiteM53DeferredDecalDomainTests\n";
    return 1;
}
