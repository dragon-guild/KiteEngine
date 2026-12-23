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
#include <Kite/LightingComponents.hpp>
#include <Kite/LightingService.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/MaterialLightFunctionDomain.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectSerializer.hpp>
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

    bool ApproxEq(float a, float b, float eps = 1e-3f) {
        return std::abs(a - b) <= eps;
    }

    MaterialGraphNode MakeConstFloat(uint64_t id, float v) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "Constant";
        n.Properties.push_back({ "value", MaterialValue{ MaterialValueType::Float, { v } }, {} });
        n.Outputs.push_back({ "value", MaterialValueType::Float, std::nullopt });
        return n;
    }

    MaterialGraphNode MakeCustomHLSL(uint64_t id,
                                     std::vector<MaterialGraphPin> inputs,
                                     std::string code) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "CustomHLSL";
        n.Properties.push_back({ "code", std::move(code), {} });
        n.Inputs = std::move(inputs);
        n.Outputs.push_back({ "result", MaterialValueType::Float3, std::nullopt });
        return n;
    }

    MaterialGraphDocument MakeWindowSplitSpotGraph(const std::string& name = "SpotWindowCookie") {
        MaterialGraphDocument doc = MaterialGraph::Create(name);
        doc.Domain = "LightFunction";

        MaterialGraphNode uv{};
        uv.ID = 2;
        uv.Type = "InputUV";
        uv.Outputs.push_back({ "uv", MaterialValueType::Float2, std::nullopt });
        doc.Nodes.push_back(std::move(uv));

        MaterialGraphPin uvPin{};
        uvPin.Name = "uv";
        uvPin.Type = MaterialValueType::Float2;
        uvPin.Default = MaterialValue{ MaterialValueType::Float2, { 0.5f, 0.5f } };

        const std::string code =
            "float mask = ((uv).x >= 0.55) ? 1.0 : (((uv).x <= 0.45) ? 0.0 : smoothstep(0.45, 0.55, (uv).x));\n"
            "return float3(mask, mask, mask);\n";
        doc.Nodes.push_back(MakeCustomHLSL(3, { uvPin }, code));

        doc.Connections.push_back({ { 2, "uv" }, { 3, "uv" } });
        doc.Connections.push_back({ { 3, "result" }, { 1, "Emission" } });
        return doc;
    }

    MaterialGraphDocument MakeDirectionalWindowGraph(const std::string& name = "DirWindowCookie") {
        MaterialGraphDocument doc = MaterialGraph::Create(name);
        doc.Domain = "LightFunction";

        MaterialGraphNode uv{};
        uv.ID = 2;
        uv.Type = "InputUV";
        uv.Outputs.push_back({ "uv", MaterialValueType::Float2, std::nullopt });
        doc.Nodes.push_back(std::move(uv));

        MaterialGraphNode lv{};
        lv.ID = 3;
        lv.Type = "LightVector";
        lv.Outputs.push_back({ "vector", MaterialValueType::Float3, std::nullopt });
        lv.Outputs.push_back({ "uv", MaterialValueType::Float2, std::nullopt });
        doc.Nodes.push_back(std::move(lv));

        MaterialGraphPin uvPin{};
        uvPin.Name = "uv";
        uvPin.Type = MaterialValueType::Float2;
        uvPin.Default = MaterialValue{ MaterialValueType::Float2, { 0.5f, 0.5f } };
        MaterialGraphPin lvPin{};
        lvPin.Name = "lv";
        lvPin.Type = MaterialValueType::Float3;
        lvPin.Default = MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 1.0f } };

        // Left half of [0,1] cell dark, right half bright, using LightVector-modulated luminance.
        const std::string code =
            "float f = frac((uv).x);\n"
            "float lenCheck = clamp(length(lv), 0.99, 1.01);\n"
            "float mask = (f >= 0.5) ? 1.0 : 0.02;\n"
            "return float3(mask, mask, mask) * lenCheck;\n";
        doc.Nodes.push_back(MakeCustomHLSL(4, { uvPin, lvPin }, code));

        doc.Connections.push_back({ { 2, "uv" }, { 4, "uv" } });
        doc.Connections.push_back({ { 3, "vector" }, { 4, "lv" } });
        doc.Connections.push_back({ { 4, "result" }, { 1, "Emission" } });
        return doc;
    }

    MaterialGraphDocument MakePointOctahedralCausticGraph(const std::string& name = "PointOctCaustic",
                                                          float phaseOffset = 0.0f) {
        MaterialGraphDocument doc = MaterialGraph::Create(name);
        doc.Domain = "LightFunction";

        MaterialGraphNode lv{};
        lv.ID = 2;
        lv.Type = "LightVector";
        lv.Outputs.push_back({ "vector", MaterialValueType::Float3, std::nullopt });
        lv.Outputs.push_back({ "uv", MaterialValueType::Float2, std::nullopt });
        doc.Nodes.push_back(std::move(lv));

        MaterialGraphNode tm{};
        tm.ID = 3;
        tm.Type = "InputTime";
        tm.Outputs.push_back({ "time", MaterialValueType::Float, std::nullopt });
        doc.Nodes.push_back(std::move(tm));

        MaterialGraphPin lvPin{};
        lvPin.Name = "lv";
        lvPin.Type = MaterialValueType::Float3;
        lvPin.Default = MaterialValue{ MaterialValueType::Float3, { 0.0f, -1.0f, 0.0f } };
        MaterialGraphPin tmPin{};
        tmPin.Name = "time";
        tmPin.Type = MaterialValueType::Float;
        tmPin.Default = MaterialValue{ MaterialValueType::Float, { 0.0f } };

        // Rotates directional caustic lobe in X/Z so at t=0 +X is bright and at t=pi/2 -X becomes bright.
        const std::string code =
            "float ang = (time) * 2.0 + " + std::to_string(phaseOffset) + ";\n"
            "float3 targetDir = normalize(float3(cos(ang), -0.35, sin(ang)));\n"
            "float d = dot(normalize(lv), targetDir);\n"
            "float w = smoothstep(-0.05, 0.15, d);\n"
            "return lerp(float3(0.0, 0.0, 0.0), float3(1.0, 0.92, 0.55), w);\n";
        doc.Nodes.push_back(MakeCustomHLSL(4, { lvPin, tmPin }, code));

        doc.Connections.push_back({ { 2, "vector" }, { 4, "lv" } });
        doc.Connections.push_back({ { 3, "time" }, { 4, "time" } });
        doc.Connections.push_back({ { 4, "result" }, { 1, "Emission" } });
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
        sdesc.SourcePath = "lf_readback_rgba8.hlsl";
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
                count, sizeof(glm::vec4), true, RHI::RHIMemoryLocation::Device, "LFReadbackGPU"))) {
            return false;
        }
        RHI::RHIBufferDesc hostDesc{};
        hostDesc.Size = static_cast<uint64_t>(count) * sizeof(glm::vec4);
        hostDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
        hostDesc.DebugName = "LFReadbackHost";
        if (!hostOut.Init(hostDesc)) return false;

        RHI::RHIDescriptorPool pool;
        RHI::RHIDescriptorPoolDesc poolDesc{};
        poolDesc.MaxDescriptorSets = 2u;
        poolDesc.MaxTextures = 2u;
        poolDesc.MaxStorageStructuredBuffers = 2u;
        poolDesc.DebugName = "LFReadbackPool";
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

    float MeanLumaRegion(const std::vector<glm::vec4>& px, uint32_t w,
                         uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {
        double sum = 0.0;
        uint32_t cnt = 0u;
        for (uint32_t y = y0; y < y1; ++y) {
            for (uint32_t x = x0; x < x1; ++x) {
                const auto& c = px[static_cast<size_t>(y) * w + x];
                sum += 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b;
                ++cnt;
            }
        }
        return cnt > 0u ? static_cast<float>(sum / cnt) : 0.0f;
    }

    bool TestCpuLightFunctionDomain() {
        std::cout << "[S22_CPU] Running CPU LightFunction Domain tests...\n";
        bool ok = true;

        // 1. Domain validation & LightVector legality
        {
            const auto spotDoc = MakeWindowSplitSpotGraph();
            const auto dirDoc = MakeDirectionalWindowGraph();
            const auto pointDoc = MakePointOctahedralCausticGraph();

            MaterialGraphIR ir{};
            MaterialGraphDiagnostic diag{};
            const bool spotValOk = MaterialGraph::Validate(spotDoc, ir, &diag);
            ok &= Check(spotValOk, "Spot LightFunction graph must validate: " + diag.Message);
            ok &= Check(!IsLightFunctionTimeVarying(spotDoc),
                        "Static Spot LightFunction graph must report IsLightFunctionTimeVarying=false");

            const bool dirValOk = MaterialGraph::Validate(dirDoc, ir, &diag);
            ok &= Check(dirValOk, "Directional LightFunction graph with LightVector must validate: " + diag.Message);
            ok &= Check(!IsLightFunctionTimeVarying(dirDoc),
                        "Static Directional LightFunction graph must report IsLightFunctionTimeVarying=false");

            const bool ptValOk = MaterialGraph::Validate(pointDoc, ir, &diag);
            ok &= Check(ptValOk, "Point animated LightFunction graph must validate: " + diag.Message);
            ok &= Check(IsLightFunctionTimeVarying(pointDoc),
                        "Point LightFunction with InputTime must report IsLightFunctionTimeVarying=true");

            // Forbidden output pin in LightFunction (Normal / WorldPositionOffset)
            MaterialGraphDocument badOut = MaterialGraph::Create("BadLFOutput");
            badOut.Domain = "LightFunction";
            badOut.Nodes[0].Inputs.push_back({ "Normal", MaterialValueType::Float3,
                MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 1.0f } }, {} });
            MaterialGraphNode c{};
            c.ID = 2;
            c.Type = "Constant";
            c.Properties.push_back({ "value", MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 1.0f } }, {} });
            c.Outputs.push_back({ "value", MaterialValueType::Float3, std::nullopt });
            badOut.Nodes.push_back(c);
            badOut.Connections.push_back({ { 2, "value" }, { 1, "Normal" } });
            ok &= Check(!MaterialGraph::Validate(badOut, ir, &diag) && diag.Code == "MG_DOMAIN_ILLEGAL_OUTPUT",
                        "LightFunction writing Normal must fail with MG_DOMAIN_ILLEGAL_OUTPUT");

            // LightVector forbidden outside LightFunction (e.g. Surface)
            MaterialGraphDocument badSurface = MaterialGraph::Create("SurfaceUsingLightVector");
            badSurface.Domain = "Surface";
            MaterialGraphNode lv{};
            lv.ID = 2;
            lv.Type = "LightVector";
            lv.Outputs.push_back({ "vector", MaterialValueType::Float3, std::nullopt });
            lv.Outputs.push_back({ "uv", MaterialValueType::Float2, std::nullopt });
            badSurface.Nodes.push_back(lv);
            badSurface.Connections.push_back({ { 2, "vector" }, { 1, "BaseColor" } });
            ok &= Check(!MaterialGraph::Validate(badSurface, ir, &diag),
                        "LightVector in Surface domain must fail MaterialGraph::Validate");
        }

        // 2. Dual DXIL & SPIR-V compute compilation + zero Vulkan binding collisions
        {
            const std::filesystem::path shaderDir = std::filesystem::path(KITE_SOURCE_DIR) / "Engine" / "Resources" / "Shaders";
            RHI::RHIShaderLibrary::Get().SetShaderRootDirectory(shaderDir.string());
            ok &= Check(RHI::RHIShaderCompiler::Get().Init(), "RHIShaderCompiler::Init failed");

            const auto staticDoc = MakeDirectionalWindowGraph("CompileStaticLF");
            const auto animDoc = MakePointOctahedralCausticGraph("CompileAnimLF");

            for (auto fmt : { RHI::RHIShaderFormat::DXIL, RHI::RHIShaderFormat::SPIRV }) {
                CompiledMaterialGraphProgram staticProg{}, animProg{};
                MaterialGraphDiagnostic diag{};
                ok &= Check(MaterialGraphProgram::Compile(staticDoc, fmt, staticProg, &diag),
                            "Static LightFunction compile failed: " + diag.Message);
                ok &= Check(staticProg.LightFunctionCompute.IsValid() &&
                            !staticProg.Vertex.IsValid() && !staticProg.Fragment.IsValid() &&
                            !staticProg.LightFunctionUsesTime,
                            "Static LightFunction must produce only LightFunctionCompute with UsesTime=false");

                ok &= Check(MaterialGraphProgram::Compile(animDoc, fmt, animProg, &diag),
                            "Animated LightFunction compile failed: " + diag.Message);
                ok &= Check(animProg.LightFunctionCompute.IsValid() && animProg.LightFunctionUsesTime,
                            "Animated LightFunction must produce LightFunctionCompute with UsesTime=true");

                std::string collision;
                ok &= Check(!CustomShaderInterface::HasVulkanBindingCollision(animProg.Reflection, collision),
                            "LightFunction SPIR-V reflection must have 0 Vulkan binding collisions: " + collision);
            }
            RHI::RHIShaderCompiler::Get().Shutdown();
        }

        // 3. Component YAML persistence + Cooker M020 validation
        {
            Scene src;
            auto eDir = src.CreateEntity("SunLight");
            auto& dlc = eDir.AddComponent<DirectionalLightComponent>();
            dlc.LightFunctionMaterialPath = "materials/LF_Clouds.kiteasset";
            auto ePt = src.CreateEntity("PointLight");
            auto& plc = ePt.AddComponent<PointLightComponent>();
            plc.LightFunctionMaterialPath = "materials/LF_Caustic.kiteasset";
            auto eSp = src.CreateEntity("SpotLight");
            auto& slc = eSp.AddComponent<SpotLightComponent>();
            slc.LightFunctionMaterialPath = "materials/LF_Window.kiteasset";

            const std::string yaml = SceneSerializer(&src).SerializeToString();
            Scene dst;
            ok &= Check(SceneSerializer(&dst).DeserializeFromString(yaml),
                        "SceneSerializer YAML round-trip deserialize failed");
            if (auto rd = dst.GetEntityByUUID(eDir.GetUUID()); rd && rd.HasComponent<DirectionalLightComponent>()) {
                ok &= Check(rd.GetComponent<DirectionalLightComponent>().LightFunctionMaterialPath == "materials/LF_Clouds.kiteasset",
                            "DirectionalLightComponent.LightFunctionMaterialPath round-trip mismatch");
            } else {
                ok &= Check(false, "Missing DirectionalLightComponent after round-trip");
            }
            if (auto rp = dst.GetEntityByUUID(ePt.GetUUID()); rp && rp.HasComponent<PointLightComponent>()) {
                ok &= Check(rp.GetComponent<PointLightComponent>().LightFunctionMaterialPath == "materials/LF_Caustic.kiteasset",
                            "PointLightComponent.LightFunctionMaterialPath round-trip mismatch");
            } else {
                ok &= Check(false, "Missing PointLightComponent after round-trip");
            }
            if (auto rs = dst.GetEntityByUUID(eSp.GetUUID()); rs && rs.HasComponent<SpotLightComponent>()) {
                ok &= Check(rs.GetComponent<SpotLightComponent>().LightFunctionMaterialPath == "materials/LF_Window.kiteasset",
                            "SpotLightComponent.LightFunctionMaterialPath round-trip mismatch");
            } else {
                ok &= Check(false, "Missing SpotLightComponent after round-trip");
            }

            // Cooker M020: assigning Surface-domain material to SpotLight LightFunction must emit M020 Error.
            const std::filesystem::path tempRoot = std::filesystem::temp_directory_path() / "kite_s22_m020_lint_test";
            std::filesystem::remove_all(tempRoot);
            std::filesystem::create_directories(tempRoot / "assets" / "materials");

            MaterialGraphDocument surfMat = MaterialGraph::Create("BadSurfaceAsLightFunction");
            surfMat.Domain = "Surface";
            MaterialGraphDiagnostic saveErr{};
            ok &= Check(MaterialGraph::Save(tempRoot / "assets" / "materials" / "BadSurfaceLF.kiteasset", surfMat, &saveErr),
                        "Failed saving Surface material for M020 test: " + saveErr.Message);

            Scene lintScene;
            auto spEnt = lintScene.CreateEntity("BadSpot");
            spEnt.AddComponent<SpotLightComponent>().LightFunctionMaterialPath = "materials/BadSurfaceLF.kiteasset";
            {
                std::ofstream scOut(tempRoot / "assets" / "Main.kitescene");
                scOut << SceneSerializer(&lintScene).SerializeToString();
            }

            auto proj = std::make_shared<Project>();
            proj->GetConfig().SchemaVersion = ProjectConfig::CurrentSchemaVersion;
            proj->GetConfig().Name = "S22LintFixture";
            proj->GetConfig().AssetDirectory = "assets";
            proj->GetConfig().StartScene = "Main.kitescene";
            proj->GetConfig().DefaultCookProfile = "Shipping";
            proj->GetConfig().CookProfiles = ProjectConfig::MakeDefaultCookProfiles();
            const std::filesystem::path projPath = tempRoot / "S22LintFixture.kiteproj";
            ok &= Check(ProjectSerializer(proj).Serialize(projPath), "Failed serializing temp project");

            CookSnapshot snap{};
            CookGraph graph{};
            CookGraphBuildOptions cookOpts{};
            cookOpts.ValidateScriptSymbols = false;
            ok &= Check(CookGraphBuilder::BuildFromProject(projPath, snap, graph, cookOpts),
                        "CookGraphBuilder::BuildFromProject failed");

            AssetLintOptions lintOpts{};
            lintOpts.ValidateTextures = false;
            lintOpts.ValidateNaniteGeometry = false;
            lintOpts.ValidateLightingAndColorAssets = false;
            lintOpts.ValidateM37ShaderPrewarm = false;
            const auto report = AssetLinter::LintSnapshot(snap, graph, lintOpts);
            bool hasM020 = false;
            for (const auto& d : report.Diagnostics) {
                if (d.Code == "M020" && d.Severity == CookGraphDiagnosticSeverity::Error) {
                    hasM020 = true;
                }
            }
            ok &= Check(hasM020, "Cooker AssetLinter must emit M020 Error when Surface material is assigned to LightFunctionMaterialPath");
            std::filesystem::remove_all(tempRoot);
        }

        return ok;
    }

    void CleanupGpuSubsystems() {
        RenderService::Get().Shutdown();
        JobSystem::Shutdown();
        RHI::RHIShaderCompiler::Get().Shutdown();
        RHI::RHIDevice::Get().Shutdown();
    }

    bool TestGpuLightFunctionDomain(RHI::RHIType backend, const char* tag, bool enableValidation, bool heavyPerfMode) {
        std::cout << "[S22_GPU] Running GPU LightFunction Domain tests on " << tag
                  << (heavyPerfMode ? " (perf no-validation mode)" : " (validation mode)") << "...\n";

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
            std::cerr << "[FAIL] " << tag << ": Bindless space9 required for S22 GPU test\n";
            CleanupGpuSubsystems();
            return false;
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

        auto* renderer = svc.GetSceneRendererForTest();
        auto& progCache = renderer->GetCustomProgramCache();

        const std::string spotWinPath = "mem://s22_spot_window.kiteasset";
        const std::string dirWinPath = "mem://s22_dir_window.kiteasset";
        const std::string ptCausticPath = "mem://s22_point_caustic.kiteasset";
        const std::string invalidSurfPath = "mem://s22_invalid_surface.kiteasset";

        progCache.SetPublishedMaterialGraph(spotWinPath, MakeWindowSplitSpotGraph());
        progCache.SetPublishedMaterialGraph(dirWinPath, MakeDirectionalWindowGraph());
        progCache.SetPublishedMaterialGraph(ptCausticPath, MakePointOctahedralCausticGraph());
        {
            auto badSurf = MaterialGraph::Create("S22InvalidSurface");
            badSurf.Domain = "Surface";
            progCache.SetPublishedMaterialGraph(invalidSurfPath, badSurf);
        }

        std::vector<std::string> anim12Paths;
        for (uint32_t i = 0u; i < 12u; ++i) {
            std::string p = "mem://s22_anim_slot_" + std::to_string(i) + ".kiteasset";
            progCache.SetPublishedMaterialGraph(p, MakePointOctahedralCausticGraph("Anim" + std::to_string(i), 0.3f * i));
            anim12Paths.push_back(std::move(p));
        }

        constexpr uint32_t kW = 128u, kH = 128u;
        RHI::RHITexture colTex, depTex;
        auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S22Col");
        colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
        ok &= Check(colTex.Init(colDesc) &&
                    depTex.Init(RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S22Dep")),
                    std::string(tag) + ": RenderTarget init failed");

        auto floorMesh = RHI::RHIMesh::CreatePlane(24.0f, 24.0f, 8u, 8u);
        auto cubeMesh = RHI::RHIMesh::CreateCube(1.5f);
        ok &= Check(floorMesh && floorMesh->IsValid() && cubeMesh && cubeMesh->IsValid(),
                    std::string(tag) + ": Floor/cube mesh init failed");
        auto floorView = floorMesh->CaptureView();
        auto cubeView = cubeMesh->CaptureView();

        RHI::RHIMaterialDesc whiteDesc{};
        whiteDesc.Name = "S22WhiteMatte";
        whiteDesc.ShadingModel = RHI::RHIShadingModel::SolidColor;
        whiteDesc.BaseColor = { 1.0f, 1.0f, 1.0f, 1.0f };
        whiteDesc.Roughness = 0.9f;
        whiteDesc.Metallic = 0.0f;
        auto whiteMat = std::make_shared<RHI::RHIMaterial>(whiteDesc);

        PerspectiveCamera floorCam;
        floorCam.SetPerspective(90.0f, 1.0f, 0.1f, 100.0f);
        floorCam.SetViewMatrix(
            glm::lookAt(glm::vec3(0.0f, 6.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f)),
            glm::vec3(0.0f, 6.0f, 0.0f));

        auto buildFloorWorld = [&](float sunIntensity, float sceneTime = 0.0f) {
            RenderWorld w{};
            w.SceneTime = sceneTime;
            w.Skybox.Authored = true;
            w.Skybox.Enabled = false;
            w.Skybox.EnvironmentLighting = false;

            RenderMeshRecord rec{};
            rec.NativeMesh = floorMesh;
            rec.NativeView = floorView;

            RenderMaterialRecord mr{};
            mr.RHIMaterialAsset = whiteMat;
            mr.MaterialUUID = 9101ull;
            mr.PatternMode = 3;
            mr.AlbedoColor = { 1.0f, 1.0f, 1.0f, 1.0f };
            mr.Roughness = 0.9f;
            mr.Metallic = 0.0f;

            RenderMeshInstance inst{};
            inst.EntityID = 1u;
            inst.StableUUID = 1ull;
            inst.WorldTransform = glm::mat4(1.0f);
            inst.PrevWorldTransform = glm::mat4(1.0f);
            inst.CastsShadows = false;
            w.EmplaceMeshInstance(inst, std::move(rec), std::move(mr));

            RenderDirectionalLight sun{};
            sun.Direction = { 0.0f, 1.0f, 0.0f };
            sun.Color = { 1.0f, 1.0f, 1.0f };
            sun.Intensity = sunIntensity;
            sun.AmbientIntensity = 0.0f;
            sun.CastsShadows = false;
            w.DirectionalLight = sun;
            w.Camera.Position = floorCam.GetPosition();
            return w;
        };

        auto baseSettings = [&](GeometryVisibilityMode route = GeometryVisibilityMode::VisibilityIndexed, bool enableShadows = false) {
            SceneRenderSettings s = TestSupport::MakeMinimalRenderSettings();
            s.EnableClusteredLighting = true;
            s.EnableBindlessMaterials = true;
            s.EnableShadows = enableShadows;
            s.EnableVirtualShadowMaps = enableShadows;
            s.EnableTAA = false;
            s.EnableSkybox = false;
            s.EnablePhysicalAtmosphere = false;
            s.EnableDynamicSkyIBL = false;
            s.EnableVolumetricFog = false;
            s.EnableToneMapping = true;
            s.ToneMappingMode = 3; // Linear bypass
            s.Exposure = 1.0f;
            s.ClearColor = { 0.0f, 0.0f, 0.0f, 1.0f };
            s.GeometryRouteMode = route;
            return s;
        };

        uint64_t frameNum = 100ull;

        if (!heavyPerfMode) {
            // 1. [LF_SPOT_WINDOW] + static cache skip on frame 2 (Vis & Forward)
            for (auto route : { GeometryVisibilityMode::VisibilityIndexed, GeometryVisibilityMode::CPUForward }) {
                RenderWorld w = buildFloorWorld(0.0f, 0.0f);
                RenderSpotLight sp{};
                sp.EntityID = 101u;
                sp.Position = { 0.0f, 3.0f, 0.0f };
                sp.Direction = { 0.0f, -1.0f, 0.0f };
                sp.InnerAngle = 55.0f;
                sp.OuterAngle = 65.0f;
                sp.Range = 15.0f;
                sp.Intensity = 2.0f;
                sp.Color = { 1.0f, 1.0f, 1.0f };
                sp.LightFunctionMaterialPath = spotWinPath;
                w.SpotLights.push_back(sp);

                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = kW;
                req.Height = kH;
                req.Camera = floorCam;
                req.Settings = baseSettings(route);
                req.ColorTarget = &colTex;
                req.DepthTarget = &depTex;
                req.ViewInstanceKey = 0x532201ull + static_cast<uint64_t>(route);
                req.CameraCut = true;
                req.ProfilerFrameIndex = frameNum++;

                ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                            std::string(tag) + ": Spot frame 0 failed");
                const auto tele0 = renderer->GetLastLightFunctionAtlasTelemetry();
                std::vector<glm::vec4> px;
                ok &= Check(ReadbackColorTextureRGBA8(colTex, px), std::string(tag) + ": Spot readback failed");
                const float leftLuma = MeanLumaRegion(px, kW, 24u, 54u, 44u, 74u);
                const float rightLuma = MeanLumaRegion(px, kW, 84u, 54u, 104u, 74u);
                std::cout << "[LF_SPOT_WINDOW] " << tag
                          << (route == GeometryVisibilityMode::VisibilityIndexed ? " Vis" : " Fwd")
                          << " left=" << leftLuma << " right=" << rightLuma
                          << " active=" << tele0.ActiveSlots << " rendered=" << tele0.RenderedThisFrame << "\n";
                ok &= Check(rightLuma > 0.20f && rightLuma > std::max(leftLuma, 1e-4f) * 4.0f,
                            std::string(tag) + ": Spot LightFunction right half must shine brightly through window cookie while left is masked");

                // Frame 1 with same static material: must reuse cached atlas slot without compute re-dispatch.
                if (route == GeometryVisibilityMode::VisibilityIndexed) {
                    req.CameraCut = false;
                    req.ProfilerFrameIndex = frameNum++;
                    ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                                std::string(tag) + ": Spot frame 1 failed");
                    const auto tele1 = renderer->GetLastLightFunctionAtlasTelemetry();
                    ok &= Check(tele1.ActiveSlots == 1u && tele1.StaticSlots == 1u &&
                                tele1.RenderedThisFrame == 0u && tele1.CacheHitSkippedCount == 1u,
                                std::string(tag) + ": Static LightFunction must be skipped via atlas cache on steady frame");
                }
                renderer->RetireView(req.ViewInstanceKey);
            }

            // 2. [LF_DIRECTIONAL_WINDOW] (Vis & Forward)
            for (auto route : { GeometryVisibilityMode::VisibilityIndexed, GeometryVisibilityMode::CPUForward }) {
                RenderWorld w = buildFloorWorld(1.0f, 0.0f);
                w.DirectionalLight->CookieScale = 24.0f;
                w.DirectionalLight->LightFunctionMaterialPath = dirWinPath;

                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = kW;
                req.Height = kH;
                req.Camera = floorCam;
                req.Settings = baseSettings(route);
                req.ColorTarget = &colTex;
                req.DepthTarget = &depTex;
                req.ViewInstanceKey = 0x532202ull + static_cast<uint64_t>(route);
                req.CameraCut = true;
                req.ProfilerFrameIndex = frameNum++;

                ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                            std::string(tag) + ": Directional LightFunction failed");
                std::vector<glm::vec4> px;
                ok &= Check(ReadbackColorTextureRGBA8(colTex, px), std::string(tag) + ": Dir readback failed");
                const float leftLuma = MeanLumaRegion(px, kW, 24u, 54u, 44u, 74u);
                const float rightLuma = MeanLumaRegion(px, kW, 84u, 54u, 104u, 74u);
                std::cout << "[LF_DIRECTIONAL_WINDOW] " << tag
                          << (route == GeometryVisibilityMode::VisibilityIndexed ? " Vis" : " Fwd")
                          << " left=" << leftLuma << " right=" << rightLuma << "\n";
                ok &= Check(rightLuma > 0.20f && rightLuma > std::max(leftLuma, 1e-4f) * 3.0f,
                            std::string(tag) + ": Directional LightFunction tiled cookie must light right half vs left half");
                renderer->RetireView(req.ViewInstanceKey);
            }

            // 3. [LF_POINT_OCTAHEDRAL_CAUSTIC] animated t=0 vs t=pi/4 (Vis & Forward)
            for (auto route : { GeometryVisibilityMode::VisibilityIndexed, GeometryVisibilityMode::CPUForward }) {
                RenderWorld w = buildFloorWorld(0.0f, 0.0f);
                RenderPointLight pt{};
                pt.EntityID = 201u;
                pt.Position = { 0.0f, 2.5f, 0.0f };
                pt.Color = { 1.0f, 1.0f, 1.0f };
                pt.Intensity = 2.0f;
                pt.Radius = 15.0f;
                pt.LightFunctionMaterialPath = ptCausticPath;
                w.PointLights.push_back(pt);

                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = kW;
                req.Height = kH;
                req.Camera = floorCam;
                req.Settings = baseSettings(route);
                req.ColorTarget = &colTex;
                req.DepthTarget = &depTex;
                req.ViewInstanceKey = 0x532203ull + static_cast<uint64_t>(route);
                req.CameraCut = true;
                req.ProfilerFrameIndex = frameNum++;

                ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                            std::string(tag) + ": Point t=0 failed");
                const auto tele0 = renderer->GetLastLightFunctionAtlasTelemetry();
                std::vector<glm::vec4> px0;
                ok &= Check(ReadbackColorTextureRGBA8(colTex, px0), std::string(tag) + ": Point t=0 readback failed");
                const float r0 = MeanLumaRegion(px0, kW, 84u, 54u, 104u, 74u);
                const float l0 = MeanLumaRegion(px0, kW, 24u, 54u, 44u, 74u);

                w.SceneTime = 1.570796f; // ang = pi -> target flips from +X to -X
                req.CameraCut = false;
                req.ProfilerFrameIndex = frameNum++;
                ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                            std::string(tag) + ": Point t=pi/2 failed");
                const auto tele1 = renderer->GetLastLightFunctionAtlasTelemetry();
                std::vector<glm::vec4> px1;
                ok &= Check(ReadbackColorTextureRGBA8(colTex, px1), std::string(tag) + ": Point t=pi/2 readback failed");
                const float r1 = MeanLumaRegion(px1, kW, 84u, 54u, 104u, 74u);
                const float l1 = MeanLumaRegion(px1, kW, 24u, 54u, 44u, 74u);

                std::cout << "[LF_POINT_OCTAHEDRAL_CAUSTIC] " << tag
                          << (route == GeometryVisibilityMode::VisibilityIndexed ? " Vis" : " Fwd")
                          << " t0=(" << l0 << "," << r0 << ") t1=(" << l1 << "," << r1 << ")\n";
                ok &= Check(tele0.AnimatedSlots == 1u && tele0.AnimatedRenderedThisFrame == 1u &&
                            tele1.AnimatedRenderedThisFrame == 1u,
                            std::string(tag) + ": Animated Point LightFunction must update every frame");
                ok &= Check(r0 > std::max(l0, 1e-4f) * 2.5f && l1 > std::max(r1, 1e-4f) * 2.5f,
                            std::string(tag) + ": Animated octahedral caustic must shift brightness from +X to -X over time");
                renderer->RetireView(req.ViewInstanceKey);
            }

            // 4. [LF_VSM_UNCHANGED] SpotLight + VSM caster + LightFunction
            {
                RenderWorld w = buildFloorWorld(0.0f, 0.0f);
                RenderMeshRecord cubeRec{};
                cubeRec.NativeMesh = cubeMesh;
                cubeRec.NativeView = cubeView;
                w.MeshTable.push_back(cubeRec);
                RenderMeshInstance caster{};
                caster.EntityID = 301u;
                caster.StableUUID = 301ull;
                caster.WorldTransform = glm::translate(glm::mat4(1.0f), { 1.5f, 1.5f, 0.0f });
                caster.PrevWorldTransform = caster.WorldTransform;
                caster.MeshIndex = 1u;
                caster.MaterialIndex = 0u;
                caster.CastsShadows = true;
                w.Meshes.push_back(caster);

                RenderSpotLight sp{};
                sp.EntityID = 302u;
                sp.Position = { 0.0f, 5.0f, 0.0f };
                sp.Direction = { 0.0f, -1.0f, 0.0f };
                sp.InnerAngle = 60.0f;
                sp.OuterAngle = 70.0f;
                sp.Range = 20.0f;
                sp.Intensity = 30.0f;
                sp.Color = { 1.0f, 1.0f, 1.0f };
                sp.Shadows.CastShadows = true;
                sp.LightFunctionMaterialPath = spotWinPath;
                w.SpotLights.push_back(sp);

                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = kW;
                req.Height = kH;
                req.Camera = floorCam;
                req.Settings = baseSettings(GeometryVisibilityMode::VisibilityIndexed, true);
                req.ColorTarget = &colTex;
                req.DepthTarget = &depTex;
                req.ViewInstanceKey = 0x532204ull;
                req.CameraCut = true;
                req.ProfilerFrameIndex = frameNum++;

                ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                            std::string(tag) + ": VSM + LightFunction render failed");
                const auto tele = renderer->GetLastLightFunctionAtlasTelemetry();
                ok &= Check(tele.ActiveSlots == 1u && tele.RenderedThisFrame == 1u,
                            std::string(tag) + ": VSM render must keep LightFunctionAtlas operational");
                std::cout << "[LF_VSM_UNCHANGED] " << tag << " VSM+LF succeeded cleanly\n";
                renderer->RetireView(req.ViewInstanceKey);
            }

            // 5. [LF_ROUND_ROBIN_CAP] 12 animated lights -> 8 rendered / 4 deferred round-robin
            {
                RenderWorld w = buildFloorWorld(0.0f, 0.0f);
                for (uint32_t i = 0u; i < 12u; ++i) {
                    RenderPointLight pt{};
                    pt.EntityID = 400u + i;
                    pt.Position = { -5.0f + 0.9f * i, 2.0f, 0.0f };
                    pt.Color = { 1.0f, 1.0f, 1.0f };
                    pt.Intensity = 2.0f;
                    pt.Radius = 6.0f;
                    pt.LightFunctionMaterialPath = anim12Paths[i];
                    w.PointLights.push_back(pt);
                }

                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = kW;
                req.Height = kH;
                req.Camera = floorCam;
                req.Settings = baseSettings(GeometryVisibilityMode::VisibilityIndexed);
                req.ColorTarget = &colTex;
                req.DepthTarget = &depTex;
                req.ViewInstanceKey = 0x532205ull;

                for (uint32_t f = 0u; f < 3u; ++f) {
                    w.SceneTime = 0.2f * static_cast<float>(f);
                    req.CameraCut = (f == 0u);
                    req.ProfilerFrameIndex = frameNum++;
                    ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                                std::string(tag) + ": 12-animated round-robin render failed");
                    const auto tele = renderer->GetLastLightFunctionAtlasTelemetry();
                    ok &= Check(tele.ActiveSlots == 12u && tele.AnimatedSlots == 12u &&
                                tele.AnimatedRenderedThisFrame == 8u && tele.DeferredRoundRobinCount == 4u,
                                std::string(tag) + ": 12 animated lights must enforce 8/frame cap with 4 deferred round-robin (got " +
                                std::to_string(tele.AnimatedRenderedThisFrame) + "/" + std::to_string(tele.DeferredRoundRobinCount) + ")");
                }
                std::cout << "[LF_ROUND_ROBIN_CAP] " << tag << " active=12 rendered=8 deferred=4 verified across 3 frames\n";
                renderer->RetireView(req.ViewInstanceKey);
            }

            // 6. [LF_INVALID_DOMAIN_FALLBACK] Surface material assigned to LightFunction -> fallback unmasked white
            {
                RenderWorld w = buildFloorWorld(0.0f, 0.0f);
                RenderSpotLight sp{};
                sp.EntityID = 501u;
                sp.Position = { 0.0f, 3.0f, 0.0f };
                sp.Direction = { 0.0f, -1.0f, 0.0f };
                sp.InnerAngle = 55.0f;
                sp.OuterAngle = 65.0f;
                sp.Range = 15.0f;
                sp.Intensity = 2.0f;
                sp.Color = { 1.0f, 1.0f, 1.0f };
                sp.LightFunctionMaterialPath = invalidSurfPath;
                w.SpotLights.push_back(sp);

                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = kW;
                req.Height = kH;
                req.Camera = floorCam;
                req.Settings = baseSettings(GeometryVisibilityMode::VisibilityIndexed);
                req.ColorTarget = &colTex;
                req.DepthTarget = &depTex;
                req.ViewInstanceKey = 0x532206ull;
                req.CameraCut = true;
                req.ProfilerFrameIndex = frameNum++;

                ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                            std::string(tag) + ": Invalid-domain fallback render failed");
                const auto tele = renderer->GetLastLightFunctionAtlasTelemetry();
                std::vector<glm::vec4> px;
                ok &= Check(ReadbackColorTextureRGBA8(colTex, px), std::string(tag) + ": Fallback readback failed");
                const float centerLuma = MeanLumaRegion(px, kW, 56u, 56u, 72u, 72u);
                std::cout << "[LF_INVALID_DOMAIN_FALLBACK] " << tag
                          << " invalidCount=" << tele.InvalidMaterialCount
                          << " centerLuma=" << centerLuma << "\n";
                ok &= Check(tele.InvalidMaterialCount >= 1u && centerLuma > 0.20f,
                            std::string(tag) + ": Invalid LightFunction domain must increment InvalidMaterialCount and fall back to white illumination");
                renderer->RetireView(req.ViewInstanceKey);
            }
        }

        // 7. [LF_8_ANIMATED_PERF_BUDGET] 8 active 512x512 animated slots GPU timing
        {
            RenderWorld w = buildFloorWorld(0.0f, 0.0f);
            for (uint32_t i = 0u; i < 8u; ++i) {
                RenderPointLight pt{};
                pt.EntityID = 600u + i;
                pt.Position = { -3.5f + 1.0f * i, 2.5f, 0.0f };
                pt.Color = { 1.0f, 1.0f, 1.0f };
                pt.Intensity = 4.0f;
                pt.Radius = 8.0f;
                pt.LightFunctionMaterialPath = anim12Paths[i];
                w.PointLights.push_back(pt);
            }

            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = floorCam;
            req.Settings = baseSettings(GeometryVisibilityMode::VisibilityIndexed);
            req.ColorTarget = &colTex;
            req.DepthTarget = &depTex;
            req.ViewInstanceKey = 0x532207ull;

            const int iterations = heavyPerfMode ? 12 : 5;
            double sumPassMs = 0.0;
            uint32_t samples = 0u;
            for (int f = 0; f < iterations; ++f) {
                w.SceneTime = 0.12f * static_cast<float>(f);
                req.CameraCut = (f == 0);
                req.ProfilerFrameIndex = frameNum++;
                ok &= Check(svc.RenderView(w, req).Success && device.WaitIdle(15000u),
                            std::string(tag) + ": 8-animated perf frame failed");
                renderer->ConsumeReadyGPUTimestamps();
                if (f >= 2) {
                    const auto& tf = renderer->GetLastGPUTimingFrame();
                    for (const auto& pass : tf.Passes) {
                        if (pass.Name == "LightFunctionAtlas") {
                            sumPassMs += pass.Milliseconds;
                            ++samples;
                        }
                    }
                }
            }
            const auto tele = renderer->GetLastLightFunctionAtlasTelemetry();
            const double totalMs = samples > 0u ? (sumPassMs / static_cast<double>(samples)) : 0.0;
            const double perSlotMs = totalMs / 8.0;
            std::cout << "[LF_8_ANIMATED_PERF_BUDGET] " << tag
                      << " rendered=" << tele.AnimatedRenderedThisFrame
                      << " samples=" << samples
                      << " totalGpuMs=" << totalMs
                      << " perSlotGpuMs=" << perSlotMs << "\n";
            ok &= Check(tele.AnimatedRenderedThisFrame == 8u,
                        std::string(tag) + ": Expected 8 animated slots rendered per frame");
            if (heavyPerfMode && backend == RHI::RHIType::Direct3D12 && samples > 0u) {
                ok &= Check(perSlotMs <= 0.10,
                            std::string(tag) + ": Per-slot LightFunction GPU time exceeded 0.10 ms budget (" +
                            std::to_string(perSlotMs) + " ms)");
            }
            renderer->RetireView(0x532207ull);
        }

        const uint64_t valAfter = RHI::GetRHIValidationErrorCount();
        ok &= Check(valAfter == valBefore,
                    std::string(tag) + ": Expected 0 new RHI validation errors (got " +
                    std::to_string(valAfter - valBefore) + ")");

        colTex.Shutdown();
        depTex.Shutdown();
        floorMesh.reset();
        cubeMesh.reset();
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
        ok &= TestCpuLightFunctionDomain();
    }
    if (runGpu) {
        const bool heavyPerf = !enableValidation;
        ok &= TestGpuLightFunctionDomain(RHI::RHIType::Direct3D12, "D3D12", enableValidation, heavyPerf);
        ok &= TestGpuLightFunctionDomain(RHI::RHIType::Vulkan, "Vulkan", enableValidation, heavyPerf);
    }

    if (ok) {
        std::cout << "[PASS] KiteM53LightFunctionDomainTests\n";
        return 0;
    }
    std::cerr << "[FAIL] KiteM53LightFunctionDomainTests\n";
    return 1;
}
