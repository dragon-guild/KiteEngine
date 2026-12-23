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
#include <Kite/Entity.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/MaterialSurfaceShader.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectSerializer.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIDiagnostics.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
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
#include <iomanip>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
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

    void SetDefault(MaterialGraphNode& n, std::string_view pinName, MaterialValue val) {
        for (auto& in : n.Inputs) {
            if (in.Name == pinName) {
                in.Default = std::move(val);
                return;
            }
        }
    }

    void Connect(MaterialGraphDocument& doc, uint64_t dstID, std::string_view dstPin, uint64_t srcID, std::string_view srcPin) {
        doc.Connections.push_back({
            { srcID, std::string(srcPin) },
            { dstID, std::string(dstPin) },
            {}
        });
    }

    MaterialGraphDocument MakeMultiTextureGraph(const std::string& name, uint32_t texCount, float gainDefault = 0.75f) {
        MaterialGraphDocument doc = MaterialGraph::Create(name);
        doc.Nodes.clear();
        doc.SurfaceType = "Opaque";
        doc.Parameters.push_back({ "Gain", MaterialValue{ MaterialValueType::Float, { gainDefault } }, {} });

        uint64_t nextID = 10ull;
        std::vector<uint64_t> sampleIDs;
        sampleIDs.reserve(texCount);
        for (uint32_t i = 0u; i < texCount; ++i) {
            const uint64_t texObjID = nextID++;
            MaterialGraphNode texObj{};
            texObj.ID = texObjID;
            texObj.Type = "TextureObjectParameter";
            texObj.Properties = {
                { "parameterName", std::string("Tex" + std::to_string(i)), {} },
                { "textureType", std::string("Texture2D"), {} },
                { "texturePath", std::string("textures/t" + std::to_string(i) + ".png"), {} },
                { "colorSpace", std::string("Linear"), {} },
                { "sampler", std::string("LinearRepeat"), {} },
                { "fallback", std::string("White"), {} }
            };
            texObj.Outputs = { { "texture", MaterialValueType::Texture2D, std::nullopt, {} } };
            doc.Nodes.push_back(std::move(texObj));

            const uint64_t sampID = nextID++;
            MaterialGraphNode samp{};
            samp.ID = sampID;
            samp.Type = "SampleTexture2D";
            samp.Properties = {
                { "colorSpace", std::string("Linear"), {} },
                { "sampler", std::string("LinearRepeat"), {} },
                { "samplerSource", std::string("FromAsset"), {} },
                { "fallback", std::string("White"), {} }
            };
            samp.Inputs = {
                { "texture", MaterialValueType::Texture2D, std::nullopt, {} },
                MakePin("uv", MaterialValueType::Float2)
            };
            SetDefault(samp, "uv", MaterialValue{ MaterialValueType::Float2, { 0.5f, 0.5f } });
            samp.Outputs = {
                { "rgba", MaterialValueType::Float4, std::nullopt, {} },
                { "rgb", MaterialValueType::Float3, std::nullopt, {} },
                { "a", MaterialValueType::Float, std::nullopt, {} }
            };
            doc.Nodes.push_back(std::move(samp));
            Connect(doc, sampID, "texture", texObjID, "texture");
            sampleIDs.push_back(sampID);
        }

        uint64_t accumID = sampleIDs[0];
        std::string accumPin = "rgb";
        for (size_t i = 1; i < sampleIDs.size(); ++i) {
            const uint64_t addID = nextID++;
            MaterialGraphNode addNode{};
            addNode.ID = addID;
            addNode.Type = "Add";
            addNode.Inputs = {
                MakePin("a", MaterialValueType::Float3),
                MakePin("b", MaterialValueType::Float3)
            };
            addNode.Outputs = { { "result", MaterialValueType::Float3, std::nullopt, {} } };
            doc.Nodes.push_back(std::move(addNode));
            Connect(doc, addID, "a", accumID, accumPin);
            Connect(doc, addID, "b", sampleIDs[i], "rgb");
            accumID = addID;
            accumPin = "result";
        }

        const uint64_t invConstID = nextID++;
        MaterialGraphNode invConst{};
        invConst.ID = invConstID;
        invConst.Type = "Constant";
        invConst.Properties = { { "value", MaterialValue{ MaterialValueType::Float, { 1.0f / static_cast<float>(texCount) } }, {} } };
        invConst.Outputs = { { "value", MaterialValueType::Float, std::nullopt, {} } };
        doc.Nodes.push_back(std::move(invConst));

        const uint64_t avgID = nextID++;
        MaterialGraphNode avgMul{};
        avgMul.ID = avgID;
        avgMul.Type = "Multiply";
        avgMul.Inputs = {
            MakePin("a", MaterialValueType::Float3),
            MakePin("b", MaterialValueType::Float)
        };
        avgMul.Outputs = { { "result", MaterialValueType::Float3, std::nullopt, {} } };
        doc.Nodes.push_back(std::move(avgMul));
        Connect(doc, avgID, "a", accumID, accumPin);
        Connect(doc, avgID, "b", invConstID, "value");

        const uint64_t gainRefID = nextID++;
        MaterialGraphNode gainRef{};
        gainRef.ID = gainRefID;
        gainRef.Type = "ParameterRef";
        gainRef.Attributes = { { "parameter", std::string("Gain"), {} } };
        gainRef.Outputs = { { "value", MaterialValueType::Float, std::nullopt, {} } };
        doc.Nodes.push_back(std::move(gainRef));

        const uint64_t scaledID = nextID++;
        MaterialGraphNode scaledMul{};
        scaledMul.ID = scaledID;
        scaledMul.Type = "Multiply";
        scaledMul.Inputs = {
            MakePin("a", MaterialValueType::Float3),
            MakePin("b", MaterialValueType::Float)
        };
        scaledMul.Outputs = { { "result", MaterialValueType::Float3, std::nullopt, {} } };
        doc.Nodes.push_back(std::move(scaledMul));
        Connect(doc, scaledID, "a", avgID, "result");
        Connect(doc, scaledID, "b", gainRefID, "value");

        const uint64_t masterID = nextID++;
        MaterialGraphNode master = MakePBRMaster(masterID);
        SetDefault(master, "BaseColor", MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f } });
        SetDefault(master, "Metallic", MaterialValue{ MaterialValueType::Float, { 0.0f } });
        SetDefault(master, "Roughness", MaterialValue{ MaterialValueType::Float, { 1.0f } });
        doc.Nodes.push_back(std::move(master));
        Connect(doc, masterID, "Emission", scaledID, "result");
        return doc;
    }

    bool TestCpuBudgetAndLint() {
        bool ok = true;
        MaterialGraphDiagnostic diag{};

        // 1. 8-texture graph: 64B header + scalar Gain at offset 64B
        {
            const auto doc8 = MakeMultiTextureGraph("Budget8", 8u, 0.75f);
            MaterialGraphBindlessEligibility elig{}, cElig{};
            ok &= Check(MaterialGraphHLSL::EvaluateBindlessEligibility(doc8, elig, &diag) &&
                        elig.Eligible && elig.TextureCount == 8u,
                        "8-tex graph must be bindless eligible with TextureCount == 8");
            ok &= Check(MaterialGraphHLSL::EvaluateBindlessComputeEligibility(doc8, cElig, &diag) &&
                        cElig.Eligible && cElig.TextureCount == 8u,
                        "8-tex graph must be bindless compute eligible with TextureCount == 8");

            MaterialHLSLSource fwdSrc{}, cmpSrc{};
            ok &= Check(MaterialGraphHLSL::LowerBindless(doc8, fwdSrc, nullptr, &diag), "8-tex LowerBindless failed");
            ok &= Check(MaterialGraphHLSL::LowerBindlessCompute(doc8, cmpSrc, nullptr, &diag), "8-tex LowerBindlessCompute failed");
            for (const auto* src : { &fwdSrc, &cmpSrc }) {
                ok &= Check(src->BindlessHeaderBytes == 64u, "8-tex BindlessHeaderBytes must be 64");
                ok &= Check(src->ComputeParamPayloadBytes == 80u, "8-tex ComputeParamPayloadBytes must be 80");
                ok &= Check(src->ComputeParamLayout.size() == 1u &&
                            src->ComputeParamLayout[0].Name == "Gain" &&
                            src->ComputeParamLayout[0].ByteOffset == 64u,
                            "8-tex Gain parameter must start at offset 64");
                ok &= Check(src->SurfaceFunction.find("mg_BindlessTex0") != std::string::npos &&
                            src->SurfaceFunction.find("mg_BindlessTex1") != std::string::npos &&
                            src->SurfaceFunction.find("mg_BindlessSmp0") != std::string::npos &&
                            src->SurfaceFunction.find("mg_BindlessSmp1") != std::string::npos,
                            "8-tex HLSL must emit Tex0/1 and Smp0/1");
                ok &= Check(src->SurfaceFunction.find("mg_BindlessTex2") == std::string::npos &&
                            src->SurfaceFunction.find("mg_BindlessTex3") == std::string::npos,
                            "8-tex HLSL must not emit Tex2/3");
            }
        }

        // 2. 12-texture and 16-texture graphs: 128B header + Gain at offset 128B + DXIL/SPIR-V compile
        for (uint32_t count : { 12u, 16u }) {
            const auto docN = MakeMultiTextureGraph("Budget" + std::to_string(count), count, 0.75f);
            MaterialGraphBindlessEligibility elig{}, cElig{};
            ok &= Check(MaterialGraphHLSL::EvaluateBindlessEligibility(docN, elig, &diag) &&
                        elig.Eligible && elig.TextureCount == count,
                        std::to_string(count) + "-tex graph must be bindless eligible");
            ok &= Check(MaterialGraphHLSL::EvaluateBindlessComputeEligibility(docN, cElig, &diag) &&
                        cElig.Eligible && cElig.TextureCount == count,
                        std::to_string(count) + "-tex graph must be bindless compute eligible");

            MaterialHLSLSource fwdSrc{}, cmpSrc{};
            ok &= Check(MaterialGraphHLSL::LowerBindless(docN, fwdSrc, nullptr, &diag),
                        std::to_string(count) + "-tex LowerBindless failed");
            ok &= Check(MaterialGraphHLSL::LowerBindlessCompute(docN, cmpSrc, nullptr, &diag),
                        std::to_string(count) + "-tex LowerBindlessCompute failed");
            for (const auto* src : { &fwdSrc, &cmpSrc }) {
                ok &= Check(src->BindlessHeaderBytes == 128u,
                            std::to_string(count) + "-tex BindlessHeaderBytes must be 128");
                ok &= Check(src->ComputeParamPayloadBytes == 144u,
                            std::to_string(count) + "-tex ComputeParamPayloadBytes must be 144");
                ok &= Check(src->ComputeParamLayout.size() == 1u &&
                            src->ComputeParamLayout[0].Name == "Gain" &&
                            src->ComputeParamLayout[0].ByteOffset == 128u,
                            std::to_string(count) + "-tex Gain parameter must start at offset 128");
                ok &= Check(src->SurfaceFunction.find("mg_BindlessTex2") != std::string::npos &&
                            src->SurfaceFunction.find("mg_BindlessTex3") != std::string::npos &&
                            src->SurfaceFunction.find("mg_BindlessSmp2") != std::string::npos &&
                            src->SurfaceFunction.find("mg_BindlessSmp3") != std::string::npos,
                            std::to_string(count) + "-tex HLSL must emit Tex2/3 and Smp2/3");
            }
        }

        {
            const auto doc16 = MakeMultiTextureGraph("Compile16", 16u, 0.75f);
            CompiledMaterialGraphProgram dxilProg{}, spirvProg{};
            ok &= Check(MaterialGraphProgram::Compile(doc16, RHI::RHIShaderFormat::DXIL, dxilProg, &diag,
                            MaterialNodeRegistry::Builtins(), MaterialHLSLRegistry::Builtins(),
                            MaterialGraphCompilerBackend::DXC, RHI::RHIType::Direct3D12) &&
                        dxilProg.BindlessEligibility.Eligible &&
                        dxilProg.BindlessFragment.IsValid() &&
                        dxilProg.VisMaterialEvalCS.IsValid(),
                        std::string("16-tex DXIL compile failed: ") + diag.Message);
            ok &= Check(ComputeAutoPipelineLayoutRootDwords(dxilProg.BindlessReflection.BuildPipelineLayoutDesc(10u)) <= 64u &&
                        ComputeAutoPipelineLayoutRootDwords(dxilProg.Reflection.BuildPipelineLayoutDesc(10u)) <= 64u,
                        "16-tex DXIL root signature DWORD count must be <= 64");
            ok &= Check(MaterialGraphProgram::Compile(doc16, RHI::RHIShaderFormat::SPIRV, spirvProg, &diag,
                            MaterialNodeRegistry::Builtins(), MaterialHLSLRegistry::Builtins(),
                            MaterialGraphCompilerBackend::DXC, RHI::RHIType::Vulkan) &&
                        spirvProg.BindlessEligibility.Eligible &&
                        spirvProg.BindlessFragment.IsValid() &&
                        spirvProg.VisMaterialEvalCS.IsValid(),
                        std::string("16-tex SPIR-V compile failed: ") + diag.Message);
        }

        // 3. 17-texture graph: MG_BINDLESS_TEXTURE_LIMIT
        {
            const auto doc17 = MakeMultiTextureGraph("Budget17", 17u, 0.75f);
            MaterialGraphBindlessEligibility elig{};
            const bool isElig = MaterialGraphHLSL::EvaluateBindlessEligibility(doc17, elig, &diag);
            ok &= Check(!isElig && !elig.Eligible && elig.TextureCount == 17u &&
                        elig.Reason.find("MG_BINDLESS_TEXTURE_LIMIT") != std::string::npos,
                        "17-tex EvaluateBindlessEligibility must reject with MG_BINDLESS_TEXTURE_LIMIT");
            MaterialHLSLSource failSrc{};
            MaterialGraphDiagnostic failDiag{};
            ok &= Check(!MaterialGraphHLSL::LowerBindless(doc17, failSrc, nullptr, &failDiag) &&
                        failDiag.Code == "MG_BINDLESS_INELIGIBLE" &&
                        failDiag.Message.find("MG_BINDLESS_TEXTURE_LIMIT") != std::string::npos,
                        "17-tex LowerBindless must fail with MG_BINDLESS_INELIGIBLE / MG_BINDLESS_TEXTURE_LIMIT");
        }

        // 4. Cooker AssetLinter M016 warning on 17-tex graph, clean on 16-tex graph
        {
            std::error_code ec;
            const std::filesystem::path root = std::filesystem::temp_directory_path(ec) / "KiteM53Budget16Lint";
            std::filesystem::remove_all(root, ec);
            std::filesystem::create_directories(root / "assets" / "materials", ec);

            auto proj = std::make_shared<Project>();
            auto& cfg = proj->GetConfig();
            cfg.SchemaVersion = ProjectConfig::CurrentSchemaVersion;
            cfg.Name = "M53Budget16Lint";
            cfg.AssetDirectory = "assets";
            cfg.StartScene = "Start.kitescene";
            cfg.DefaultCookProfile = "Shipping";
            cfg.CookProfiles = ProjectConfig::MakeDefaultCookProfiles();
            const std::filesystem::path projPath = root / "M53Budget16Lint.kiteproj";
            ProjectSerializer ser(proj);
            ok &= Check(ser.Serialize(projPath), "Failed to serialize M016 test project");

            std::string yaml16, yaml17;
            ok &= Check(MaterialGraph::Serialize(MakeMultiTextureGraph("Mat16", 16u), yaml16, &diag), "Serialize Mat16 failed");
            ok &= Check(MaterialGraph::Serialize(MakeMultiTextureGraph("Mat17", 17u), yaml17, &diag), "Serialize Mat17 failed");
            ok &= Check(WriteTextFile(root / "assets" / "materials" / "Mat16.kiteasset", yaml16), "Write Mat16 failed");
            ok &= Check(WriteTextFile(root / "assets" / "materials" / "Mat17.kiteasset", yaml17), "Write Mat17 failed");

            const std::string sceneText =
                "Scene: M53Budget16Main\n"
                "Entities:\n"
                "  - Entity: 930001\n"
                "    TagComponent:\n"
                "      Tag: \"Mesh16\"\n"
                "    TransformComponent:\n"
                "      Translation: [0.0, 0.0, 0.0]\n"
                "      Rotation: [1.0, 0.0, 0.0, 0.0]\n"
                "      Scale: [1.0, 1.0, 1.0]\n"
                "    MeshInstance3D:\n"
                "      AssetPath: \"builtin://cube\"\n"
                "    MaterialComponent:\n"
                "      AssetPath: \"materials/Mat16.kiteasset\"\n"
                "  - Entity: 930002\n"
                "    TagComponent:\n"
                "      Tag: \"Mesh17\"\n"
                "    TransformComponent:\n"
                "      Translation: [2.0, 0.0, 0.0]\n"
                "      Rotation: [1.0, 0.0, 0.0, 0.0]\n"
                "      Scale: [1.0, 1.0, 1.0]\n"
                "    MeshInstance3D:\n"
                "      AssetPath: \"builtin://cube\"\n"
                "    MaterialComponent:\n"
                "      AssetPath: \"materials/Mat17.kiteasset\"\n";
            ok &= Check(WriteTextFile(root / "assets" / "Start.kitescene", sceneText), "Write Start.kitescene failed");

            AssetLintOptions opts{};
            opts.ValidateM37ShaderPrewarm = false;
            opts.ValidateTextures = false;
            opts.ValidateNaniteGeometry = false;
            opts.ValidateLightingAndColorAssets = false;
            const AssetLintReport report = AssetLinter::LintProject(projPath, opts);

            bool sawM016On17 = false;
            bool sawM016On16 = false;
            for (const auto& d : report.Diagnostics) {
                if (d.Code == "M016" && d.Severity == CookGraphDiagnosticSeverity::Warning) {
                    if (d.SourcePath.find("Mat17") != std::string::npos) sawM016On17 = true;
                    if (d.SourcePath.find("Mat16") != std::string::npos) sawM016On16 = true;
                }
            }
            ok &= Check(sawM016On17 && !sawM016On16, "AssetLinter must emit M016 Warning for Mat17 and not for Mat16");
            std::filesystem::remove_all(root, ec);
        }

        if (RHI::RHIShaderCompiler::Get().IsInitialized()) {
            RHI::RHIShaderCompiler::Get().Shutdown();
        }
        std::cout << (ok ? "[PASS] TestCpuBudgetAndLint\n" : "[FAIL] TestCpuBudgetAndLint\n");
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

    bool ReadbackRGBA8Image(RHI::RHIDevice& device, RHI::RHITexture& tex, std::vector<uint8_t>& outRGBA) {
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
        rbDesc.DebugName = "M53Budget16Readback";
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
        outRGBA.resize(static_cast<size_t>(w) * h * 4u);
        for (uint32_t y = 0u; y < h; ++y) {
            std::memcpy(outRGBA.data() + static_cast<size_t>(y) * w * 4u, src + static_cast<size_t>(y) * rowPitch, w * 4u);
        }
        rb.Unmap();
        return true;
    }

    double ComputeInteriorPSNR(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, uint32_t w) {
        double mse = 0.0;
        size_t count = 0u;
        for (uint32_t y = 16u; y < 48u; ++y) {
            for (uint32_t x = 16u; x < 48u; ++x) {
                const size_t idx = (static_cast<size_t>(y) * w + x) * 4u;
                for (size_t c = 0u; c < 3u; ++c) {
                    const double diff = static_cast<double>(a[idx + c]) - static_cast<double>(b[idx + c]);
                    mse += diff * diff;
                    ++count;
                }
            }
        }
        mse /= static_cast<double>(count);
        if (mse <= 1e-12) return 100.0;
        return 10.0 * std::log10((255.0 * 255.0) / mse);
    }

    std::shared_ptr<RHI::RHITexture> CreateSolidTex2D(RHI::RHIDevice& device, std::array<uint8_t, 4> rgba, const char* name) {
        RHI::RHITextureDesc desc{};
        desc.Width = 2u;
        desc.Height = 2u;
        desc.Format = RHI::RHITextureFormat::RGBA8_UNORM;
        desc.Usage = RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopyDest;
        desc.DebugName = name;
        auto tex = std::make_shared<RHI::RHITexture>();
        if (!tex->Init(desc)) return nullptr;
        std::array<uint8_t, 16> data{};
        for (size_t i = 0u; i < 4u; ++i) {
            std::memcpy(data.data() + i * 4u, rgba.data(), 4u);
        }
        nri::TextureSubresourceUploadDesc sub{ data.data(), 1u, 8u, 16u };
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

    bool TestGpuBackendBudget16(RHI::RHIType backend, const char* label) {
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
            std::filesystem::temp_directory_path() / ("KiteM53Budget16_" + std::string(label));
        std::error_code ec;
        std::filesystem::remove_all(tempAssetRoot, ec);
        std::filesystem::create_directories(tempAssetRoot / "Materials", ec);
        ScopedAssetDir assetScope(tempAssetRoot);

        {
            std::array<std::shared_ptr<RHI::RHITexture>, 16u> textures{};
            for (uint32_t i = 0u; i < 16u; ++i) {
                const std::array<uint8_t, 4> col = (i < 8u)
                    ? std::array<uint8_t, 4>{{ 200, 40, 20, 255 }}
                    : std::array<uint8_t, 4>{{ 40, 200, 180, 255 }};
                textures[i] = CreateSolidTex2D(device, col, "M53BudgetTex");
                ok &= Check(textures[i] != nullptr, std::string(label) + ": synthetic texture init failed");
            }

            auto quad = RHI::RHIMesh::CreateCube(4.0f);
            constexpr uint32_t kW = 64u, kH = 64u;
            RHI::RHITexture colorTex, depthTex;
            auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "M53B16Col");
            colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::CopySource | RHI::RHITextureUsage::ShaderResource;
            auto depDesc = RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "M53B16Dep");
            ok &= Check(colorTex.Init(colDesc) && depthTex.Init(depDesc), std::string(label) + ": RT init failed");

            PerspectiveCamera cam;
            cam.SetPosition({ 0.0f, 0.0f, 4.0f });
            cam.SetPerspective(50.0f, 1.0f, 0.1f, 50.0f);

            struct CaseSpec {
                std::string Name;
                uint32_t TexCount = 8u;
                std::array<uint8_t, 3> ExpectedRGB{};
                double VisMsPerFrame = 0.0;
            };
            std::vector<CaseSpec> cases = {
                { "Tex8",  8u,  {{ 150, 30, 15 }}, 0.0 }, // 0.75 * (200, 40, 20)
                { "Tex16", 16u, {{  90, 90, 75 }}, 0.0 }  // 0.75 * (120, 120, 100)
            };

            uint64_t frameIdx = 1ull;
            for (auto& c : cases) {
                const auto doc = MakeMultiTextureGraph(c.Name, c.TexCount, 0.75f);
                std::string yaml;
                MaterialGraphDiagnostic serDiag{};
                ok &= Check(MaterialGraph::Serialize(doc, yaml, &serDiag), std::string(label) + ": Serialize failed");
                const std::string relPath = "Materials/" + c.Name + ".kiteasset";
                ok &= Check(WriteTextFile(tempAssetRoot / relPath, yaml), std::string(label) + ": WriteTextFile failed");

                std::vector<uint8_t> forwardImg, visImg;
                for (bool useVisBuffer : { false, true }) {
                    RenderWorld world;
                    RenderMeshRecord meshRec{};
                    meshRec.NativeMesh = quad;
                    meshRec.NativeView = quad->CaptureView();
                    RenderMeshInstance inst{};
                    inst.EntityID = 530601u;
                    inst.StableUUID = 530601ull;
                    inst.WorldTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -1.0f));
                    inst.PrevWorldTransform = inst.WorldTransform;
                    RenderMaterialRecord matRec{};
                    matRec.MaterialPath = relPath;
                    matRec.UseMaterialGraph = true;
                    matRec.ContentRevision = 1ull;
                    for (uint32_t ti = 0u; ti < c.TexCount; ++ti) {
                        matRec.ProceduralTextureOverrides.push_back({ "Tex" + std::to_string(ti), textures[ti], 1ull });
                    }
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
                    req.ViewInstanceKey = 0x530600ull + (c.TexCount * 2ull) + (useVisBuffer ? 1ull : 0ull);

                    auto& targetImg = useVisBuffer ? visImg : forwardImg;
                    req.ProfilerFrameIndex = frameIdx++;
                    const auto res = svc.RenderView(world, req);
                    ok &= Check(res.Success,
                                std::string(label) + " " + c.Name + (useVisBuffer ? " [VisBuffer]" : " [Forward]") + ": RenderView failed");
                    ok &= Check(ReadbackRGBA8Image(device, colorTex, targetImg),
                                std::string(label) + " " + c.Name + ": Readback failed");

                    const size_t centerIdx = (static_cast<size_t>(kH / 2u) * kW + (kW / 2u)) * 4u;
                    const int dr = std::abs(static_cast<int>(targetImg[centerIdx + 0u]) - static_cast<int>(c.ExpectedRGB[0]));
                    const int dg = std::abs(static_cast<int>(targetImg[centerIdx + 1u]) - static_cast<int>(c.ExpectedRGB[1]));
                    const int db = std::abs(static_cast<int>(targetImg[centerIdx + 2u]) - static_cast<int>(c.ExpectedRGB[2]));
                    ok &= Check(dr <= 4 && dg <= 4 && db <= 4,
                                std::string(label) + " " + c.Name + (useVisBuffer ? " [VisBuffer]" : " [Forward]") +
                                " center pixel mismatch: got=(" + std::to_string(targetImg[centerIdx + 0u]) + "," +
                                std::to_string(targetImg[centerIdx + 1u]) + "," + std::to_string(targetImg[centerIdx + 2u]) +
                                ") expected=(" + std::to_string(c.ExpectedRGB[0]) + "," +
                                std::to_string(c.ExpectedRGB[1]) + "," + std::to_string(c.ExpectedRGB[2]) + ")");

                    if (useVisBuffer) {
                        const auto t0 = std::chrono::steady_clock::now();
                        for (int rep = 0; rep < 10; ++rep) {
                            req.CameraCut = false;
                            req.ProfilerFrameIndex = frameIdx++;
                            const auto rRep = svc.RenderView(world, req);
                            ok &= Check(rRep.Success, std::string(label) + " " + c.Name + ": VisBuffer bench frame failed");
                        }
                        ok &= Check(device.WaitIdle(), std::string(label) + ": WaitIdle bench failed");
                        const auto t1 = std::chrono::steady_clock::now();
                        c.VisMsPerFrame = std::chrono::duration<double, std::milli>(t1 - t0).count() / 10.0;
                    }
                }

                const double psnr = ComputeInteriorPSNR(forwardImg, visImg, kW);
                std::cout << "[PARITY] " << label << " " << c.Name << " Forward vs VisBuffer PSNR="
                          << std::fixed << std::setprecision(2) << psnr << " dB\n";
                ok &= Check(psnr >= 55.0,
                            std::string(label) + " " + c.Name + " Forward vs VisBuffer PSNR below 55 dB");
            }

            std::cout << "[BENCH] " << label << " VisBuffer: 8-tex="
                      << std::fixed << std::setprecision(3) << cases[0].VisMsPerFrame
                      << " ms/frame, 16-tex=" << cases[1].VisMsPerFrame << " ms/frame\n";

            ok &= Check(device.WaitIdle(), std::string(label) + ": WaitIdle failed");
            ok &= Check(RHI::GetRHIValidationErrorCount() == errBefore,
                        std::string(label) + ": NRI validation errors observed");
        }

        svc.Shutdown();
        CleanupSubsystems();
        std::filesystem::remove_all(tempAssetRoot, ec);
        std::cout << (ok ? "[PASS] TestGpuBackendBudget16(" : "[FAIL] TestGpuBackendBudget16(") << label << ")\n";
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
        ok &= Check(TestCpuBudgetAndLint(), "TestCpuBudgetAndLint");
    }
    if (runGpu) {
        ok &= Check(TestGpuBackendBudget16(RHI::RHIType::Direct3D12, "D3D12"), "TestGpuBackendBudget16(D3D12)");
        ok &= Check(TestGpuBackendBudget16(RHI::RHIType::Vulkan, "Vulkan"), "TestGpuBackendBudget16(Vulkan)");
    }

    if (!ok) {
        std::cerr << "[FAIL] KiteM53TextureBudget16Tests failed.\n";
        return 1;
    }
    std::cout << "[PASS] All KiteM53TextureBudget16Tests passed.\n";
    return 0;
}
