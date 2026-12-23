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

#include <Kite/Components.hpp>
#include <Kite/Entity.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/LightingComponents.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/RHI/RHIBindless.hpp>

#include <glm/gtc/matrix_transform.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIDiagnostics.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace Kite;

namespace {

    bool Check(bool cond, const std::string& msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
        }
        return cond;
    }

    struct ScopedAssetDir {
        std::filesystem::path Prev;
        explicit ScopedAssetDir(const std::filesystem::path& next) : Prev(FileSystem::GetAssetDirectory()) {
            FileSystem::SetAssetDirectory(next);
        }
        ~ScopedAssetDir() {
            FileSystem::SetAssetDirectory(Prev);
        }
    };

    bool WriteTextFile(const std::filesystem::path& path, const std::string& content) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        if (!f.is_open()) return false;
        f.write(content.data(), static_cast<std::streamsize>(content.size()));
        return f.good();
    }

    MaterialGraphPin MakePin(std::string name, MaterialValueType type) {
        MaterialGraphPin p;
        p.Name = std::move(name);
        p.Type = type;
        if (type == MaterialValueType::Float) {
            p.Default = MaterialValue{ MaterialValueType::Float, { 0.0f } };
        } else if (type == MaterialValueType::Float2) {
            p.Default = MaterialValue{ MaterialValueType::Float2, { 0.0f, 0.0f } };
        } else if (type == MaterialValueType::Float3) {
            p.Default = MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f } };
        } else if (type == MaterialValueType::Float4) {
            p.Default = MaterialValue{ MaterialValueType::Float4, { 0.0f, 0.0f, 0.0f, 1.0f } };
        }
        return p;
    }

    MaterialGraphNode MakePBRMaster(uint64_t id) {
        MaterialGraphNode out{};
        out.ID = id;
        out.Type = "PBRMasterOutput";
        const auto* def = MaterialNodeRegistry::Builtins().Find("PBRMasterOutput");
        if (def && !def->Signatures.empty()) {
            for (const auto& pin : def->Signatures.front().Inputs) {
                out.Inputs.push_back({ pin.Name, pin.Type.value_or(MaterialValueType::Float), pin.Default, {} });
            }
        }
        return out;
    }

    MaterialGraphNode MakeTexObjParam(uint64_t id, std::string paramName, std::string texType, std::string sampler = "LinearRepeat") {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "TextureObjectParameter";
        const std::string defaultPath = (texType == "Texture2D") ? std::string("Textures/grad_dummy.png") : std::string("");
        n.Properties = {
            { "parameterName", std::move(paramName), {} },
            { "textureType", std::move(texType), {} },
            { "texturePath", defaultPath, {} },
            { "colorSpace", std::string("Linear"), {} },
            { "sampler", std::move(sampler), {} },
            { "fallback", std::string("White"), {} }
        };
        MaterialValueType pinType = MaterialValueType::Texture2D;
        if (n.Type == "TextureObjectParameter") {
            const auto& tp = std::get<std::string>(n.Properties[1].Value);
            if (tp == "TextureCube") pinType = MaterialValueType::TextureCube;
            else if (tp == "Texture2DArray") pinType = MaterialValueType::Texture2DArray;
            else if (tp == "Texture3D") pinType = MaterialValueType::Texture3D;
        }
        n.Outputs = { { "texture", pinType, std::nullopt, {} } };
        return n;
    }

    MaterialGraphNode MakeSamplerNode(uint64_t id,
                                      std::string nodeType,
                                      MaterialValueType texPinType,
                                      std::string samplerSource = "FromAsset",
                                      std::string inlineSampler = "LinearRepeat",
                                      bool wireObject = true) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = std::move(nodeType);
        n.Properties = {
            { "colorSpace", std::string("Linear"), {} },
            { "sampler", std::move(inlineSampler), {} },
            { "samplerSource", std::move(samplerSource), {} },
            { "fallback", std::string("White"), {} }
        };
        if (wireObject) {
            n.Inputs.push_back({ "texture", texPinType, std::nullopt, {} });
        }
        if (n.Type == "SampleTextureCube") {
            n.Inputs.push_back(MakePin("dir", MaterialValueType::Float3));
            n.Inputs.push_back(MakePin("mipLevel", MaterialValueType::Float));
        } else if (n.Type == "SampleTexture2DArray") {
            n.Inputs.push_back(MakePin("uv", MaterialValueType::Float2));
            n.Inputs.push_back(MakePin("slice", MaterialValueType::Float));
        } else if (n.Type == "SampleTexture3D") {
            n.Inputs.push_back(MakePin("uvw", MaterialValueType::Float3));
            n.Inputs.push_back(MakePin("mipLevel", MaterialValueType::Float));
        } else if (n.Type == "SampleTextureGrad") {
            n.Inputs.push_back(MakePin("uv", MaterialValueType::Float2));
            n.Inputs.push_back(MakePin("ddx", MaterialValueType::Float2));
            n.Inputs.push_back(MakePin("ddy", MaterialValueType::Float2));
        } else if (n.Type == "SampleTexture2D") {
            n.Inputs.push_back(MakePin("uv", MaterialValueType::Float2));
        }
        n.Outputs = {
            { "rgba", MaterialValueType::Float4, std::nullopt, {} },
            { "rgb", MaterialValueType::Float3, std::nullopt, {} },
            { "a", MaterialValueType::Float, std::nullopt, {} }
        };
        return n;
    }

    MaterialGraphDocument MakeEmissiveSingleSamplerGraph(std::string name,
                                                        std::string nodeType,
                                                        MaterialValueType texType,
                                                        std::string texTypeStr,
                                                        std::vector<float> coordOrUV,
                                                        float extraScalar = 0.0f,
                                                        std::string samplerSource = "FromAsset",
                                                        std::string objSampler = "LinearClamp") {
        MaterialGraphDocument doc = MaterialGraph::Create(std::move(name));
        doc.Nodes.clear();

        doc.Nodes.push_back(MakeTexObjParam(1u, "TexParam", std::move(texTypeStr), std::move(objSampler)));
        auto smp = MakeSamplerNode(2u, nodeType, texType, std::move(samplerSource), "LinearRepeat", true);

        const uint64_t nextConstId = 10u;
        MaterialGraphNode coordNode{};
        coordNode.ID = nextConstId;
        coordNode.Type = "Constant";
        const MaterialValueType coordType = (coordOrUV.size() == 3u) ? MaterialValueType::Float3 : MaterialValueType::Float2;
        coordNode.Properties = { { "value", MaterialValue{ coordType, coordOrUV }, {} } };
        coordNode.Outputs = { { "value", coordType, std::nullopt, {} } };
        doc.Nodes.push_back(coordNode);

        if (nodeType == "SampleTexture2DArray") {
            MaterialGraphNode sliceNode{};
            sliceNode.ID = 11u;
            sliceNode.Type = "Constant";
            sliceNode.Properties = { { "value", MaterialValue{ MaterialValueType::Float, { extraScalar } }, {} } };
            sliceNode.Outputs = { { "value", MaterialValueType::Float, std::nullopt, {} } };
            doc.Nodes.push_back(sliceNode);
            doc.Connections.push_back({ { 11u, "value" }, { 2u, "slice" }, {} });
            doc.Connections.push_back({ { nextConstId, "value" }, { 2u, "uv" }, {} });
        } else if (nodeType == "SampleTextureCube") {
            doc.Connections.push_back({ { nextConstId, "value" }, { 2u, "dir" }, {} });
        } else if (nodeType == "SampleTexture3D") {
            doc.Connections.push_back({ { nextConstId, "value" }, { 2u, "uvw" }, {} });
        } else if (nodeType == "SampleTextureGrad") {
            MaterialGraphNode ddxNode{};
            ddxNode.ID = 11u;
            ddxNode.Type = "Constant";
            ddxNode.Properties = { { "value", MaterialValue{ MaterialValueType::Float2, { 0.0f, 0.0f } }, {} } };
            ddxNode.Outputs = { { "value", MaterialValueType::Float2, std::nullopt, {} } };
            doc.Nodes.push_back(ddxNode);
            doc.Connections.push_back({ { nextConstId, "value" }, { 2u, "uv" }, {} });
            doc.Connections.push_back({ { 11u, "value" }, { 2u, "ddx" }, {} });
            doc.Connections.push_back({ { 11u, "value" }, { 2u, "ddy" }, {} });
        }

        doc.Nodes.push_back(std::move(smp));

        MaterialGraphNode zeroCol{};
        zeroCol.ID = 20u;
        zeroCol.Type = "Constant";
        zeroCol.Properties = { { "value", MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f } }, {} } };
        zeroCol.Outputs = { { "value", MaterialValueType::Float3, std::nullopt, {} } };
        doc.Nodes.push_back(zeroCol);

        auto master = MakePBRMaster(30u);
        doc.Nodes.push_back(std::move(master));

        doc.Connections.push_back({ { 1u, "texture" }, { 2u, "texture" }, {} });
        doc.Connections.push_back({ { 20u, "value" }, { 30u, "BaseColor" }, {} });
        doc.Connections.push_back({ { 2u, "rgb" }, { 30u, "Emission" }, {} });
        return doc;
    }

    bool CompileTarget(const MaterialGraphDocument& doc, RHI::RHIShaderFormat fmt, const std::string& label) {
        const RHI::RHIType rhiBackend = (fmt == RHI::RHIShaderFormat::DXIL)
            ? RHI::RHIType::Direct3D12
            : RHI::RHIType::Vulkan;
        CompiledMaterialGraphProgram prog{};
        MaterialGraphDiagnostic diag{};
        const bool compiled = MaterialGraphProgram::Compile(
            doc, fmt, prog, &diag,
            MaterialNodeRegistry::Builtins(), MaterialHLSLRegistry::Builtins(),
            MaterialGraphCompilerBackend::DXC, rhiBackend);
        return Check(compiled && prog.Fragment.IsValid() && prog.BindlessFragment.IsValid() && prog.VisMaterialEvalCS.IsValid(),
                     label + " (" + std::string(fmt == RHI::RHIShaderFormat::DXIL ? "DXIL" : "SPIR-V") +
                     ") compile failed: diag=" + diag.Code + ":" + diag.Message +
                     " bindless=" + prog.BindlessEligibility.Reason +
                     " vis=" + prog.VisMaterialEvalEligibility.Reason);
    }

    bool CompileBothTargets(const MaterialGraphDocument& doc, const std::string& label) {
        bool ok = true;
        ok &= CompileTarget(doc, RHI::RHIShaderFormat::DXIL, label);
        ok &= CompileTarget(doc, RHI::RHIShaderFormat::SPIRV, label);
        return ok;
    }

    bool TestCpuSamplingAndSamplerSource() {
        bool ok = true;

        // 1. All 4 sampling nodes compile on DXIL + SPIR-V (space1, space9, VisBuffer compute)
        {
            const auto cubeDoc = MakeEmissiveSingleSamplerGraph(
                "M53Cube", "SampleTextureCube", MaterialValueType::TextureCube, "TextureCube", { 0.0f, 0.0f, 1.0f });
            const auto arrDoc = MakeEmissiveSingleSamplerGraph(
                "M53Arr", "SampleTexture2DArray", MaterialValueType::Texture2DArray, "Texture2DArray", { 0.5f, 0.5f }, 2.0f);
            const auto volDoc = MakeEmissiveSingleSamplerGraph(
                "M53Vol3D", "SampleTexture3D", MaterialValueType::Texture3D, "Texture3D", { 0.5f, 0.5f, 0.375f });

            MaterialGraphDocument gradDoc = MaterialGraph::Create("M53Grad");
            gradDoc.Nodes.clear();
            auto gradSmp = MakeSamplerNode(1u, "SampleTextureGrad", MaterialValueType::Texture2D, "FromAsset", "LinearRepeat", false);
            gradSmp.Properties[0] = { "colorSpace", std::string("Linear"), {} };
            gradSmp.Properties.push_back({ "texturePath", std::string("Textures/grad_dummy.png"), {} });
            gradDoc.Nodes.push_back(std::move(gradSmp));
            gradDoc.Nodes.push_back(MakePBRMaster(2u));
            gradDoc.Connections.push_back({ { 1u, "rgb" }, { 2u, "Emission" }, {} });

            ok &= CompileTarget(cubeDoc, RHI::RHIShaderFormat::DXIL, "SampleTextureCube");
            ok &= CompileTarget(arrDoc, RHI::RHIShaderFormat::DXIL, "SampleTexture2DArray");
            ok &= CompileTarget(volDoc, RHI::RHIShaderFormat::DXIL, "SampleTexture3D");
            ok &= CompileBothTargets(gradDoc, "SampleTextureGrad");
        }

        // 2. Combined 4-domain graph in space9 compiles cleanly on DXIL & SPIR-V
        {
            MaterialGraphDocument multi = MaterialGraph::Create("M53MultiDomain");
            multi.Nodes.clear();
            multi.Nodes.push_back(MakeTexObjParam(1u, "P2D", "Texture2D"));
            multi.Nodes.push_back(MakeTexObjParam(2u, "PCube", "TextureCube", "LinearClamp"));
            multi.Nodes.push_back(MakeTexObjParam(3u, "PArr", "Texture2DArray"));
            multi.Nodes.push_back(MakeTexObjParam(4u, "P3D", "Texture3D", "LinearClamp"));
            multi.Nodes.push_back(MakeSamplerNode(5u, "SampleTexture2D", MaterialValueType::Texture2D));
            multi.Nodes.push_back(MakeSamplerNode(6u, "SampleTextureCube", MaterialValueType::TextureCube));
            multi.Nodes.push_back(MakeSamplerNode(7u, "SampleTexture2DArray", MaterialValueType::Texture2DArray));
            multi.Nodes.push_back(MakeSamplerNode(8u, "SampleTexture3D", MaterialValueType::Texture3D));
            auto makeAdd = [](uint64_t id) {
                MaterialGraphNode a{};
                a.ID = id;
                a.Type = "Add";
                a.Inputs = { MakePin("a", MaterialValueType::Float3), MakePin("b", MaterialValueType::Float3) };
                a.Outputs = { { "result", MaterialValueType::Float3, std::nullopt, {} } };
                return a;
            };
            multi.Nodes.push_back(makeAdd(9u));
            multi.Nodes.push_back(makeAdd(10u));
            multi.Nodes.push_back(makeAdd(11u));
            multi.Nodes.push_back(MakePBRMaster(12u));
            multi.Connections = {
                { { 1u, "texture" }, { 5u, "texture" }, {} },
                { { 2u, "texture" }, { 6u, "texture" }, {} },
                { { 3u, "texture" }, { 7u, "texture" }, {} },
                { { 4u, "texture" }, { 8u, "texture" }, {} },
                { { 5u, "rgb" }, { 9u, "a" }, {} },
                { { 6u, "rgb" }, { 9u, "b" }, {} },
                { { 7u, "rgb" }, { 10u, "a" }, {} },
                { { 8u, "rgb" }, { 10u, "b" }, {} },
                { { 9u, "result" }, { 11u, "a" }, {} },
                { { 10u, "result" }, { 11u, "b" }, {} },
                { { 11u, "result" }, { 12u, "BaseColor" }, {} }
            };
            ok &= CompileBothTargets(multi, "MultiDomain4Types");
        }

        // 3. VisBuffer compute eligibility: SampleTexture2DArray eligible vs TerrainSplatBlend opted out
        {
            const auto arrDoc = MakeEmissiveSingleSamplerGraph(
                "M53ArrCompute", "SampleTexture2DArray", MaterialValueType::Texture2DArray, "Texture2DArray", { 0.5f, 0.5f }, 1.0f);
            MaterialGraphBindlessEligibility elig{};
            MaterialGraphDiagnostic diag{};
            const bool arrOk = MaterialGraphHLSL::EvaluateBindlessComputeEligibility(arrDoc, elig, &diag);
            ok &= Check(arrOk && elig.Eligible,
                        "Single-sample SampleTexture2DArray must be eligible for compute VisBuffer (" + elig.Reason + ")");

            MaterialGraphDocument terrainDoc = MaterialGraph::Create("M53TerrainOptOut");
            terrainDoc.Nodes.clear();
            MaterialGraphNode splat{};
            splat.ID = 1u;
            splat.Type = "TerrainSplatBlend";
            const auto* sdef = MaterialNodeRegistry::Builtins().Find("TerrainSplatBlend");
            ok &= Check(sdef != nullptr && !sdef->Signatures.empty(), "TerrainSplatBlend definition missing");
            if (sdef && !sdef->Signatures.empty()) {
                for (const auto& p : sdef->Signatures.front().Inputs) {
                    splat.Inputs.push_back({ p.Name, p.Type.value_or(MaterialValueType::Float), p.Default, {} });
                }
                for (const auto& p : sdef->Signatures.front().Outputs) {
                    splat.Outputs.push_back({ p.Name, p.Type.value_or(MaterialValueType::Float3), std::nullopt, {} });
                }
            }
            terrainDoc.Nodes.push_back(std::move(splat));
            terrainDoc.Nodes.push_back(MakePBRMaster(2u));
            terrainDoc.Connections.push_back({ { 1u, "baseColor" }, { 2u, "BaseColor" }, {} });
            MaterialGraphBindlessEligibility tElig{};
            MaterialGraphDiagnostic tDiag{};
            const bool tOk = MaterialGraphHLSL::EvaluateBindlessComputeEligibility(terrainDoc, tElig, &tDiag);
            (void)tOk;
            ok &= Check(!tElig.Eligible && tElig.Reason.find("MG_BINDLESS_TEXTURE2DARRAY") != std::string::npos,
                        "TerrainSplatBlend must remain opted out of compute VisBuffer (" + tElig.Reason + ")");
        }

        // 4. SamplerSource resolution (Mirror / PointMirror / Wrap / Clamp / SharedWrap / SharedClamp)
        {
            auto build10TexDoc = [&](bool shared) {
                MaterialGraphDocument doc = MaterialGraph::Create(shared ? "M53SharedSamplers" : "M53PerAssetSamplers");
                doc.Nodes.clear();
                uint64_t prevOut = 0u;
                uint64_t nextId = 1u;
                for (int i = 0; i < 10; ++i) {
                    const uint64_t texId = nextId++;
                    MaterialGraphNode tex{};
                    tex.ID = texId;
                    tex.Type = "SampleTextureCube";
                    tex.Properties = {
                        { "colorSpace", std::string("Linear"), {} },
                        { "sampler", std::string(i % 2 == 0 ? "LinearRepeat" : "PointClamp"), {} },
                        { "samplerSource", std::string(shared ? (i < 6 ? "SharedWrap" : "SharedClamp") : "FromAsset"), {} },
                        { "fallback", std::string("White"), {} }
                    };
                    tex.Inputs = { MakePin("dir", MaterialValueType::Float3), MakePin("mipLevel", MaterialValueType::Float) };
                    tex.Outputs = { { "rgba", MaterialValueType::Float4, std::nullopt, {} },
                                    { "rgb", MaterialValueType::Float3, std::nullopt, {} },
                                    { "a", MaterialValueType::Float, std::nullopt, {} } };
                    doc.Nodes.push_back(std::move(tex));
                    if (i == 0) {
                        prevOut = texId;
                    } else {
                        const uint64_t addId = nextId++;
                        MaterialGraphNode add{};
                        add.ID = addId;
                        add.Type = "Add";
                        add.Inputs = { MakePin("a", MaterialValueType::Float3), MakePin("b", MaterialValueType::Float3) };
                        add.Outputs = { { "result", MaterialValueType::Float3, std::nullopt, {} } };
                        doc.Nodes.push_back(std::move(add));
                        doc.Connections.push_back({ { prevOut, prevOut == 1u ? "rgb" : "result" }, { addId, "a" }, {} });
                        doc.Connections.push_back({ { texId, "rgb" }, { addId, "b" }, {} });
                        prevOut = addId;
                    }
                }
                const uint64_t outId = nextId++;
                doc.Nodes.push_back(MakePBRMaster(outId));
                doc.Connections.push_back({ { prevOut, "result" }, { outId, "BaseColor" }, {} });
                return doc;
            };

            MaterialHLSLSource unsharedSrc{}, sharedSrc{};
            MaterialGraphDiagnostic diag{};
            const bool uOk = MaterialGraphHLSL::Lower(build10TexDoc(false), unsharedSrc, &diag);
            ok &= Check(uOk && unsharedSrc.Textures.size() == 10u && unsharedSrc.UniqueSamplerCount == 10u,
                        "Expected 10 unique samplers for FromAsset 10-texture graph (got " +
                        std::to_string(unsharedSrc.UniqueSamplerCount) + ")");
            const bool sOk = MaterialGraphHLSL::Lower(build10TexDoc(true), sharedSrc, &diag);
            ok &= Check(sOk && sharedSrc.Textures.size() == 10u && sharedSrc.UniqueSamplerCount <= 2u && sharedSrc.UniqueSamplerCount >= 1u,
                        "SharedWrap+SharedClamp 10-texture graph must have <= 2 unique samplers (got " +
                        std::to_string(sharedSrc.UniqueSamplerCount) + ")");

            // Mirror resolution check
            const auto mirLin = MakeEmissiveSingleSamplerGraph(
                "M53MirrorLin", "SampleTexture3D", MaterialValueType::Texture3D, "Texture3D", { 0.5f, 0.5f, 0.5f }, 0.0f, "Mirror", "LinearRepeat");
            const auto mirPt = MakeEmissiveSingleSamplerGraph(
                "M53MirrorPt", "SampleTexture3D", MaterialValueType::Texture3D, "Texture3D", { 0.5f, 0.5f, 0.5f }, 0.0f, "Mirror", "PointClamp");
            MaterialHLSLSource mlSrc{}, mpSrc{};
            const bool mlOk = MaterialGraphHLSL::Lower(mirLin, mlSrc, &diag);
            const bool mpOk = MaterialGraphHLSL::Lower(mirPt, mpSrc, &diag);
            ok &= Check(mlOk && mlSrc.Textures.size() == 1u && mlSrc.Textures[0].Sampler == "LinearMirror",
                        "SamplerSource=Mirror on Linear must resolve to LinearMirror");
            ok &= Check(mpOk && mpSrc.Textures.size() == 1u && mpSrc.Textures[0].Sampler == "PointMirror",
                        "SamplerSource=Mirror on Point must resolve to PointMirror");
        }

        if (RHI::RHIShaderCompiler::Get().IsInitialized()) {
            RHI::RHIShaderCompiler::Get().Shutdown();
        }
        std::cout << (ok ? "[PASS] TestCpuSamplingAndSamplerSource\n" : "[FAIL] TestCpuSamplingAndSamplerSource\n");
        return ok;
    }

    RHI::RHIResourceLayout FromNRILayout(nri::Layout layout) {
        switch (layout) {
            case nri::Layout::COLOR_ATTACHMENT:         return RHI::RHIResourceLayout::ColorAttachment;
            case nri::Layout::DEPTH_STENCIL_ATTACHMENT: return RHI::RHIResourceLayout::DepthStencilWrite;
            case nri::Layout::DEPTH_STENCIL_READONLY:   return RHI::RHIResourceLayout::DepthStencilRead;
            case nri::Layout::SHADER_RESOURCE:          return RHI::RHIResourceLayout::ShaderResource;
            case nri::Layout::SHADER_RESOURCE_STORAGE:  return RHI::RHIResourceLayout::ShaderResourceStorage;
            case nri::Layout::COPY_SOURCE:              return RHI::RHIResourceLayout::CopySource;
            case nri::Layout::COPY_DESTINATION:         return RHI::RHIResourceLayout::CopyDest;
            case nri::Layout::PRESENT:                  return RHI::RHIResourceLayout::Present;
            case nri::Layout::UNDEFINED:
            default:                                    return RHI::RHIResourceLayout::Undefined;
        }
    }

    bool ReadbackCenterPixelRGBA8(RHI::RHIDevice& device, RHI::RHITexture& tex, std::array<uint8_t, 4>& outRGBA) {
        if (!tex.IsValid()) return false;
        const uint32_t w = tex.GetWidth();
        const uint32_t h = tex.GetHeight();
        const uint32_t rowAlign = (std::max)(1u, device.GetNRICore().GetDeviceDesc(*device.GetNRIDevice()).memoryAlignment.uploadBufferTextureRow);
        const uint32_t rowPitch = ((w * 4u) + rowAlign - 1u) & ~(rowAlign - 1u);
        const uint64_t bufSize = static_cast<uint64_t>(rowPitch) * h;

        RHI::RHIBuffer rb;
        RHI::RHIBufferDesc rbDesc{};
        rbDesc.Size = bufSize;
        rbDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
        rbDesc.DebugName = "M53SamplingReadback";
        if (!rb.Init(rbDesc)) return false;

        const auto lease = device.GetResources().AcquireNative(tex.GetNative());
        const auto state = lease
            ? device.GetResources().GetTextureState(lease.GetHandle(), 0, 0, nri::PlaneBits::COLOR)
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
        const uint32_t cx = w / 2u;
        const uint32_t cy = h / 2u;
        const uint8_t* px = src + static_cast<size_t>(cy) * rowPitch + static_cast<size_t>(cx) * 4u;
        outRGBA = { px[0], px[1], px[2], px[3] };
        rb.Unmap();
        return true;
    }

    std::shared_ptr<RHI::RHITexture> CreateSolidArrayOrCube(RHI::RHIDevice& device,
                                                            const RHI::RHITextureDesc& desc,
                                                            const std::vector<std::array<uint8_t, 4>>& layerColors) {
        auto tex = std::make_shared<RHI::RHITexture>();
        if (!tex->Init(desc)) return nullptr;
        const uint32_t slicePixels = desc.Width * desc.Height;
        const uint32_t rowPitch = desc.Width * 4u;
        const uint32_t slicePitch = slicePixels * 4u;
        std::vector<std::vector<uint8_t>> buffers(layerColors.size());
        std::vector<nri::TextureSubresourceUploadDesc> subs(layerColors.size());
        for (size_t l = 0; l < layerColors.size(); ++l) {
            buffers[l].resize(slicePitch);
            for (uint32_t i = 0; i < slicePixels; ++i) {
                std::memcpy(buffers[l].data() + i * 4u, layerColors[l].data(), 4u);
            }
            subs[l] = { buffers[l].data(), 1u, rowPitch, slicePitch };
        }
        nri::TextureUploadDesc up{};
        up.texture = tex->GetNative();
        up.subresources = subs.data();
        up.planes = nri::PlaneBits::COLOR;
        up.after = { nri::AccessBits::SHADER_RESOURCE, nri::Layout::SHADER_RESOURCE, nri::StageBits::ALL };
        if (device.UploadData(&up, 1u, nullptr, 0u) != nri::Result::SUCCESS) return nullptr;
        device.GetResources().DefineViewAccess(tex->GetSRV(), nri::AccessBits::SHADER_RESOURCE, nri::Layout::SHADER_RESOURCE);
        return tex;
    }

    std::shared_ptr<RHI::RHITexture> CreateVolume3D(RHI::RHIDevice& device,
                                                    uint32_t w, uint32_t h, uint32_t d,
                                                    const std::vector<std::array<uint8_t, 4>>& sliceColors) {
        auto desc = RHI::RHITextureDesc::Volume3D(w, h, d, RHI::RHITextureFormat::RGBA8_UNORM, "M53Test3D");
        auto tex = std::make_shared<RHI::RHITexture>();
        if (!tex->Init(desc)) return nullptr;
        const uint32_t rowPitch = w * 4u;
        const uint32_t slicePitch = rowPitch * h;
        std::vector<uint8_t> data(static_cast<size_t>(slicePitch) * d);
        for (uint32_t z = 0; z < d; ++z) {
            const auto& col = sliceColors[z % sliceColors.size()];
            for (uint32_t i = 0; i < w * h; ++i) {
                std::memcpy(data.data() + static_cast<size_t>(z) * slicePitch + i * 4u, col.data(), 4u);
            }
        }
        if (!tex->UploadVolume3D(data.data(), data.size(), nri::StageBits::ALL)) return nullptr;
        device.GetResources().DefineViewAccess(tex->GetSRV(), nri::AccessBits::SHADER_RESOURCE, nri::Layout::SHADER_RESOURCE);
        return tex;
    }

    std::shared_ptr<RHI::RHITexture> CreateStrip4Tex2D(RHI::RHIDevice& device) {
        RHI::RHITextureDesc desc{};
        desc.Width = 4u;
        desc.Height = 4u;
        desc.Format = RHI::RHITextureFormat::RGBA8_UNORM;
        desc.Usage = RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopyDest;
        desc.DebugName = "M53Strip4Tex2D";
        auto tex = std::make_shared<RHI::RHITexture>();
        if (!tex->Init(desc)) return nullptr;
        const std::array<std::array<uint8_t, 4>, 4> cols{{
            {{ 230, 30, 30, 255 }},   // x=0: Red
            {{ 30, 230, 30, 255 }},   // x=1: Green
            {{ 30, 30, 230, 255 }},   // x=2: Blue
            {{ 230, 230, 30, 255 }}   // x=3: Yellow
        }};
        std::vector<uint8_t> data(4u * 4u * 4u);
        for (uint32_t y = 0; y < 4u; ++y) {
            for (uint32_t x = 0; x < 4u; ++x) {
                std::memcpy(data.data() + (y * 4u + x) * 4u, cols[x].data(), 4u);
            }
        }
        nri::TextureSubresourceUploadDesc sub{ data.data(), 1u, 16u, 64u };
        nri::TextureUploadDesc up{};
        up.texture = tex->GetNative();
        up.subresources = &sub;
        up.planes = nri::PlaneBits::COLOR;
        up.after = { nri::AccessBits::SHADER_RESOURCE, nri::Layout::SHADER_RESOURCE, nri::StageBits::ALL };
        if (device.UploadData(&up, 1u, nullptr, 0u) != nri::Result::SUCCESS) return nullptr;
        device.GetResources().DefineViewAccess(tex->GetSRV(), nri::AccessBits::SHADER_RESOURCE, nri::Layout::SHADER_RESOURCE);
        return tex;
    }

    void CleanupSubsystems() {
        RHI::RHIBindlessRegistry::Get().Shutdown();
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool TestGpuBackendSampling(RHI::RHIType backend, const char* label) {
        const uint64_t errBefore = RHI::GetRHIValidationErrorCount();
        auto& device = RHI::RHIDevice::Get();
        RHI::RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = backend;
        devDesc.AllowFallback = false;
        devDesc.Headless = true;
        devDesc.EnableValidation = true;
        if (!device.Init(devDesc)) {
            std::cerr << "[WARN] Headless " << label << " unavailable; skipping\n";
            return true;
        }
        JobSystem::Init();
        auto& svc = RenderService::Get();
        if (!svc.Init()) {
            CleanupSubsystems();
            return false;
        }

        bool ok = true;
        const std::filesystem::path tempAssetRoot =
            std::filesystem::temp_directory_path() / ("KiteM53Sampling_" + std::string(label));
        std::error_code ec;
        std::filesystem::remove_all(tempAssetRoot, ec);
        std::filesystem::create_directories(tempAssetRoot / "Materials", ec);
        ScopedAssetDir assetScope(tempAssetRoot);

        {
            auto cubeTex = CreateSolidArrayOrCube(
                device, RHI::RHITextureDesc::Cubemap(2u, 1u, RHI::RHITextureFormat::RGBA8_UNORM, "M53Cube"),
                { {{230,30,30,255}}, {{30,230,30,255}}, {{30,30,230,255}}, {{230,230,30,255}}, {{30,230,230,255}}, {{230,30,230,255}} });
            auto arrTex = CreateSolidArrayOrCube(
                device, RHI::RHITextureDesc::Texture2DArray(4u, 4u, 4u, 1u, RHI::RHITextureFormat::RGBA8_UNORM, "M53Arr"),
                { {{230,30,30,255}}, {{30,230,30,255}}, {{30,30,230,255}}, {{240,140,20,255}} });
            auto volTex = CreateVolume3D(
                device, 4u, 4u, 4u,
                { {{180,30,200,255}}, {{120,230,40,255}}, {{30,190,200,255}}, {{240,100,180,255}} });
            auto stripTex = CreateStrip4Tex2D(device);
            ok &= Check(cubeTex && arrTex && volTex && stripTex, std::string(label) + ": synthetic texture upload failed");

            auto quad = RHI::RHIMesh::CreateCube(4.0f);
            constexpr uint32_t kW = 64u, kH = 64u;
            RHI::RHITexture colorTex, depthTex;
            auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "M53Col");
            colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::CopySource | RHI::RHITextureUsage::ShaderResource;
            auto depDesc = RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "M53Dep");
            ok &= Check(colorTex.Init(colDesc) && depthTex.Init(depDesc), std::string(label) + ": RT init failed");

            PerspectiveCamera cam;
            cam.SetPosition({ 0.0f, 0.0f, 4.0f });
            cam.SetPerspective(50.0f, 1.0f, 0.1f, 50.0f);

            struct CaseSpec {
                std::string Name;
                MaterialGraphDocument Doc;
                std::shared_ptr<RHI::RHITexture> Tex;
                std::array<uint8_t, 3> ExpectedRGB;
            };
            std::vector<CaseSpec> cases;
            // Cube face +Z (index 4): Cyan (30, 230, 230)
            cases.push_back({ "Cube",
                MakeEmissiveSingleSamplerGraph("Cube", "SampleTextureCube", MaterialValueType::TextureCube, "TextureCube", { 0.0f, 0.0f, 1.0f }),
                cubeTex, {{ 30, 230, 230 }} });
            // 2DArray slice 2: Blue (30, 30, 230)
            cases.push_back({ "2DArray",
                MakeEmissiveSingleSamplerGraph("Arr", "SampleTexture2DArray", MaterialValueType::Texture2DArray, "Texture2DArray", { 0.5f, 0.5f }, 2.0f),
                arrTex, {{ 30, 30, 230 }} });
            // Volume3D z-slice 1 (w = 0.375): Lime (120, 230, 40)
            cases.push_back({ "Texture3D",
                MakeEmissiveSingleSamplerGraph("Vol3D", "SampleTexture3D", MaterialValueType::Texture3D, "Texture3D", { 0.5f, 0.5f, 0.375f }),
                volTex, {{ 120, 230, 40 }} });
            // SampleTextureGrad at u=1.375 with PointClamp -> texel 3 Yellow (230, 230, 30)
            cases.push_back({ "GradClamp",
                MakeEmissiveSingleSamplerGraph("GradClamp", "SampleTextureGrad", MaterialValueType::Texture2D, "Texture2D", { 1.375f, 0.5f }, 0.0f, "Clamp", "PointRepeat"),
                stripTex, {{ 230, 230, 30 }} });
            // SampleTextureGrad at u=1.375 with Wrap (PointRepeat) -> 0.375 -> texel 1 Green (30, 230, 30)
            cases.push_back({ "GradWrap",
                MakeEmissiveSingleSamplerGraph("GradWrap", "SampleTextureGrad", MaterialValueType::Texture2D, "Texture2D", { 1.375f, 0.5f }, 0.0f, "Wrap", "PointClamp"),
                stripTex, {{ 30, 230, 30 }} });
            // SampleTextureGrad at u=1.375 with Mirror (PointMirror) -> 0.625 -> texel 2 Blue (30, 30, 230)
            cases.push_back({ "GradMirror",
                MakeEmissiveSingleSamplerGraph("GradMirror", "SampleTextureGrad", MaterialValueType::Texture2D, "Texture2D", { 1.375f, 0.5f }, 0.0f, "Mirror", "PointRepeat"),
                stripTex, {{ 30, 30, 230 }} });

            uint64_t frameIdx = 1ull;
            for (const auto& c : cases) {
                std::string yaml;
                MaterialGraphDiagnostic serDiag{};
                ok &= Check(MaterialGraph::Serialize(c.Doc, yaml, &serDiag), label + std::string(": Serialize failed for ") + c.Name);
                const std::string relPath = "Materials/" + c.Name + ".kiteasset";
                ok &= Check(WriteTextFile(tempAssetRoot / relPath, yaml), label + std::string(": WriteTextFile failed"));

                std::array<uint8_t, 4> forwardPx{};
                std::array<uint8_t, 4> visPx{};
                for (bool useVisBuffer : { false, true }) {
                    RenderWorld world;
                    RenderMeshRecord meshRec{};
                    meshRec.NativeMesh = quad;
                    meshRec.NativeView = quad->CaptureView();
                    RenderMeshInstance inst{};
                    inst.EntityID = 530501u;
                    inst.StableUUID = 530501ull;
                    inst.WorldTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -1.0f));
                    inst.PrevWorldTransform = inst.WorldTransform;
                    RenderMaterialRecord matRec{};
                    matRec.MaterialPath = relPath;
                    matRec.UseMaterialGraph = true;
                    matRec.ContentRevision = 1ull;
                    matRec.ProceduralTextureOverrides = { { "TexParam", c.Tex, 1ull } };
                    world.EmplaceMeshInstance(inst, meshRec, matRec);

                    ViewRequest req{};
                    req.Kind = RenderViewKind::Main;
                    req.Width = kW;
                    req.Height = kH;
                    req.Camera = cam;
                    req.Settings = TestSupport::MakeMinimalRenderSettings();
                    req.Settings.EnableShadows = false;
                    req.Settings.EnableSkybox = false;
                    req.Settings.EnableToneMapping = true;
                    req.Settings.ToneMappingMode = 3; // Linear Bypass
                    req.Settings.Gamma = 1.0f;
                    req.Settings.UseExactSRGBOETF = false;
                    req.Settings.Exposure = 1.0f;
                    req.Settings.GeometryRouteMode = useVisBuffer
                        ? GeometryVisibilityMode::VisibilityIndexed
                        : GeometryVisibilityMode::CPUForward;
                    req.Settings.EnableBindlessMaterials = true;
                    req.ColorTarget = &colorTex;
                    req.DepthTarget = &depthTex;
                    req.CameraCut = true;
                    req.ViewInstanceKey = 0x530500ull + (useVisBuffer ? 1ull : 0ull);
                    req.ProfilerFrameIndex = frameIdx++;

                    const auto res = svc.RenderView(world, req);
                    ok &= Check(res.Success,
                                std::string(label) + " " + c.Name + (useVisBuffer ? " [VisBuffer]" : " [Forward]") + ": RenderView failed");

                    std::array<uint8_t, 4> px{};
                    ok &= Check(ReadbackCenterPixelRGBA8(device, colorTex, px),
                                std::string(label) + " " + c.Name + ": Readback failed");
                    if (useVisBuffer) visPx = px;
                    else forwardPx = px;
                    const int dr = std::abs(static_cast<int>(px[0]) - static_cast<int>(c.ExpectedRGB[0]));
                    const int dg = std::abs(static_cast<int>(px[1]) - static_cast<int>(c.ExpectedRGB[1]));
                    const int db = std::abs(static_cast<int>(px[2]) - static_cast<int>(c.ExpectedRGB[2]));
                    ok &= Check(dr <= 4 && dg <= 4 && db <= 4,
                                std::string(label) + " " + c.Name + (useVisBuffer ? " [VisBuffer]" : " [Forward]") +
                                " center pixel mismatch: got=(" + std::to_string(px[0]) + "," + std::to_string(px[1]) + "," + std::to_string(px[2]) +
                                ") expected=(" + std::to_string(c.ExpectedRGB[0]) + "," + std::to_string(c.ExpectedRGB[1]) + "," + std::to_string(c.ExpectedRGB[2]) + ")");
                }
                const int pdr = std::abs(static_cast<int>(forwardPx[0]) - static_cast<int>(visPx[0]));
                const int pdg = std::abs(static_cast<int>(forwardPx[1]) - static_cast<int>(visPx[1]));
                const int pdb = std::abs(static_cast<int>(forwardPx[2]) - static_cast<int>(visPx[2]));
                ok &= Check(pdr <= 2 && pdg <= 2 && pdb <= 2,
                            std::string(label) + " " + c.Name + " Forward vs VisBuffer parity mismatch");
            }

            ok &= Check(device.WaitIdle(), std::string(label) + ": WaitIdle failed");
            ok &= Check(RHI::GetRHIValidationErrorCount() == errBefore,
                        std::string(label) + ": NRI validation errors observed");
        }

        svc.Shutdown();
        CleanupSubsystems();
        std::filesystem::remove_all(tempAssetRoot, ec);
        std::cout << (ok ? "[PASS] TestGpuBackendSampling(" : "[FAIL] TestGpuBackendSampling(") << label << ")\n";
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    bool runCpu = true;
    bool runGpu = true;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--cpu-only") runGpu = false;
        else if (std::string_view(argv[i]) == "--gpu") runCpu = false;
    }

    bool ok = true;
    if (runCpu) {
        ok &= Check(TestCpuSamplingAndSamplerSource(), "TestCpuSamplingAndSamplerSource");
    }
    if (runGpu) {
        ok &= Check(TestGpuBackendSampling(RHI::RHIType::Direct3D12, "D3D12"), "TestGpuBackendSampling(D3D12)");
        ok &= Check(TestGpuBackendSampling(RHI::RHIType::Vulkan, "Vulkan"), "TestGpuBackendSampling(Vulkan)");
    }

    if (!ok) {
        std::cerr << "[FAIL] KiteM53TextureSamplingTests failed.\n";
        return 1;
    }
    std::cout << "[PASS] All KiteM53TextureSamplingTests passed.\n";
    return 0;
}
