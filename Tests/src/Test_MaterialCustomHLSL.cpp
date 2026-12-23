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
#include <Kite/MaterialCustomHLSL.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectSerializer.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/RenderWorld.hpp>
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

    MaterialGraphDocument MakeCustomFlakeGraph(const std::string& name,
                                               std::string code,
                                               std::string includes = "engine://Shaders/MaterialCustom/CarPaintFlake.hlsli",
                                               uint64_t customNodeId = 42ull) {
        MaterialGraphDocument doc = MaterialGraph::Create(name);
        doc.Nodes.clear();
        doc.SurfaceType = "Opaque";

        MaterialGraphNode texObj{};
        texObj.ID = 10ull;
        texObj.Type = "TextureObjectParameter";
        texObj.Properties = {
            { "parameterName", std::string("AlbedoTex"), {} },
            { "textureType", std::string("Texture2D"), {} },
            { "texturePath", std::string("textures/albedo.png"), {} },
            { "colorSpace", std::string("Linear"), {} },
            { "sampler", std::string("LinearRepeat"), {} },
            { "fallback", std::string("White"), {} }
        };
        texObj.Outputs = { { "texture", MaterialValueType::Texture2D, std::nullopt, {} } };
        doc.Nodes.push_back(std::move(texObj));

        MaterialGraphNode custom{};
        custom.ID = customNodeId;
        custom.Type = "CustomHLSL";
        custom.Properties = {
            { "code", std::move(code), {} },
            { "includes", std::move(includes), {} },
            { "description", std::string("Car paint micro-flake shader"), {} }
        };
        auto uvPin = MakePin("uv", MaterialValueType::Float2);
        uvPin.Default = MaterialValue{ MaterialValueType::Float2, { 0.5f, 0.5f } };
        auto densityPin = MakePin("density", MaterialValueType::Float);
        densityPin.Default = MaterialValue{ MaterialValueType::Float, { 8.0f } };
        auto intensityPin = MakePin("intensity", MaterialValueType::Float);
        intensityPin.Default = MaterialValue{ MaterialValueType::Float, { 0.5f } };
        custom.Inputs = {
            { "albedoTex", MaterialValueType::Texture2D, std::nullopt, {} },
            std::move(uvPin),
            std::move(densityPin),
            std::move(intensityPin)
        };
        custom.Outputs = {
            { "color", MaterialValueType::Float3, std::nullopt, {} },
            { "sparkle", MaterialValueType::Float, std::nullopt, {} }
        };
        doc.Nodes.push_back(std::move(custom));
        Connect(doc, customNodeId, "albedoTex", 10ull, "texture");

        const uint64_t masterID = 100ull;
        MaterialGraphNode master = MakePBRMaster(masterID);
        SetDefault(master, "BaseColor", MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f } });
        SetDefault(master, "Metallic", MaterialValue{ MaterialValueType::Float, { 0.0f } });
        SetDefault(master, "Roughness", MaterialValue{ MaterialValueType::Float, { 1.0f } });
        doc.Nodes.push_back(std::move(master));
        Connect(doc, masterID, "Emission", customNodeId, "color");
        Connect(doc, masterID, "Roughness", customNodeId, "sparkle");
        return doc;
    }

    bool TestCpuCustomHLSLContracts() {
        bool ok = true;

        // 1. Forbidden tokens and unallowlisted includes fail with node ID and exact 1-based line number
        struct BadTokenCase {
            const char* Label;
            std::string BadLine3;
            std::string Includes;
            const char* ExpectedCode;
        };
        const std::vector<BadTokenCase> badCases = {
            { "register",            "float x : register(t0);", "", "MG_CUSTOM_HLSL_FORBIDDEN" },
            { "cbuffer",             "cbuffer BadCB { float a; };", "", "MG_CUSTOM_HLSL_FORBIDDEN" },
            { "tbuffer",             "tbuffer BadTB { float a; };", "", "MG_CUSTOM_HLSL_FORBIDDEN" },
            { "Texture2D",           "Texture2D badTex;", "", "MG_CUSTOM_HLSL_FORBIDDEN" },
            { "SamplerState",        "SamplerState badSmp;", "", "MG_CUSTOM_HLSL_FORBIDDEN" },
            { "StructuredBuffer",    "StructuredBuffer<float4> badBuf;", "", "MG_CUSTOM_HLSL_FORBIDDEN" },
            { "RWTexture2D",         "RWTexture2D<float4> badRW;", "", "MG_CUSTOM_HLSL_FORBIDDEN" },
            { "RWStructuredBuffer",  "RWStructuredBuffer<float> badRWS;", "", "MG_CUSTOM_HLSL_FORBIDDEN" },
            { "groupshared",         "groupshared float gs[8];", "", "MG_CUSTOM_HLSL_FORBIDDEN" },
            { "numthreads",          "[numthreads(8,8,1)]", "", "MG_CUSTOM_HLSL_FORBIDDEN" },
            { "#pragma",             "#pragma warning(disable: 1234)", "", "MG_CUSTOM_HLSL_FORBIDDEN" },
            { "unallowlisted_inc",   "#include \"MaterialSurface.hlsl\"", "", "MG_CUSTOM_HLSL_FORBIDDEN" },
            { "traversal_inc",       "return float3(1, 0, 0);", "engine://Shaders/MaterialCustom/../MaterialSurface.hlsli", "MG_CUSTOM_HLSL_INCLUDE" }
        };

        for (const auto& bc : badCases) {
            MaterialGraphNode node{};
            node.ID = 77ull;
            node.Type = "CustomHLSL";
            const std::string code = "float3 c = float3(0,0,0);\nsparkle = 0.25;\n" + bc.BadLine3 + "\nreturn c;\n";
            node.Properties = {
                { "code", code, {} },
                { "includes", bc.Includes, {} }
            };
            node.Inputs = { MakePin("uv", MaterialValueType::Float2) };
            node.Outputs = {
                { "color", MaterialValueType::Float3, std::nullopt, {} },
                { "sparkle", MaterialValueType::Float, std::nullopt, {} }
            };
            MaterialGraphDiagnostic err{};
            const bool valid = ValidateCustomHLSLNode(node, nullptr, &err);
            const uint32_t expectedLine = (std::string(bc.ExpectedCode) == "MG_CUSTOM_HLSL_INCLUDE") ? 0u : 3u;
            ok &= Check(!valid && err.Code == bc.ExpectedCode && err.NodeID == 77ull &&
                        (expectedLine == 0u || err.Source.Line == expectedLine),
                        std::string("Bad CustomHLSL case '") + bc.Label + "' expected code=" + bc.ExpectedCode +
                        " node=77 line=" + std::to_string(expectedLine) +
                        " got valid=" + std::to_string(valid) + " code=" + err.Code +
                        " node=" + std::to_string(err.NodeID) + " line=" + std::to_string(err.Source.Line) +
                        " msg=" + err.Message);
        }

        // Comments containing forbidden words must NOT trip false positives
        {
            const std::string commentSafeCode =
                "// register cbuffer RWTexture2D #pragma\n"
                "/* Texture2D SamplerState */\n"
                "float3 base = KITE_SAMPLE(albedoTex, uv).rgb;\n"
                "float3 flake = KiteEvalCarPaintFlake(uv, density, intensity, sparkle);\n"
                "return base + flake;\n";
            const auto doc = MakeCustomFlakeGraph("CustomCommentSafe", commentSafeCode);
            MaterialGraphDiagnostic diag{};
            MaterialHLSLSource fwd{}, bl{}, cmp{};
            ok &= Check(MaterialGraphHLSL::Lower(doc, fwd, &diag), "Comment-safe Lower failed: " + diag.Message);
            ok &= Check(MaterialGraphHLSL::LowerBindless(doc, bl, nullptr, &diag), "Comment-safe LowerBindless failed: " + diag.Message);
            ok &= Check(MaterialGraphHLSL::LowerBindlessCompute(doc, cmp, nullptr, &diag), "Comment-safe LowerBindlessCompute failed: " + diag.Message);
            ok &= Check(fwd.Declarations.find("MaterialCustom/CarPaintFlake.hlsli") != std::string::npos,
                        "Allowlisted include must be hoisted into declarations");

            CompiledMaterialGraphProgram dxilProg{}, spirvProg{};
            ok &= Check(MaterialGraphProgram::Compile(doc, RHI::RHIShaderFormat::DXIL, dxilProg, &diag,
                            MaterialNodeRegistry::Builtins(), MaterialHLSLRegistry::Builtins(),
                            MaterialGraphCompilerBackend::DXC, RHI::RHIType::Direct3D12) &&
                        dxilProg.Fragment.IsValid() && dxilProg.BindlessFragment.IsValid() && dxilProg.VisMaterialEvalCS.IsValid(),
                        "CustomHLSL CarPaintFlake DXIL compile failed: " + diag.Message);
            ok &= Check(MaterialGraphProgram::Compile(doc, RHI::RHIShaderFormat::SPIRV, spirvProg, &diag,
                            MaterialNodeRegistry::Builtins(), MaterialHLSLRegistry::Builtins(),
                            MaterialGraphCompilerBackend::DXC, RHI::RHIType::Vulkan) &&
                        spirvProg.Fragment.IsValid() && spirvProg.BindlessFragment.IsValid() && spirvProg.VisMaterialEvalCS.IsValid(),
                        "CustomHLSL CarPaintFlake SPIR-V compile failed: " + diag.Message);
        }

        // 2. #line mapping reports DXC compile error on exact CustomHLSL NodeID and line 3
        {
            const std::string brokenCode =
                "float3 c = KITE_SAMPLE(albedoTex, uv).rgb;\n"
                "sparkle = 0.5;\n"
                "return c + undeclaredCustomSymbolXYZ;\n";
            const auto brokenDoc = MakeCustomFlakeGraph("CustomSyntaxErr", brokenCode, "engine://Shaders/MaterialCustom/CarPaintFlake.hlsli", 88ull);
            CompiledMaterialGraphProgram errProg{};
            MaterialGraphDiagnostic errDiag{};
            const bool compiled = MaterialGraphProgram::Compile(
                brokenDoc, RHI::RHIShaderFormat::DXIL, errProg, &errDiag,
                MaterialNodeRegistry::Builtins(), MaterialHLSLRegistry::Builtins(),
                MaterialGraphCompilerBackend::DXC, RHI::RHIType::Direct3D12);
            ok &= Check(!compiled && errDiag.NodeID == 88ull && errDiag.Source.Line == 3u,
                        "DXC syntax error must map to NodeID=88 and Source.Line=3; got node=" +
                        std::to_string(errDiag.NodeID) + " line=" + std::to_string(errDiag.Source.Line) +
                        " msg=" + errDiag.Message);
        }

        // 3. Raw .Sample( forces Forward (VisBuffer compute ineligible with MG_CUSTOM_HLSL_RAW_SAMPLE)
        {
            const std::string rawSampleCode =
                "float3 base = albedoTex.Sample(albedoTex_Sampler, uv).rgb;\n"
                "sparkle = 0.4;\n"
                "return base;\n";
            const auto rawDoc = MakeCustomFlakeGraph("CustomRawSample", rawSampleCode, "");
            MaterialGraphBindlessEligibility blElig{}, cmpElig{};
            MaterialGraphDiagnostic diag{};
            ok &= Check(MaterialGraphHLSL::EvaluateBindlessEligibility(rawDoc, blElig, &diag) && blElig.Eligible,
                        "Raw .Sample CustomHLSL must remain Forward bindless eligible");
            ok &= Check(!MaterialGraphHLSL::EvaluateBindlessComputeEligibility(rawDoc, cmpElig, &diag) &&
                        !cmpElig.Eligible &&
                        cmpElig.Reason.find("MG_CUSTOM_HLSL_RAW_SAMPLE") != std::string::npos,
                        "Raw .Sample CustomHLSL must fail VisBuffer compute eligibility with MG_CUSTOM_HLSL_RAW_SAMPLE; got: " + cmpElig.Reason);

            CompiledMaterialGraphProgram rawProg{};
            ok &= Check(MaterialGraphProgram::Compile(rawDoc, RHI::RHIShaderFormat::DXIL, rawProg, &diag,
                            MaterialNodeRegistry::Builtins(), MaterialHLSLRegistry::Builtins(),
                            MaterialGraphCompilerBackend::DXC, RHI::RHIType::Direct3D12) &&
                        rawProg.Fragment.IsValid() && rawProg.BindlessFragment.IsValid() && !rawProg.VisMaterialEvalCS.IsValid(),
                        "Raw .Sample CustomHLSL must compile Forward routes without VisMaterialEvalCS: " + diag.Message);
        }

        // 4. Selective CompilerKey invalidation when CustomHLSL code changes
        {
            const std::string codeA =
                "sparkle = 0.2;\n"
                "return KITE_SAMPLE(albedoTex, uv).rgb;\n";
            const std::string codeB =
                "sparkle = 0.2;\n"
                "return KITE_SAMPLE(albedoTex, uv).rgb * 0.5;\n";
            const auto docA = MakeCustomFlakeGraph("CustomKeyA", codeA, "");
            const auto docB = MakeCustomFlakeGraph("CustomKeyB", codeB, "");

            MaterialGraphDocument otherDoc = MaterialGraph::Create("UnrelatedMat");
            MaterialHLSLSource srcA{}, srcB{}, otherBefore{}, otherAfter{};
            MaterialGraphDiagnostic diag{};
            ok &= Check(MaterialGraphHLSL::LowerBindless(docA, srcA, nullptr, &diag) &&
                        MaterialGraphHLSL::LowerBindless(docB, srcB, nullptr, &diag) &&
                        MaterialGraphHLSL::LowerBindless(otherDoc, otherBefore, nullptr, &diag) &&
                        MaterialGraphHLSL::LowerBindless(otherDoc, otherAfter, nullptr, &diag),
                        "Lowering for CompilerKey test failed");
            ok &= Check(srcA.CompilerKey != srcB.CompilerKey,
                        "Editing CustomHLSL code must change CompilerKey");
            ok &= Check(otherBefore.CompilerKey == otherAfter.CompilerKey,
                        "Unrelated MaterialGraph CompilerKey must remain unchanged");
        }

        // 5. Cooker AssetLinter M014 emits Error on rejected CustomHLSL construct, clean on valid CarPaintFlake
        {
            std::error_code ec;
            const std::filesystem::path root = std::filesystem::temp_directory_path(ec) / "KiteM53CustomHLSLLint";
            std::filesystem::remove_all(root, ec);
            std::filesystem::create_directories(root / "assets" / "materials", ec);

            auto proj = std::make_shared<Project>();
            auto& cfg = proj->GetConfig();
            cfg.SchemaVersion = ProjectConfig::CurrentSchemaVersion;
            cfg.Name = "M53CustomHLSLLint";
            cfg.AssetDirectory = "assets";
            cfg.StartScene = "Start.kitescene";
            cfg.DefaultCookProfile = "Shipping";
            cfg.CookProfiles = ProjectConfig::MakeDefaultCookProfiles();
            const std::filesystem::path projPath = root / "M53CustomHLSLLint.kiteproj";
            ProjectSerializer ser(proj);
            ok &= Check(ser.Serialize(projPath), "Failed to serialize M014 project");

            std::string serGood, serBad;
            const auto docGood = MakeCustomFlakeGraph("GoodCustom",
                "sparkle = 0.3;\nreturn KiteEvalCarPaintFlake(uv, 8.0, 1.0, sparkle);");
            MaterialGraphDiagnostic sDiag{};
            ok &= Check(MaterialGraph::Serialize(docGood, serGood, &sDiag), "Serialize GoodCustom failed");
            serBad = serGood;
            const std::string needle = "sparkle = 0.3;\\nreturn KiteEvalCarPaintFlake(uv, 8.0, 1.0, sparkle);";
            const size_t codeStart = serBad.find(needle);
            ok &= Check(codeStart != std::string::npos, "Failed to locate serialized code property");
            if (codeStart != std::string::npos) {
                serBad.replace(codeStart, needle.size(), "cbuffer BadCB { float4 x; };\\nreturn x.rgb;");
            }

            ok &= Check(WriteTextFile(root / "assets" / "materials" / "GoodCustom.kiteasset", serGood), "Write GoodCustom failed");
            ok &= Check(WriteTextFile(root / "assets" / "materials" / "BadCustom.kiteasset", serBad), "Write BadCustom failed");

            const std::string sceneText =
                "Scene: M53CustomHLSLMain\n"
                "Entities:\n"
                "  - Entity: 930701\n"
                "    TagComponent:\n"
                "      Tag: \"MeshGood\"\n"
                "    TransformComponent:\n"
                "      Translation: [0.0, 0.0, 0.0]\n"
                "      Rotation: [1.0, 0.0, 0.0, 0.0]\n"
                "      Scale: [1.0, 1.0, 1.0]\n"
                "    MeshInstance3D:\n"
                "      AssetPath: \"builtin://cube\"\n"
                "    MaterialComponent:\n"
                "      AssetPath: \"materials/GoodCustom.kiteasset\"\n"
                "  - Entity: 930702\n"
                "    TagComponent:\n"
                "      Tag: \"MeshBad\"\n"
                "    TransformComponent:\n"
                "      Translation: [2.0, 0.0, 0.0]\n"
                "      Rotation: [1.0, 0.0, 0.0, 0.0]\n"
                "      Scale: [1.0, 1.0, 1.0]\n"
                "    MeshInstance3D:\n"
                "      AssetPath: \"builtin://cube\"\n"
                "    MaterialComponent:\n"
                "      AssetPath: \"materials/BadCustom.kiteasset\"\n";
            ok &= Check(WriteTextFile(root / "assets" / "Start.kitescene", sceneText), "Write Start.kitescene failed");

            AssetLintOptions opts{};
            opts.ValidateM37ShaderPrewarm = false;
            opts.ValidateTextures = false;
            opts.ValidateNaniteGeometry = false;
            opts.ValidateLightingAndColorAssets = false;
            const AssetLintReport report = AssetLinter::LintProject(projPath, opts);

            bool sawM014OnBad = false;
            bool sawM014OnGood = false;
            for (const auto& d : report.Diagnostics) {
                if (d.Code == "M014" && d.Severity == CookGraphDiagnosticSeverity::Error) {
                    if (d.SourcePath.find("BadCustom") != std::string::npos) sawM014OnBad = true;
                    if (d.SourcePath.find("GoodCustom") != std::string::npos) sawM014OnGood = true;
                }
            }
            ok &= Check(sawM014OnBad && !sawM014OnGood,
                        "AssetLinter must emit M014 Error on BadCustom and no M014 on GoodCustom");
            std::filesystem::remove_all(root, ec);
        }

        if (RHI::RHIShaderCompiler::Get().IsInitialized()) {
            RHI::RHIShaderCompiler::Get().Shutdown();
        }
        std::cout << (ok ? "[PASS] TestCpuCustomHLSLContracts\n" : "[FAIL] TestCpuCustomHLSLContracts\n");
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
        rbDesc.DebugName = "M53CustomHLSLReadback";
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

    bool TestGpuBackendCustomHLSL(RHI::RHIType backend, const char* label) {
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
            std::filesystem::temp_directory_path() / ("KiteCustomHLSL_" + std::string(label));
        std::error_code ec;
        std::filesystem::remove_all(tempAssetRoot, ec);
        std::filesystem::create_directories(tempAssetRoot / "Materials", ec);
        ScopedAssetDir assetScope(tempAssetRoot);

        {
            auto albedoTex = CreateSolidTex2D(device, {{ 100, 50, 140, 255 }}, "CustomFlakeAlbedo");
            ok &= Check(albedoTex != nullptr, std::string(label) + ": CreateSolidTex2D failed");

            auto quad = RHI::RHIMesh::CreateCube(4.0f);
            constexpr uint32_t kW = 64u, kH = 64u;
            RHI::RHITexture colorTex, depthTex;
            auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "CustomCol");
            colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::CopySource | RHI::RHITextureUsage::ShaderResource;
            auto depDesc = RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "CustomDep");
            ok &= Check(colorTex.Init(colDesc) && depthTex.Init(depDesc), std::string(label) + ": RT init failed");

            PerspectiveCamera cam;
            cam.SetPosition({ 0.0f, 0.0f, 4.0f });
            cam.SetPerspective(50.0f, 1.0f, 0.1f, 50.0f);

            // 1. CarPaintFlake CustomHLSL with KITE_SAMPLE across Forward and VisBuffer Compute
            const std::string flakeCode =
                "float3 base = KITE_SAMPLE(albedoTex, uv).rgb;\n"
                "float3 flake = KiteEvalCarPaintFlake(float2(0.0, 0.0), density, intensity, sparkle);\n"
                "return base + flake;\n";
            const auto flakeDoc = MakeCustomFlakeGraph("CarPaintFlake", flakeCode);
            std::string flakeYaml;
            MaterialGraphDiagnostic serDiag{};
            ok &= Check(MaterialGraph::Serialize(flakeDoc, flakeYaml, &serDiag), std::string(label) + ": Serialize CarPaintFlake failed");
            const std::string flakeRel = "Materials/CarPaintFlake.kiteasset";
            ok &= Check(WriteTextFile(tempAssetRoot / flakeRel, flakeYaml), std::string(label) + ": WriteTextFile failed");

            std::vector<uint8_t> forwardImg, visImg;
            uint64_t frameIdx = 1ull;
            for (bool useVisBuffer : { false, true }) {
                RenderWorld world;
                RenderMeshRecord meshRec{};
                meshRec.NativeMesh = quad;
                meshRec.NativeView = quad->CaptureView();
                RenderMeshInstance inst{};
                inst.EntityID = 530701u;
                inst.StableUUID = 530701ull;
                inst.WorldTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -1.0f));
                inst.PrevWorldTransform = inst.WorldTransform;
                RenderMaterialRecord matRec{};
                matRec.MaterialPath = flakeRel;
                matRec.UseMaterialGraph = true;
                matRec.ContentRevision = 1ull;
                matRec.ProceduralTextureOverrides = { { "AlbedoTex", albedoTex, 1ull } };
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
                req.ViewInstanceKey = 0x530700ull + (useVisBuffer ? 1ull : 0ull);
                req.ProfilerFrameIndex = frameIdx++;

                const auto res = svc.RenderView(world, req);
                ok &= Check(res.Success, std::string(label) + (useVisBuffer ? " [VisBuffer]" : " [Forward]") + ": RenderView failed");
                auto& dstImg = useVisBuffer ? visImg : forwardImg;
                ok &= Check(ReadbackRGBA8Image(device, colorTex, dstImg), std::string(label) + ": Readback failed");

                const size_t cIdx = (static_cast<size_t>(kH / 2u) * kW + (kW / 2u)) * 4u;
                // Expected albedo (100, 50, 140) + zero/cell flake >= (98, 48, 138)
                ok &= Check(dstImg[cIdx + 0u] >= 96 && dstImg[cIdx + 1u] >= 46 && dstImg[cIdx + 2u] >= 136,
                            std::string(label) + " CarPaintFlake center pixel unexpected: (" +
                            std::to_string(dstImg[cIdx + 0u]) + "," + std::to_string(dstImg[cIdx + 1u]) + "," + std::to_string(dstImg[cIdx + 2u]) + ")");
            }

            const double psnr = ComputeInteriorPSNR(forwardImg, visImg, kW);
            std::cout << "[PARITY] " << label << " CarPaintFlake Forward vs VisBuffer PSNR="
                      << std::fixed << std::setprecision(2) << psnr << " dB\n";
            ok &= Check(psnr >= 55.0, std::string(label) + " CarPaintFlake Forward vs VisBuffer PSNR below 55 dB");

            // 2. Raw .Sample() CustomHLSL requested under VisibilityIndexed must fall back cleanly to Forward
            const std::string rawCode =
                "sparkle = 0.25;\n"
                "return albedoTex.Sample(albedoTex_Sampler, uv).rgb;\n";
            const auto rawDoc = MakeCustomFlakeGraph("RawSampleFallback", rawCode, "", 43ull);
            std::string rawYaml;
            ok &= Check(MaterialGraph::Serialize(rawDoc, rawYaml, &serDiag), std::string(label) + ": Serialize RawSample failed");
            const std::string rawRel = "Materials/RawSampleFallback.kiteasset";
            ok &= Check(WriteTextFile(tempAssetRoot / rawRel, rawYaml), std::string(label) + ": WriteTextFile raw failed");

            RenderWorld rawWorld;
            RenderMeshRecord meshRec{};
            meshRec.NativeMesh = quad;
            meshRec.NativeView = quad->CaptureView();
            RenderMeshInstance inst{};
            inst.EntityID = 530702u;
            inst.StableUUID = 530702ull;
            inst.WorldTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -1.0f));
            inst.PrevWorldTransform = inst.WorldTransform;
            RenderMaterialRecord matRec{};
            matRec.MaterialPath = rawRel;
            matRec.UseMaterialGraph = true;
            matRec.ContentRevision = 1ull;
            matRec.ProceduralTextureOverrides = { { "AlbedoTex", albedoTex, 1ull } };
            rawWorld.EmplaceMeshInstance(inst, meshRec, matRec);

            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = TestSupport::MakeMinimalRenderSettings();
            req.Settings.EnableShadows = false;
            req.Settings.EnableSkybox = false;
            req.Settings.EnableToneMapping = true;
            req.Settings.ToneMappingMode = 3;
            req.Settings.Gamma = 1.0f;
            req.Settings.UseExactSRGBOETF = false;
            req.Settings.Exposure = 1.0f;
            req.Settings.GeometryRouteMode = GeometryVisibilityMode::VisibilityIndexed;
            req.Settings.EnableBindlessMaterials = true;
            req.ColorTarget = &colorTex;
            req.DepthTarget = &depthTex;
            req.CameraCut = true;
            req.ViewInstanceKey = 0x530709ull;
            req.ProfilerFrameIndex = frameIdx++;

            const auto rawRes = svc.RenderView(rawWorld, req);
            ok &= Check(rawRes.Success, std::string(label) + " Raw .Sample fallback RenderView failed");
            std::vector<uint8_t> rawImg;
            ok &= Check(ReadbackRGBA8Image(device, colorTex, rawImg), std::string(label) + " Raw .Sample readback failed");
            const size_t cIdx = (static_cast<size_t>(kH / 2u) * kW + (kW / 2u)) * 4u;
            const int dr = std::abs(static_cast<int>(rawImg[cIdx + 0u]) - 100);
            const int dg = std::abs(static_cast<int>(rawImg[cIdx + 1u]) - 50);
            const int db = std::abs(static_cast<int>(rawImg[cIdx + 2u]) - 140);
            ok &= Check(dr <= 4 && dg <= 4 && db <= 4,
                        std::string(label) + " Raw .Sample fallback center mismatch: (" +
                        std::to_string(rawImg[cIdx + 0u]) + "," + std::to_string(rawImg[cIdx + 1u]) + "," + std::to_string(rawImg[cIdx + 2u]) + ")");

            ok &= Check(device.WaitIdle(), std::string(label) + ": WaitIdle failed");
            ok &= Check(RHI::GetRHIValidationErrorCount() == errBefore,
                        std::string(label) + ": NRI validation errors observed");
        }

        svc.Shutdown();
        CleanupSubsystems();
        std::filesystem::remove_all(tempAssetRoot, ec);
        std::cout << (ok ? "[PASS] TestGpuBackendCustomHLSL(" : "[FAIL] TestGpuBackendCustomHLSL(") << label << ")\n";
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
        ok &= Check(TestCpuCustomHLSLContracts(), "TestCpuCustomHLSLContracts");
    }
    if (runGpu) {
        ok &= Check(TestGpuBackendCustomHLSL(RHI::RHIType::Direct3D12, "D3D12"), "TestGpuBackendCustomHLSL(D3D12)");
        ok &= Check(TestGpuBackendCustomHLSL(RHI::RHIType::Vulkan, "Vulkan"), "TestGpuBackendCustomHLSL(Vulkan)");
    }

    if (!ok) {
        std::cerr << "[FAIL] KiteM53CustomHLSLTests failed.\n";
        return 1;
    }
    std::cout << "[PASS] All KiteM53CustomHLSLTests passed.\n";
    return 0;
}
