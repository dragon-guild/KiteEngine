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

#include <Kite/AssetLinter.hpp>
#include <Kite/CanvasMaterial.hpp>
#include <Kite/CanvasRenderPacket.hpp>
#include <Kite/CanvasRenderer.hpp>
#include <Kite/CookGraph.hpp>
#include <Kite/CustomShaderInterface.hpp>
#include <Kite/DecodedImage.hpp>
#include <Kite/Entity.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/ImageTextureCache.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/MaterialInstance.hpp>
#include <Kite/MaterialSurfaceShader.hpp>
#include <Kite/MaterialUIDomain.hpp>
#include <Kite/Package.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectSerializer.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneSerializer.hpp>
#include <Kite/SceneUISystem.hpp>
#include <Kite/UIComponents.hpp>
#include <Kite/UIMaterialResolver.hpp>
#include <Kite/UI/Canvas2D.hpp>
#include <Kite/UI/UIParser.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDescriptorPool.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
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

    MaterialGraphNode MakeParamNode(MaterialGraphDocument& doc,
                                    uint64_t id,
                                    const std::string& paramName,
                                    MaterialValueType type,
                                    std::vector<float> defaultVals) {
        bool exists = false;
        for (const auto& p : doc.Parameters) {
            if (p.Name == paramName) { exists = true; break; }
        }
        if (!exists) {
            doc.Parameters.push_back({ paramName, MaterialValue{ type, std::move(defaultVals) }, {} });
        }
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "ParameterRef";
        n.Attributes.push_back({ "parameter", paramName, {} });
        n.Outputs.push_back({ "value", type, std::nullopt });
        return n;
    }

    MaterialGraphNode MakeCustomHLSL(uint64_t id,
                                     std::vector<MaterialGraphPin> inputs,
                                     std::string code,
                                     MaterialValueType outType = MaterialValueType::Float3) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "CustomHLSL";
        n.Properties.push_back({ "code", std::move(code), {} });
        n.Inputs = std::move(inputs);
        n.Outputs.push_back({ "result", outType, std::nullopt });
        return n;
    }

    void EnsureOutputPin(MaterialGraphDocument& doc, const std::string& name, MaterialValueType type) {
        for (const auto& pin : doc.Nodes[0].Inputs) {
            if (pin.Name == name) return;
        }
        MaterialGraphPin p{};
        p.Name = name;
        p.Type = type;
        doc.Nodes[0].Inputs.push_back(std::move(p));
    }

    MaterialGraphDocument MakeHealthBarUIGraph(const std::string& name = "UI_HealthBar") {
        MaterialGraphDocument doc = MaterialGraph::Create(name);
        doc.Domain = "UI";
        doc.SurfaceType = "Transparent";
        doc.BlendMode = "Translucent";
        EnsureOutputPin(doc, "Opacity", MaterialValueType::Float);

        MaterialGraphNode uv{};
        uv.ID = 2;
        uv.Type = "InputUV";
        uv.Outputs.push_back({ "uv", MaterialValueType::Float2, std::nullopt });
        doc.Nodes.push_back(std::move(uv));

        doc.Nodes.push_back(MakeParamNode(doc, 3, "FillAmount", MaterialValueType::Float, { 0.75f }));

        MaterialGraphNode timeNode{};
        timeNode.ID = 4;
        timeNode.Type = "InputTime";
        timeNode.Outputs.push_back({ "time", MaterialValueType::Float, std::nullopt });
        doc.Nodes.push_back(std::move(timeNode));

        MaterialGraphPin uvPin{ "uv", MaterialValueType::Float2, MaterialValue{ MaterialValueType::Float2, { 0.5f, 0.5f } }, {} };
        MaterialGraphPin fillPin{ "fillAmount", MaterialValueType::Float, MaterialValue{ MaterialValueType::Float, { 0.75f } }, {} };
        MaterialGraphPin timePin{ "timeSec", MaterialValueType::Float, MaterialValue{ MaterialValueType::Float, { 0.0f } }, {} };

        const std::string colCode =
            "float inside = ((uv).x <= fillAmount) ? 1.0 : 0.0;\n"
            "float pulse = 0.5 + 0.5 * sin(timeSec * 3.14159265);\n"
            "return lerp(float3(0.05, 0.05, 0.05), float3(0.15 + 0.7 * pulse, 0.85, 0.25), inside);\n";
        doc.Nodes.push_back(MakeCustomHLSL(5, { uvPin, fillPin, timePin }, colCode, MaterialValueType::Float3));

        const std::string opCode =
            "return ((uv).x <= fillAmount) ? 0.5 : 0.25;\n";
        doc.Nodes.push_back(MakeCustomHLSL(6, { uvPin, fillPin }, opCode, MaterialValueType::Float));

        doc.Connections.push_back({ { 2, "uv" }, { 5, "uv" } });
        doc.Connections.push_back({ { 3, "value" }, { 5, "fillAmount" } });
        doc.Connections.push_back({ { 4, "time" }, { 5, "timeSec" } });
        doc.Connections.push_back({ { 5, "result" }, { 1, "Emission" } });

        doc.Connections.push_back({ { 2, "uv" }, { 6, "uv" } });
        doc.Connections.push_back({ { 3, "value" }, { 6, "fillAmount" } });
        doc.Connections.push_back({ { 6, "result" }, { 1, "Opacity" } });
        return doc;
    }

    MaterialGraphDocument MakeSolidParamUIGraph(const std::string& name, const glm::vec3& defaultRgb, float opacity = 1.0f) {
        MaterialGraphDocument doc = MaterialGraph::Create(name);
        doc.Domain = "UI";
        doc.SurfaceType = "Transparent";
        doc.BlendMode = "Translucent";
        EnsureOutputPin(doc, "Opacity", MaterialValueType::Float);

        doc.Nodes.push_back(MakeParamNode(doc, 2, "Tint", MaterialValueType::Float3, { defaultRgb.r, defaultRgb.g, defaultRgb.b }));
        MaterialGraphNode op{};
        op.ID = 3;
        op.Type = "Constant";
        op.Properties.push_back({ "value", MaterialValue{ MaterialValueType::Float, { opacity } }, {} });
        op.Outputs.push_back({ "value", MaterialValueType::Float, std::nullopt });
        doc.Nodes.push_back(std::move(op));

        doc.Connections.push_back({ { 2, "value" }, { 1, "Emission" } });
        doc.Connections.push_back({ { 3, "value" }, { 1, "Opacity" } });
        return doc;
    }

    MaterialGraphDocument MakeTexturedUIGraph(const std::string& name, const std::string& texPath) {
        MaterialGraphDocument doc = MaterialGraph::Create(name);
        doc.Domain = "UI";
        doc.SurfaceType = "Transparent";
        doc.BlendMode = "Translucent";
        EnsureOutputPin(doc, "Opacity", MaterialValueType::Float);

        MaterialGraphNode uv{};
        uv.ID = 2;
        uv.Type = "InputUV";
        uv.Outputs.push_back({ "uv", MaterialValueType::Float2, std::nullopt });
        doc.Nodes.push_back(std::move(uv));

        MaterialGraphNode tex{};
        tex.ID = 3;
        tex.Type = "SampleTexture2D";
        tex.Properties.push_back({ "texturePath", texPath, {} });
        tex.Properties.push_back({ "colorSpace", std::string("sRGB"), {} });
        tex.Properties.push_back({ "sampler", std::string("LinearClamp"), {} });
        tex.Inputs.push_back({ "uv", MaterialValueType::Float2, MaterialValue{ MaterialValueType::Float2, { 0.5f, 0.5f } }, {} });
        tex.Outputs.push_back({ "rgba", MaterialValueType::Float4, std::nullopt });
        tex.Outputs.push_back({ "rgb", MaterialValueType::Float3, std::nullopt });
        tex.Outputs.push_back({ "a", MaterialValueType::Float, std::nullopt });
        doc.Nodes.push_back(std::move(tex));

        doc.Nodes.push_back(MakeParamNode(doc, 4, "Tint", MaterialValueType::Float3, { 1.0f, 1.0f, 1.0f }));

        MaterialGraphPin rgbPin{ "texRgb", MaterialValueType::Float3, MaterialValue{ MaterialValueType::Float3, { 1.0f, 1.0f, 1.0f } }, {} };
        MaterialGraphPin tintPin{ "tint", MaterialValueType::Float3, MaterialValue{ MaterialValueType::Float3, { 1.0f, 1.0f, 1.0f } }, {} };
        doc.Nodes.push_back(MakeCustomHLSL(5, { rgbPin, tintPin }, "return texRgb * tint;\n", MaterialValueType::Float3));

        doc.Connections.push_back({ { 2, "uv" }, { 3, "uv" } });
        doc.Connections.push_back({ { 3, "rgb" }, { 5, "texRgb" } });
        doc.Connections.push_back({ { 4, "value" }, { 5, "tint" } });
        doc.Connections.push_back({ { 5, "result" }, { 1, "Emission" } });
        doc.Connections.push_back({ { 3, "a" }, { 1, "Opacity" } });
        return doc;
    }

    RHI::RHIResourceLayout FromNRILayoutUI(nri::Layout layout) {
        switch (layout) {
            case nri::Layout::SHADER_RESOURCE:          return RHI::RHIResourceLayout::ShaderResource;
            case nri::Layout::SHADER_RESOURCE_STORAGE:  return RHI::RHIResourceLayout::ShaderResourceStorage;
            case nri::Layout::COLOR_ATTACHMENT:         return RHI::RHIResourceLayout::ColorAttachment;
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
        sdesc.SourcePath = "ui_readback_rgba8.hlsl";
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
                count, sizeof(glm::vec4), true, RHI::RHIMemoryLocation::Device, "UIReadbackGPU"))) {
            return false;
        }
        RHI::RHIBufferDesc hostDesc{};
        hostDesc.Size = static_cast<uint64_t>(count) * sizeof(glm::vec4);
        hostDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
        hostDesc.DebugName = "UIReadbackHost";
        if (!hostOut.Init(hostDesc)) return false;

        RHI::RHIDescriptorPool pool;
        RHI::RHIDescriptorPoolDesc poolDesc{};
        poolDesc.MaxDescriptorSets = 2u;
        poolDesc.MaxTextures = 2u;
        poolDesc.MaxStorageStructuredBuffers = 2u;
        poolDesc.DebugName = "UIReadbackPool";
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
        const auto curLayout = curState.has_value() ? FromNRILayoutUI(curState->layout) : RHI::RHIResourceLayout::ShaderResource;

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

    glm::vec4 SampleAvg(const std::vector<glm::vec4>& px, uint32_t w, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {
        glm::vec4 sum(0.0f);
        uint32_t cnt = 0u;
        for (uint32_t y = y0; y < y1; ++y) {
            for (uint32_t x = x0; x < x1; ++x) {
                sum += px[static_cast<size_t>(y) * w + x];
                ++cnt;
            }
        }
        return cnt > 0u ? (sum / static_cast<float>(cnt)) : glm::vec4(0.0f);
    }

    bool RunCpuTests() {
        bool ok = true;

        // 1. ValidateUIMaterialGraph: valid, illegal Surface pin, >16 texture budget
        {
            MaterialGraphDiagnostic diag{};
            const auto healthDoc = MakeHealthBarUIGraph();
            ok &= Check(ValidateUIMaterialGraph(healthDoc, &diag),
                        "Health bar UI graph must validate: " + diag.Message);
            ok &= Check(IsUIMaterialTimeVarying(healthDoc),
                        "Health bar UI graph with InputTime must be time-varying");

            MaterialGraphDocument badPin = MaterialGraph::Create("BadUISurfacePin");
            badPin.Domain = "UI";
            EnsureOutputPin(badPin, "WorldPositionOffset", MaterialValueType::Float3);
            MaterialGraphNode c{};
            c.ID = 2;
            c.Type = "Constant";
            c.Properties.push_back({ "value", MaterialValue{ MaterialValueType::Float3, { 1, 0, 0 } }, {} });
            c.Outputs.push_back({ "value", MaterialValueType::Float3, std::nullopt });
            badPin.Nodes.push_back(c);
            badPin.Connections.push_back({ { 2, "value" }, { 1, "WorldPositionOffset" } });
            ok &= Check(!ValidateUIMaterialGraph(badPin, &diag) && diag.Code == "MG_DOMAIN_ILLEGAL_OUTPUT",
                        "UI graph writing WorldPositionOffset must fail with MG_DOMAIN_ILLEGAL_OUTPUT");

            diag = {};
            MaterialGraphDocument tooManyTex = MaterialGraph::Create("TooManyUITex");
            tooManyTex.Domain = "UI";
            uint64_t prevId = 0u;
            std::string prevPin = "rgb";
            for (uint32_t i = 0; i < 17u; ++i) {
                const uint64_t texId = 10u + i;
                MaterialGraphNode t{};
                t.ID = texId;
                t.Type = "SampleTexture2D";
                t.Properties.push_back({ "texturePath", "textures/t" + std::to_string(i) + ".png", {} });
                t.Inputs.push_back({ "uv", MaterialValueType::Float2, MaterialValue{ MaterialValueType::Float2, { 0.0f, 0.0f } }, {} });
                t.Outputs.push_back({ "rgba", MaterialValueType::Float4, std::nullopt });
                t.Outputs.push_back({ "rgb", MaterialValueType::Float3, std::nullopt });
                t.Outputs.push_back({ "a", MaterialValueType::Float, std::nullopt });
                tooManyTex.Nodes.push_back(std::move(t));
                if (i == 0u) {
                    prevId = texId;
                    prevPin = "rgb";
                } else {
                    const uint64_t addId = 100u + i;
                    MaterialGraphNode add{};
                    add.ID = addId;
                    add.Type = "Add";
                    add.Inputs.push_back({ "a", MaterialValueType::Float3, MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f } }, {} });
                    add.Inputs.push_back({ "b", MaterialValueType::Float3, MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f } }, {} });
                    add.Outputs.push_back({ "result", MaterialValueType::Float3, std::nullopt });
                    tooManyTex.Nodes.push_back(std::move(add));
                    tooManyTex.Connections.push_back({ { prevId, prevPin }, { addId, "a" } });
                    tooManyTex.Connections.push_back({ { texId, "rgb" }, { addId, "b" } });
                    prevId = addId;
                    prevPin = "result";
                }
            }
            tooManyTex.Connections.push_back({ { prevId, prevPin }, { 1, "Emission" } });
            ok &= Check(!ValidateUIMaterialGraph(tooManyTex, &diag) && diag.Code == "MG_UI_TEXTURE_BUDGET",
                        "UI graph with 17 textures must fail with MG_UI_TEXTURE_BUDGET (got code='" + diag.Code + "' msg='" + diag.Message + "')");
        }

        // 2. Dual DXIL & SPIR-V compile + zero Vulkan collisions + <= 64 root DWORDs
        {
            const std::filesystem::path shaderDir = std::filesystem::path(KITE_SOURCE_DIR) / "Engine" / "Resources" / "Shaders";
            RHI::RHIShaderLibrary::Get().SetShaderRootDirectory(shaderDir.string());
            ok &= Check(RHI::RHIShaderCompiler::Get().Init(), "RHIShaderCompiler::Init failed");

            const auto healthDoc = MakeHealthBarUIGraph();
            const auto texDoc = MakeTexturedUIGraph("CompileTexUI", "textures/test_ui.png");

            for (auto fmt : { RHI::RHIShaderFormat::DXIL, RHI::RHIShaderFormat::SPIRV }) {
                CompiledMaterialGraphProgram pHealth{}, pTex{};
                MaterialGraphDiagnostic diag{};
                ok &= Check(MaterialGraphProgram::Compile(healthDoc, fmt, pHealth, &diag),
                            "UI health bar compile failed: " + diag.Message);
                ok &= Check(pHealth.Vertex.IsValid() && pHealth.Fragment.IsValid() && pHealth.Graph.UsesTime,
                            "UI health bar must emit valid VS+PS with UsesTime=true");

                ok &= Check(MaterialGraphProgram::Compile(texDoc, fmt, pTex, &diag),
                            "UI textured compile failed: " + diag.Message);
                std::string collision;
                ok &= Check(!CustomShaderInterface::HasVulkanBindingCollision(pTex.Reflection, collision),
                            "UI SPIR-V reflection must have 0 Vulkan collisions: " + collision);
                const auto autoLayout = pTex.Reflection.BuildPipelineLayoutDesc(0u);
                const uint32_t rootDwords = ComputeAutoPipelineLayoutRootDwords(autoLayout);
                ok &= Check(rootDwords <= 64u, "UI root signature DWORDs must be <= 64 (got " + std::to_string(rootDwords) + ")");
            }
            RHI::RHIShaderCompiler::Get().Shutdown();
        }

        // 3. UIParser round-trip for material, materialOptional, materialParam.*
        {
            const std::string src = R"(
Canvas {
    id: "hud_root"
    referenceResolution: [1920, 1080]
    ProgressBar {
        id: "health_bar"
        anchorMin: [0, 0]
        anchorMax: [0, 0]
        pivot: [0, 0]
        anchoredPosition: [20, 20]
        sizeDelta: [200, 40]
        value: 0.75
        material: "materials/UI_HealthBar.kiteasset"
        materialOptional: true
        materialParam.FillAmount: 0.75
        materialParam.Tint: [0.2, 0.9, 0.3, 1.0]
    }
}
)";
            UIDocumentDef def{};
            UIValidationDiagnostic diag{};
            ok &= Check(UIParser::ParseDefinition(src, def, &diag), "UIParser::ParseDefinition failed: " + diag.Message);
            const auto* bar = def.FindNodeByID("health_bar");
            ok &= Check(bar && bar->MaterialPath == "materials/UI_HealthBar.kiteasset" && bar->MaterialOptional && bar->MaterialParams.size() == 2u,
                        "Parsed ProgressBar material fields mismatch");
            const auto deps = def.EnumerateDependencies();
            bool hasMatDep = false;
            for (const auto& d : deps) {
                if (d.Kind == UIDependencyKind::Material && d.AssetRef == "materials/UI_HealthBar.kiteasset" && !d.Required) {
                    hasMatDep = true;
                }
            }
            ok &= Check(hasMatDep, "EnumerateDependencies must emit optional Material dependency");

            const std::string serialized = UIParser::SerializeDefinition(def);
            UIDocumentDef reparsed{};
            ok &= Check(UIParser::ParseDefinition(serialized, reparsed, &diag), "UIParser round-trip reparse failed: " + diag.Message);
            const auto* bar2 = reparsed.FindNodeByID("health_bar");
            ok &= Check(bar2 && bar2->MaterialPath == bar->MaterialPath && bar2->MaterialOptional == bar->MaterialOptional &&
                        bar2->MaterialParams.size() == bar->MaterialParams.size(),
                        "UIParser material round-trip mismatch");
        }

        // 4. UICanvasPacketBuilder::BuildBatches coalescing on MaterialIndex
        {
            std::vector<CanvasVertex> verts(16);
            std::vector<uint32_t> idxs(24);
            std::vector<glm::vec4> clips(4, { 0, 0, 128, 128 });
            for (uint32_t q = 0; q < 4u; ++q) {
                for (uint32_t v = 0; v < 4u; ++v) verts[q * 4u + v].TextureIndex = 0u;
                for (uint32_t i = 0; i < 6u; ++i) idxs[q * 6u + i] = q * 4u + (i < 3u ? i : (i == 3u ? 2u : (i == 4u ? 3u : 0u)));
            }
            const std::array<uint32_t, 4> groupedMats = { 1u, 1u, 2u, 2u };
            const auto grouped = UICanvasPacketBuilder::BuildBatches(verts, idxs, clips, { 128, 128 }, groupedMats);
            ok &= Check(grouped.size() == 2u && grouped[0].MaterialIndex == 1u && grouped[1].MaterialIndex == 2u,
                        "Grouped quads with same (MaterialIndex, Tex, Scissor) must coalesce to 2 batches");

            const std::array<uint32_t, 4> interleavedMats = { 1u, 2u, 1u, 2u };
            const auto interleaved = UICanvasPacketBuilder::BuildBatches(verts, idxs, clips, { 128, 128 }, interleavedMats);
            ok &= Check(interleaved.size() == 4u, "Interleaved materials must break into 4 batches");
        }

        // 5. Cooker M020 validation: valid UI passes; Surface on UI fails M020 Error
        {
            const std::filesystem::path tempRoot = std::filesystem::temp_directory_path() / "kite_s23_m020_lint_test";
            std::filesystem::remove_all(tempRoot);
            std::filesystem::create_directories(tempRoot / "assets" / "materials");
            std::filesystem::create_directories(tempRoot / "assets" / "ui");

            MaterialGraphDiagnostic mgErr{};
            ok &= Check(MaterialGraph::Save(tempRoot / "assets" / "materials" / "GoodUI.kiteasset", MakeHealthBarUIGraph(), &mgErr),
                        "Save GoodUI failed: " + mgErr.Message);
            MaterialGraphDocument surf = MaterialGraph::Create("BadSurfaceForUI");
            surf.Domain = "Surface";
            ok &= Check(MaterialGraph::Save(tempRoot / "assets" / "materials" / "BadSurf.kiteasset", surf, &mgErr),
                        "Save BadSurf failed: " + mgErr.Message);

            const std::string goodCanvas =
                "Canvas {\n"
                "    id: \"c\"\n"
                "    ProgressBar {\n"
                "        id: \"ok_bar\"\n"
                "        sizeDelta: [200, 32]\n"
                "        material: \"materials/GoodUI.kiteasset\"\n"
                "    }\n"
                "}\n";
            {
                std::ofstream out(tempRoot / "assets" / "ui" / "Good.kiteasset");
                out << goodCanvas;
            }
            auto proj = std::make_shared<Project>();
            proj->GetConfig().SchemaVersion = ProjectConfig::CurrentSchemaVersion;
            proj->GetConfig().Name = "S23LintFixture";
            proj->GetConfig().AssetDirectory = "assets";
            proj->GetConfig().StartScene = "Main.kitescene";
            proj->GetConfig().DefaultCookProfile = "Shipping";
            proj->GetConfig().CookProfiles = ProjectConfig::MakeDefaultCookProfiles();
            const std::filesystem::path projPath = tempRoot / "S23LintFixture.kiteproj";
            ok &= Check(ProjectSerializer(proj).Serialize(projPath), "Serialize S23 lint project failed");

            auto writeSceneForCanvas = [&](const std::string& canvasPath) {
                Scene sc;
                auto ent = sc.CreateEntity("HUD");
                ent.AddComponent<UICanvasComponent>().AssetPath = canvasPath;
                std::ofstream out(tempRoot / "assets" / "Main.kitescene");
                out << SceneSerializer(&sc).SerializeToString();
            };

            writeSceneForCanvas("ui/Good.kiteasset");

            auto runLint = [&]() {
                CookSnapshot snap{};
                CookGraph graph{};
                CookGraphBuildOptions cookOpts{};
                cookOpts.ValidateScriptSymbols = false;
                ok &= Check(CookGraphBuilder::BuildFromProject(projPath, snap, graph, cookOpts), "CookGraphBuilder failed");
                AssetLintOptions lintOpts{};
                lintOpts.ValidateTextures = false;
                lintOpts.ValidateNaniteGeometry = false;
                lintOpts.ValidateLightingAndColorAssets = false;
                lintOpts.ValidateM37ShaderPrewarm = false;
                return AssetLinter::LintSnapshot(snap, graph, lintOpts);
            };

            const auto goodReport = runLint();
            bool goodHasM020Err = false;
            for (const auto& d : goodReport.Diagnostics) {
                if (d.Code == "M020" && d.Severity == CookGraphDiagnosticSeverity::Error) goodHasM020Err = true;
            }
            ok &= Check(!goodHasM020Err, "Valid UI material referenced by Canvas must have 0 M020 errors");

            {
                std::ofstream out(tempRoot / "assets" / "ui" / "Bad.kiteasset");
                out << "Canvas {\n"
                       "    id: \"c\"\n"
                       "    Panel {\n"
                       "        id: \"bad_panel\"\n"
                       "        sizeDelta: [100, 100]\n"
                       "        material: \"materials/BadSurf.kiteasset\"\n"
                       "    }\n"
                       "}\n";
            }
            writeSceneForCanvas("ui/Bad.kiteasset");
            const auto badReport = runLint();
            bool badHasM020Err = false;
            for (const auto& d : badReport.Diagnostics) {
                if (d.Code == "M020" && d.Severity == CookGraphDiagnosticSeverity::Error) badHasM020Err = true;
            }
            ok &= Check(badHasM020Err, "Surface material referenced by UI Canvas must emit M020 Error");
            std::filesystem::remove_all(tempRoot);
        }

        return ok;
    }

    void CleanupGpuSubsystems() {
        UIMaterialResolver::ClearAllCaches();
        CanvasMaterialResolver::ClearPublishedProgramOverrides();
        RenderService::Get().Shutdown();
        JobSystem::Shutdown();
        RHI::RHIShaderCompiler::Get().Shutdown();
        RHI::RHIDevice::Get().Shutdown();
    }

    bool RunBackendGpuTests(RHI::RHIType backend, bool enableValidation, const char* tag) {
        UIMaterialResolver::RegisterDefaultResolver();
        UIMaterialResolver::ClearAllCaches();
        CanvasMaterialResolver::ClearPublishedProgramOverrides();

        const std::filesystem::path shaderDir = std::filesystem::path(KITE_SOURCE_DIR) / "Engine" / "Resources" / "Shaders";
        RHI::RHIShaderLibrary::Get().SetShaderRootDirectory(shaderDir.string());
        RHI::RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = backend;
        devDesc.EnableValidation = enableValidation;
        if (!Check(RHI::RHIDevice::Get().Init(devDesc), std::string(tag) + ": RHIDevice::Init failed")) {
            return false;
        }
        auto& device = RHI::RHIDevice::Get();
        if (!Check(RHI::RHIShaderCompiler::Get().Init(), std::string(tag) + ": RHIShaderCompiler::Init failed")) {
            CleanupGpuSubsystems();
            return false;
        }
        JobSystem::Init(2);

        bool ok = true;
        Canvas2D canvas;
        canvas.Init();

        // 1. [UI_HEALTH_BAR_ANIMATED_HUD_PAK]
        {
            const std::filesystem::path pakPath = std::filesystem::temp_directory_path() /
                (std::string("kite_s23_hud_") + tag + ".kitepak");
            std::filesystem::remove(pakPath);

            std::string matText;
            MaterialGraphDiagnostic mgErr{};
            ok &= Check(MaterialGraph::Serialize(MakeHealthBarUIGraph("PakHealthBar"), matText, &mgErr),
                        std::string(tag) + ": Serialize health bar failed: " + mgErr.Message);
            const std::string canvasText =
                "Canvas {\n"
                "    id: \"hud\"\n"
                "    referenceResolution: [256, 64]\n"
                "    ProgressBar {\n"
                "        id: \"hp\"\n"
                "        anchorMin: [0, 0]\n"
                "        anchorMax: [0, 0]\n"
                "        pivot: [0, 0]\n"
                "        anchoredPosition: [0, 0]\n"
                "        sizeDelta: [256, 64]\n"
                "        value: 0.75\n"
                "        material: \"materials/UI_HealthBar.kiteasset\"\n"
                "    }\n"
                "}\n";

            {
                PackageWriter writer;
                writer.SetCompressionEnabled(false);
                ok &= Check(writer.Begin(pakPath) &&
                            writer.AddData("materials/UI_HealthBar.kiteasset", matText.data(), matText.size()) &&
                            writer.AddData("ui/HUD.kiteasset", canvasText.data(), canvasText.size()) &&
                            writer.Finish(),
                            std::string(tag) + ": PackageWriter failed: " + writer.GetLastError());
            }

            ok &= Check(FileSystem::MountPackage(pakPath), std::string(tag) + ": MountPackage failed");

            constexpr uint32_t kW = 256u, kH = 64u;
            RHI::RHITexture rt;
            auto rtDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S23HudRT");
            rtDesc.Usage = rtDesc.Usage | RHI::RHITextureUsage::ShaderResource;
            ok &= Check(rt.Init(rtDesc), std::string(tag) + ": HUD RT init failed");

            Scene scene;
            auto e = scene.CreateEntity("HUD");
            auto& comp = e.AddComponent<UICanvasComponent>();
            comp.AssetPath = "ui/HUD.kiteasset";
            comp.Visible = true;
            ok &= Check(SceneUISystem::EnsureCanvasLoaded(comp, false), std::string(tag) + ": EnsureCanvasLoaded from pak failed");

            auto renderAt = [&](float timeSec, float fillAmt, std::vector<glm::vec4>& outPx) {
                if (auto* hp = comp.Instance->FindNodeByID("hp")) hp->ProgressValue = fillAmt;
                ok &= Check(SceneUISystem::EvaluateAndRender(scene, canvas, { float(kW), float(kH) }, 1.0f, true, false, "", timeSec),
                            std::string(tag) + ": EvaluateAndRender failed");
                ok &= Check(canvas.Submit(&rt, true, glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)) && device.WaitIdle(10000u),
                            std::string(tag) + ": Canvas2D::Submit failed");
                ok &= Check(ReadbackColorTextureRGBA8(rt, outPx), std::string(tag) + ": HUD readback failed");
            };

            std::vector<glm::vec4> pxT0, pxT1, pxLow;
            renderAt(0.0f, 0.75f, pxT0);
            renderAt(0.5f, 0.75f, pxT1);
            renderAt(0.5f, 0.25f, pxLow);

            const glm::vec4 midT0 = SampleAvg(pxT0, kW, 80, 16, 120, 48);
            const glm::vec4 midT1 = SampleAvg(pxT1, kW, 80, 16, 120, 48);
            const glm::vec4 midLow = SampleAvg(pxLow, kW, 80, 16, 120, 48);
            const glm::vec4 rightT0 = SampleAvg(pxT0, kW, 210, 16, 240, 48);
            std::cout << "[UI_HEALTH_BAR_ANIMATED_HUD_PAK] " << tag
                      << " t0=(" << midT0.r << "," << midT0.g << "," << midT0.b << ")"
                      << " t1=(" << midT1.r << "," << midT1.g << "," << midT1.b << ")"
                      << " low=(" << midLow.r << "," << midLow.g << "," << midLow.b << ")"
                      << " right=(" << rightT0.r << "," << rightT0.g << "," << rightT0.b << ")\n";
            ok &= Check(midT1.r > midT0.r + 0.10f, std::string(tag) + ": animated health bar must respond to TimeSeconds");
            ok &= Check(midT0.g > rightT0.g + 0.20f, std::string(tag) + ": filled region must be brighter than empty region (premultiplied alpha)");
            ok &= Check(midT1.g > midLow.g + 0.20f, std::string(tag) + ": FillAmount 0.75 vs 0.25 must change rendered health bar");

            FileSystem::UnmountPackage();
            std::filesystem::remove(pakPath);
        }

        // 2. [UI_TEXTURE_AND_INSTANCE]
        {
            const std::filesystem::path tempDir = std::filesystem::temp_directory_path() /
                (std::string("kite_s23_inst_") + tag);
            std::filesystem::remove_all(tempDir);
            std::filesystem::create_directories(tempDir / "materials");

            ImageTextureCache::SetSourceResolver([](const std::filesystem::path& p, const ImageDecodeOptions&) -> ImageSourceData {
                ImageSourceData src{};
                if (p.string().find("solid_white_ui") != std::string::npos) {
                    auto img = std::make_shared<DecodedImage>();
                    img->Format = CookedPixelFormat::RGBA8_UNORM;
                    img->SourceChannels = 4;
                    ImageMipData mip{};
                    mip.Width = 4;
                    mip.Height = 4;
                    mip.Pixels = std::vector<uint8_t>(4 * 4 * 4, 255u);
                    img->Mips.push_back(std::move(mip));
                    src.Image = img;
                    src.SourceKey = "mem://solid_white_ui";
                    src.Revision = 1;
                }
                return src;
            });

            MaterialGraphDiagnostic mgErr{};
            const auto masterPath = tempDir / "materials" / "TexMaster.kiteasset";
            ok &= Check(MaterialGraph::Save(masterPath, MakeTexturedUIGraph("TexMaster", "solid_white_ui.png"), &mgErr),
                        std::string(tag) + ": Save TexMaster failed: " + mgErr.Message);
            MaterialInstanceDocument instDoc = MaterialInstanceCodec::Create("TexInstRed", "materials/TexMaster.kiteasset");
            instDoc.ScalarOverrides["Tint"] = MaterialValue{ MaterialValueType::Float3, { 1.0f, 0.0f, 0.0f } };
            const auto instPath = tempDir / "materials" / "TexInst.kiteasset";
            std::string saveErr;
            ok &= Check(MaterialInstanceCodec::Save(instPath, instDoc, &saveErr),
                        std::string(tag) + ": Save TexInst failed: " + saveErr);

            const auto prevDir = FileSystem::GetAssetDirectory();
            FileSystem::SetAssetDirectory(tempDir);

            RHI::RHITexture rt;
            auto rtDesc = RHI::RHITextureDesc::RenderTarget2D(64, 64, RHI::RHITextureFormat::RGBA8_UNORM, "S23TexInstRT");
            rtDesc.Usage = rtDesc.Usage | RHI::RHITextureUsage::ShaderResource;
            ok &= Check(rt.Init(rtDesc), std::string(tag) + ": TexInst RT init failed");

            canvas.BeginCanvas({ 64, 64 }, 1.0f);
            canvas.DrawMaterialQuad({ 0, 0, 64, 64 }, "materials/TexInst.kiteasset");
            canvas.EndCanvas();
            ok &= Check(canvas.Submit(&rt, true, glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)) && device.WaitIdle(10000u),
                        std::string(tag) + ": TexInst Submit failed");
            std::vector<glm::vec4> px;
            ok &= Check(ReadbackColorTextureRGBA8(rt, px), std::string(tag) + ": TexInst readback failed");
            const glm::vec4 c = SampleAvg(px, 64, 16, 16, 48, 48);
            std::cout << "[UI_TEXTURE_AND_INSTANCE] " << tag << " rgb=(" << c.r << "," << c.g << "," << c.b << ")\n";
            ok &= Check(c.r > 0.8f && c.g < 0.1f && c.b < 0.1f, std::string(tag) + ": Textured UI MaterialInstance must render red");

            FileSystem::SetAssetDirectory(prevDir);
            ImageTextureCache::SetSourceResolver({});
            std::filesystem::remove_all(tempDir);
        }

        // 3. [UI_MISSING_MATERIAL_FALLBACK]
        {
            const std::string badSurfPath = "mem://s23_wrong_domain_surface.kiteasset";
            auto badSurf = MaterialGraph::Create("WrongDomainSurface");
            badSurf.Domain = "Surface";
            UIMaterialResolver::SetPublishedMaterialGraph(badSurfPath, badSurf);

            RHI::RHITexture rt;
            auto rtDesc = RHI::RHITextureDesc::RenderTarget2D(64, 64, RHI::RHITextureFormat::RGBA8_UNORM, "S23FallbackRT");
            rtDesc.Usage = rtDesc.Usage | RHI::RHITextureUsage::ShaderResource;
            ok &= Check(rt.Init(rtDesc), std::string(tag) + ": Fallback RT init failed");

            canvas.BeginCanvas({ 64, 64 }, 1.0f);
            canvas.DrawMaterialQuad({ 0, 0, 32, 64 }, "mem://does_not_exist_ui.kiteasset", {}, glm::vec4(0.0f, 1.0f, 0.0f, 1.0f));
            canvas.DrawMaterialQuad({ 32, 0, 32, 64 }, badSurfPath, {}, glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));
            canvas.EndCanvas();
            ok &= Check(canvas.Submit(&rt, true, glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)) && device.WaitIdle(10000u),
                        std::string(tag) + ": Fallback Submit failed");
            const auto stats = canvas.GetStats();
            ok &= Check(stats.FallbackMaterialCount == 2u && stats.DefaultPathDrawCalls > 0u,
                        std::string(tag) + ": Missing and wrong-domain UI materials must fall back to default path");
            std::cout << "[UI_MISSING_MATERIAL_FALLBACK] " << tag
                      << " fallbacks=" << stats.FallbackMaterialCount
                      << " defaultDraws=" << stats.DefaultPathDrawCalls << "\n";
        }

        // 4. [UI_200_ELEMENTS_4_MATERIALS_BUDGET]
        {
            const std::array<std::string, 4> matPaths = {
                "mem://s23_perf_mat_0.kiteasset",
                "mem://s23_perf_mat_1.kiteasset",
                "mem://s23_perf_mat_2.kiteasset",
                "mem://s23_perf_mat_3.kiteasset"
            };
            const std::array<glm::vec3, 4> colors = {
                glm::vec3(0.9f, 0.2f, 0.2f),
                glm::vec3(0.2f, 0.9f, 0.2f),
                glm::vec3(0.2f, 0.4f, 0.9f),
                glm::vec3(0.9f, 0.8f, 0.2f)
            };
            for (size_t i = 0; i < 4; ++i) {
                UIMaterialResolver::SetPublishedMaterialGraph(matPaths[i], MakeSolidParamUIGraph("PerfMat" + std::to_string(i), colors[i], 0.8f));
            }

            constexpr uint32_t kW = 1920u, kH = 1080u;
            RHI::RHITexture rt;
            auto rtDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S23Perf1080p");
            rtDesc.Usage = rtDesc.Usage | RHI::RHITextureUsage::ShaderResource;
            ok &= Check(rt.Init(rtDesc), std::string(tag) + ": 1080p perf RT init failed");

            auto submit200 = [&](bool interleaved) -> Canvas2DStats {
                canvas.BeginCanvas({ float(kW), float(kH) }, 1.0f);
                for (uint32_t i = 0; i < 200u; ++i) {
                    const size_t mIdx = interleaved ? (i % 4u) : (i / 50u);
                    const float x = static_cast<float>((i % 20u) * 90u + 20u);
                    const float y = static_cast<float>((i / 20u) * 96u + 20u);
                    canvas.DrawMaterialQuad({ x, y, 80.0f, 80.0f }, matPaths[mIdx]);
                }
                canvas.EndCanvas();
                (void)canvas.Submit(&rt, true, glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
                return canvas.GetStats();
            };

            const auto interStats = submit200(true);
            ok &= Check(interStats.MaterialBatchBreaks == 199u,
                        std::string(tag) + ": Interleaved 200 elements must have 199 material batch breaks (got " +
                        std::to_string(interStats.MaterialBatchBreaks) + ")");

            double minGpuMs = 1e9;
            double sumGpuMs = 0.0;
            uint32_t gpuSamples = 0u;
            Canvas2DStats lastGrouped{};
            for (int f = 0; f < 16; ++f) {
                lastGrouped = submit200(false);
                if (f >= 4 && lastGrouped.GpuTimingValid) {
                    minGpuMs = std::min(minGpuMs, lastGrouped.GpuMs);
                    sumGpuMs += lastGrouped.GpuMs;
                    ++gpuSamples;
                }
            }
            ok &= Check(device.WaitIdle(10000u), std::string(tag) + ": perf WaitIdle failed");
            ok &= Check(lastGrouped.MaterialBatchBreaks == 3u && lastGrouped.MaterialDrawCalls == 4u,
                        std::string(tag) + ": Grouped 200 elements / 4 materials must emit 4 draws and 3 batch breaks");
            const double avgGpuMs = gpuSamples > 0u ? (sumGpuMs / gpuSamples) : 0.0;
            std::cout << "[UI_200_ELEMENTS_4_MATERIALS_BUDGET] " << tag
                      << (enableValidation ? " validated" : " no-validation")
                      << " groupedDraws=" << lastGrouped.MaterialDrawCalls
                      << " groupedBreaks=" << lastGrouped.MaterialBatchBreaks
                      << " interleavedBreaks=" << interStats.MaterialBatchBreaks
                      << " cpuSubmitMs=" << lastGrouped.CpuSubmitMs
                      << " gpuAvgMs=" << avgGpuMs
                      << " gpuMinMs=" << (gpuSamples > 0u ? minGpuMs : 0.0)
                      << " samples=" << gpuSamples << "\n";
            if (!enableValidation && backend == RHI::RHIType::Direct3D12 && gpuSamples > 0u) {
                ok &= Check(avgGpuMs <= 0.20,
                            std::string(tag) + ": 200 UI elements / 4 materials D3D12 GPU time must be <= 0.20 ms (got " +
                            std::to_string(avgGpuMs) + " ms)");
            }
        }

        canvas.Shutdown();
        CleanupGpuSubsystems();
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    bool runCpu = true;
    bool runGpu = false;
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
        } else if (arg == "--all") {
            runCpu = true;
            runGpu = true;
        }
    }

    bool ok = true;
    if (runCpu) {
        ok &= RunCpuTests();
    }
    if (runGpu) {
        ok &= RunBackendGpuTests(RHI::RHIType::Direct3D12, enableValidation, "D3D12");
        ok &= RunBackendGpuTests(RHI::RHIType::Vulkan, enableValidation, "Vulkan");
    }
    if (!ok) {
        std::cerr << "[FAIL] KiteM53UIDomainTests\n";
        return 1;
    }
    std::cout << "[PASS] KiteM53UIDomainTests\n";
    return 0;
}
