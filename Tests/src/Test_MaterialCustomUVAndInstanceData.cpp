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
#include <Kite/FileSystem.hpp>
#include <Kite/GPUInstanceData.hpp>
#include <Kite/GPUInstanceStream.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/MaterialInstanceAndCustomUV.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneSerializer.hpp>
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
#include <optional>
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

    MaterialGraphNode MakeSimpleNode(uint64_t id, std::string type,
                                     std::vector<MaterialGraphPin> inputs,
                                     std::vector<MaterialGraphPin> outputs) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = std::move(type);
        n.Inputs = std::move(inputs);
        n.Outputs = std::move(outputs);
        return n;
    }

    MaterialGraphNode MakePBRMaster(uint64_t id, bool withCustomUV0, bool withCustomUV2) {
        MaterialGraphNode out{};
        out.ID = id;
        out.Type = "PBRMasterOutput";
        const auto* def = MaterialNodeRegistry::Builtins().Find("PBRMasterOutput");
        if (def && !def->Signatures.empty()) {
            for (const auto& pin : def->Signatures.front().Inputs) {
                out.Inputs.push_back({ pin.Name, pin.Type.value_or(MaterialValueType::Float), pin.Default, {} });
            }
        }
        if (withCustomUV0) out.Inputs.push_back(MakePin("CustomizedUV0", MaterialValueType::Float2));
        if (withCustomUV2) out.Inputs.push_back(MakePin("CustomizedUV2", MaterialValueType::Float2));
        for (auto& pin : out.Inputs) {
            if (pin.Name == "BaseColor") pin.Default = MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f } };
            else if (pin.Name == "Roughness") pin.Default = MaterialValue{ MaterialValueType::Float, { 1.0f } };
        }
        return out;
    }

    void Connect(MaterialGraphDocument& doc, uint64_t toNode, const std::string& toPin,
                 uint64_t fromNode, const std::string& fromPin) {
        doc.Connections.push_back({ { fromNode, fromPin }, { toNode, toPin }, {} });
    }

    MaterialGraphNode MakeCombineNode(uint64_t id) {
        return MakeSimpleNode(id, "Combine",
            { MakePin("r", MaterialValueType::Float), MakePin("g", MaterialValueType::Float),
              MakePin("b", MaterialValueType::Float), MakePin("a", MaterialValueType::Float) },
            { { "rgba", MaterialValueType::Float4, std::nullopt, {} },
              { "rgb",  MaterialValueType::Float3, std::nullopt, {} },
              { "rg",   MaterialValueType::Float2, std::nullopt, {} } });
    }

    MaterialGraphNode MakeSplit2Node(uint64_t id) {
        return MakeSimpleNode(id, "Split",
            { MakePin("in", MaterialValueType::Float2) },
            { { "r", MaterialValueType::Float, std::nullopt, {} },
              { "g", MaterialValueType::Float, std::nullopt, {} } });
    }

    MaterialGraphNode MakeConstantNode(uint64_t id, MaterialValueType type, std::vector<float> vals) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "Constant";
        n.Properties = { { "value", MaterialValue{ type, std::move(vals) } } };
        n.Outputs = { { "value", type, std::nullopt, {} } };
        return n;
    }

    MaterialGraphNode MakeCustomDataNode(uint64_t id, float index) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "PerInstanceCustomData";
        n.Properties = { { "index", MaterialValue{ MaterialValueType::Float, { index } } } };
        n.Outputs = { { "Value", MaterialValueType::Float, std::nullopt, {} } };
        return n;
    }

    MaterialGraphNode MakeTexCoordNode(uint64_t id, float channel) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "TexCoord";
        n.Properties = { { "channel", MaterialValue{ MaterialValueType::Float, { channel } } } };
        n.Outputs = { { "UV", MaterialValueType::Float2, std::nullopt, {} } };
        return n;
    }

    MaterialGraphDocument MakeBaseDoc(uint64_t id, const std::string& name) {
        MaterialGraphDocument doc{};
        doc.Identity = id;
        doc.SchemaVersion = 2u;
        doc.Name = name;
        doc.SurfaceType = "Opaque";
        doc.CullMode = "None";
        return doc;
    }

    // CustomizedUV0 = InputUV * (0.4, 0.4) + (CustomData(0), CustomData(1))
    // CustomizedUV2 = InputUV * (0.5, 0.3) + (CustomData(4), 0.1)
    // Emission = (TexCoord(0).x, TexCoord(0).y, TexCoord(2).x)
    MaterialGraphDocument BuildCustomUVParityGraph(const std::string& name) {
        MaterialGraphDocument doc = MakeBaseDoc(0x530901ull, name);

        doc.Nodes.push_back(MakeSimpleNode(2ull, "InputUV", {}, { { "uv", MaterialValueType::Float2, std::nullopt, {} } }));
        doc.Nodes.push_back(MakeConstantNode(3ull, MaterialValueType::Float2, { 0.4f, 0.4f }));
        doc.Nodes.push_back(MakeSimpleNode(4ull, "Multiply",
            { MakePin("a", MaterialValueType::Float2), MakePin("b", MaterialValueType::Float2) },
            { { "result", MaterialValueType::Float2, std::nullopt, {} } }));
        doc.Nodes.push_back(MakeCustomDataNode(5ull, 0.0f));
        doc.Nodes.push_back(MakeCustomDataNode(6ull, 1.0f));
        doc.Nodes.push_back(MakeCustomDataNode(7ull, 4.0f));
        doc.Nodes.push_back(MakeCombineNode(8ull));
        doc.Nodes.push_back(MakeSimpleNode(9ull, "Add",
            { MakePin("a", MaterialValueType::Float2), MakePin("b", MaterialValueType::Float2) },
            { { "result", MaterialValueType::Float2, std::nullopt, {} } }));

        doc.Nodes.push_back(MakeConstantNode(10ull, MaterialValueType::Float2, { 0.5f, 0.3f }));
        doc.Nodes.push_back(MakeSimpleNode(11ull, "Multiply",
            { MakePin("a", MaterialValueType::Float2), MakePin("b", MaterialValueType::Float2) },
            { { "result", MaterialValueType::Float2, std::nullopt, {} } }));
        doc.Nodes.push_back(MakeConstantNode(12ull, MaterialValueType::Float, { 0.1f }));
        doc.Nodes.push_back(MakeCombineNode(13ull));
        doc.Nodes.push_back(MakeSimpleNode(14ull, "Add",
            { MakePin("a", MaterialValueType::Float2), MakePin("b", MaterialValueType::Float2) },
            { { "result", MaterialValueType::Float2, std::nullopt, {} } }));

        doc.Nodes.push_back(MakeTexCoordNode(20ull, 0.0f));
        doc.Nodes.push_back(MakeTexCoordNode(21ull, 2.0f));
        doc.Nodes.push_back(MakeSplit2Node(22ull));
        doc.Nodes.push_back(MakeSplit2Node(23ull));
        doc.Nodes.push_back(MakeCombineNode(24ull));

        doc.Nodes.push_back(MakePBRMaster(1ull, true, true));

        Connect(doc, 4ull, "a", 2ull, "uv");
        Connect(doc, 4ull, "b", 3ull, "value");
        Connect(doc, 8ull, "r", 5ull, "Value");
        Connect(doc, 8ull, "g", 6ull, "Value");
        Connect(doc, 9ull, "a", 4ull, "result");
        Connect(doc, 9ull, "b", 8ull, "rg");
        Connect(doc, 1ull, "CustomizedUV0", 9ull, "result");

        Connect(doc, 11ull, "a", 2ull, "uv");
        Connect(doc, 11ull, "b", 10ull, "value");
        Connect(doc, 13ull, "r", 7ull, "Value");
        Connect(doc, 13ull, "g", 12ull, "value");
        Connect(doc, 14ull, "a", 11ull, "result");
        Connect(doc, 14ull, "b", 13ull, "rg");
        Connect(doc, 1ull, "CustomizedUV2", 14ull, "result");

        Connect(doc, 22ull, "in", 20ull, "UV");
        Connect(doc, 23ull, "in", 21ull, "UV");
        Connect(doc, 24ull, "r", 22ull, "r");
        Connect(doc, 24ull, "g", 22ull, "g");
        Connect(doc, 24ull, "b", 23ull, "r");
        Connect(doc, 1ull, "Emission", 24ull, "rgb");
        return doc;
    }

    MaterialGraphDocument BuildCustomDataColorGraph(const std::string& name) {
        MaterialGraphDocument doc = MakeBaseDoc(0x530902ull, name);

        doc.Nodes.push_back(MakeCustomDataNode(2ull, 0.0f));
        doc.Nodes.push_back(MakeCustomDataNode(3ull, 1.0f));
        doc.Nodes.push_back(MakeCustomDataNode(4ull, 4.0f));
        doc.Nodes.push_back(MakeCombineNode(5ull));
        doc.Nodes.push_back(MakePBRMaster(1ull, false, false));
        Connect(doc, 5ull, "r", 2ull, "Value");
        Connect(doc, 5ull, "g", 3ull, "Value");
        Connect(doc, 5ull, "b", 4ull, "Value");
        Connect(doc, 1ull, "Emission", 5ull, "rgb");
        return doc;
    }

    bool TestCpuCustomUVAndInstanceData() {
        bool ok = true;

        // 1. Struct layout invariants
        static_assert(sizeof(GPUInstanceData) == 256u, "GPUInstanceData must stay 256 bytes");
        static_assert(sizeof(GPUInstanceCustomData) == 32u, "GPUInstanceCustomData must be 32 bytes");
        static_assert(kMaxPerInstanceCustomDataFloats == 8u, "kMaxPerInstanceCustomDataFloats must be 8");
        ok &= Check(sizeof(GPUInstanceData) == 256u && sizeof(GPUInstanceCustomData) == 32u,
                    "GPUInstanceData/GPUInstanceCustomData layout invariant failed");

        // 2. MaterialCustomDataComponent reflection, SceneSerializer round-trip, and Scene::Copy
        {
            const std::filesystem::path sceneFile =
                std::filesystem::temp_directory_path() / "KiteCustomDataSceneRoundTrip.kitescene";
            std::error_code ec;
            std::filesystem::remove(sceneFile, ec);

            auto srcScene = std::make_shared<Scene>();
            Entity ent = srcScene->CreateEntity("InstCustom");
            auto& cd = ent.AddComponent<MaterialCustomDataComponent>();
            for (uint32_t i = 0u; i < 8u; ++i) {
                cd.Set(i, 0.1f * static_cast<float>(i + 1u));
            }
            ok &= Check(std::abs(cd.Get(0u) - 0.1f) < 1e-6f && std::abs(cd.Get(7u) - 0.8f) < 1e-6f,
                        "MaterialCustomDataComponent Get/Set failed");

            auto copiedScene = Scene::Copy(srcScene);
            ok &= Check(copiedScene != nullptr, "Scene::Copy failed");
            if (copiedScene) {
                auto view = copiedScene->GetRegistry().view<MaterialCustomDataComponent>();
                size_t count = 0u;
                for (auto e : view) {
                    const auto& c = view.get<MaterialCustomDataComponent>(e);
                    ok &= Check(c == cd, "Scene::Copy must preserve MaterialCustomDataComponent");
                    ++count;
                }
                ok &= Check(count == 1u, "Copied scene must have exactly 1 MaterialCustomDataComponent");
            }

            SceneSerializer serOut(srcScene.get());
            const bool saved = serOut.Serialize(sceneFile);
            ok &= Check(saved, "SceneSerializer::Serialize failed for MaterialCustomDataComponent");

            auto loadedScene = std::make_shared<Scene>();
            SceneSerializer serIn(loadedScene.get());
            const bool loaded = serIn.Deserialize(sceneFile);
            ok &= Check(loaded, "SceneSerializer::Deserialize failed for MaterialCustomDataComponent");
            if (loaded) {
                auto view = loadedScene->GetRegistry().view<MaterialCustomDataComponent>();
                size_t count = 0u;
                for (auto e : view) {
                    const auto& c = view.get<MaterialCustomDataComponent>(e);
                    ok &= Check(c == cd, "YAML round-trip must preserve MaterialCustomDataComponent");
                    ++count;
                }
                ok &= Check(count == 1u, "Deserialized scene must contain 1 MaterialCustomDataComponent");
            }
            std::filesystem::remove(sceneFile, ec);
        }

        // 3. PerInstanceCustomData index bounds [0..7] and TexCoord channel bounds [0..3]
        {
            for (int idx = 0; idx < 8; ++idx) {
                MaterialGraphDocument doc = BuildCustomDataColorGraph("CDValid");
                doc.Nodes[0].Properties[0].Value = MaterialValue{ MaterialValueType::Float, { static_cast<float>(idx) } };
                MaterialHLSLSource src{};
                MaterialGraphDiagnostic diag{};
                const bool lowered = MaterialGraphHLSL::LowerBindless(doc, src, nullptr, &diag);
                ok &= Check(lowered && src.UsesPerInstanceCustomData,
                            "PerInstanceCustomData index " + std::to_string(idx) + " failed: " + diag.Message);
            }
            for (float badIdx : { -1.0f, 8.0f, 1.5f }) {
                MaterialGraphDocument doc = BuildCustomDataColorGraph("CDBad");
                doc.Nodes[0].Properties[0].Value = MaterialValue{ MaterialValueType::Float, { badIdx } };
                MaterialGraphIR ir{};
                MaterialGraphDiagnostic diag{};
                const bool valid = MaterialGraph::Validate(doc, ir, &diag);
                ok &= Check(!valid && diag.Code == "MG_CUSTOM_DATA_INDEX",
                            "Out-of-range PerInstanceCustomData must fail with MG_CUSTOM_DATA_INDEX (got " + diag.Code + ")");
            }

            for (int ch = 0; ch < 4; ++ch) {
                MaterialGraphDocument doc = MakeBaseDoc(0x530910ull + static_cast<uint64_t>(ch), "TexCoordValid");
                doc.Nodes.push_back(MakeTexCoordNode(2ull, static_cast<float>(ch)));
                doc.Nodes.push_back(MakeCombineNode(3ull));
                doc.Nodes.push_back(MakeSplit2Node(4ull));
                doc.Nodes.push_back(MakePBRMaster(1ull, false, false));
                Connect(doc, 4ull, "in", 2ull, "UV");
                Connect(doc, 3ull, "r", 4ull, "r");
                Connect(doc, 3ull, "g", 4ull, "g");
                Connect(doc, 1ull, "BaseColor", 3ull, "rgb");
                MaterialHLSLSource src{};
                MaterialGraphDiagnostic diag{};
                const bool lowered = MaterialGraphHLSL::LowerBindless(doc, src, nullptr, &diag);
                ok &= Check(lowered, "TexCoord channel " + std::to_string(ch) + " failed: " + diag.Message);
            }
            {
                MaterialGraphDocument doc = MakeBaseDoc(0x530919ull, "TexCoordBad");
                doc.Nodes.push_back(MakeTexCoordNode(2ull, 4.0f));
                doc.Nodes.push_back(MakePBRMaster(1ull, false, false));
                MaterialGraphIR ir{};
                MaterialGraphDiagnostic diag{};
                const bool valid = MaterialGraph::Validate(doc, ir, &diag);
                ok &= Check(!valid && diag.Code == "MG_TEXCOORD_CHANNEL",
                            "TexCoord channel 4 must fail with MG_TEXCOORD_CHANNEL (got " + diag.Code + ")");
            }
        }

        // 4. CustomizedUV0..3 vertex-legal validation + DXC compile (DXIL & SPIR-V)
        {
            const MaterialGraphDocument validDoc = BuildCustomUVParityGraph("CustomUVValid");
            MaterialHLSLSource fwdSrc{}, visSrc{};
            MaterialGraphDiagnostic diag{};
            const bool fwdOk = MaterialGraphHLSL::LowerBindless(validDoc, fwdSrc, nullptr, &diag);
            ok &= Check(fwdOk && fwdSrc.CustomUVMask == 5u && fwdSrc.UsesPerInstanceCustomData &&
                        fwdSrc.CustomUVFunction.find("KiteEvaluateCustomUVs") != std::string::npos,
                        "Valid CustomizedUV0+2 graph failed Forward bindless lowering: " + diag.Message);
            const bool visOk = MaterialGraphHLSL::LowerBindlessCompute(validDoc, visSrc, nullptr, &diag);
            ok &= Check(visOk && visSrc.CustomUVMask == 5u && visSrc.UsesPerInstanceCustomData &&
                        visSrc.CustomUVFunction.find("KiteEvaluateCustomUVs") != std::string::npos,
                        "Valid CustomizedUV0+2 graph failed VisBuffer compute lowering: " + diag.Message);

            for (const auto& [fmt, target] : std::array<std::pair<RHI::RHIShaderFormat, RHI::RHIType>, 2>{
                    std::pair{ RHI::RHIShaderFormat::DXIL, RHI::RHIType::Direct3D12 },
                    std::pair{ RHI::RHIShaderFormat::SPIRV, RHI::RHIType::Vulkan } }) {
                CompiledMaterialGraphProgram prog{};
                const bool compOk = MaterialGraphProgram::Compile(
                    validDoc, fmt, prog, &diag,
                    MaterialNodeRegistry::Builtins(), MaterialHLSLRegistry::Builtins(),
                    MaterialGraphCompilerBackend::DXC, target);
                ok &= Check(compOk && prog.Vertex.IsValid() && prog.Fragment.IsValid() &&
                            prog.BindlessVertex.IsValid() && prog.BindlessFragment.IsValid() &&
                            prog.VisMaterialEvalCS.IsValid(),
                            std::string("DXC compile failed for CustomizedUV graph (") +
                            (target == RHI::RHIType::Vulkan ? "SPIR-V" : "DXIL") + "): " + diag.Message);

                MaterialGraphDocument cutoutDoc = validDoc;
                cutoutDoc.SurfaceType = "Cutout";
                cutoutDoc.BlendMode = "Masked";
                CompiledMaterialGraphProgram cutProg{};
                const bool cutCompOk = MaterialGraphProgram::Compile(
                    cutoutDoc, fmt, cutProg, &diag,
                    MaterialNodeRegistry::Builtins(), MaterialHLSLRegistry::Builtins(),
                    MaterialGraphCompilerBackend::DXC, target);
                ok &= Check(cutCompOk && cutProg.VisMaterialEvalCS.IsValid(),
                            "Cutout CustomizedUV graph failed DXC compile: " + diag.Message);
            }

            // Pixel-only node (DDX) feeding CustomizedUV0 must be rejected with MG_CUSTOM_UV_PIXEL_ONLY
            {
                MaterialGraphDocument badPix = MakeBaseDoc(0x530920ull, "BadCustomUVPixelOnly");
                badPix.Nodes.push_back(MakeSimpleNode(2ull, "InputUV", {}, { { "uv", MaterialValueType::Float2, std::nullopt, {} } }));
                badPix.Nodes.push_back(MakeSimpleNode(3ull, "DDX",
                    { MakePin("value", MaterialValueType::Float2) },
                    { { "result", MaterialValueType::Float2, std::nullopt, {} } }));
                badPix.Nodes.push_back(MakePBRMaster(1ull, true, false));
                Connect(badPix, 3ull, "value", 2ull, "uv");
                Connect(badPix, 1ull, "CustomizedUV0", 3ull, "result");

                MaterialHLSLSource dummy{};
                MaterialGraphDiagnostic badDiag{};
                const bool badOk = MaterialGraphHLSL::LowerBindless(badPix, dummy, nullptr, &badDiag);
                ok &= Check(!badOk && badDiag.Code == "MG_CUSTOM_UV_PIXEL_ONLY",
                            "DDX in CustomizedUV0 must fail with MG_CUSTOM_UV_PIXEL_ONLY (got " + badDiag.Code + ")");
            }

            // Implicit-gradient texture node (SampleTexture2D) feeding CustomizedUV0 must fail with MG_CUSTOM_UV_IMPLICIT_GRAD
            {
                MaterialGraphDocument badTex = MakeBaseDoc(0x530921ull, "BadCustomUVImplicitGrad");
                badTex.Nodes.push_back(MakeSimpleNode(2ull, "InputUV", {}, { { "uv", MaterialValueType::Float2, std::nullopt, {} } }));
                MaterialGraphNode smpNode = MakeSimpleNode(3ull, "SampleTexture2D",
                    { MakePin("uv", MaterialValueType::Float2) },
                    { { "rgba", MaterialValueType::Float4, std::nullopt, {} },
                      { "rgb", MaterialValueType::Float3, std::nullopt, {} },
                      { "a", MaterialValueType::Float, std::nullopt, {} } });
                smpNode.Properties = {
                    { "texturePath", std::string("textures/white.png") },
                    { "colorSpace", std::string("Linear") },
                    { "sampler", std::string("LinearRepeat") }
                };
                badTex.Nodes.push_back(std::move(smpNode));
                MaterialGraphNode swzNode = MakeSimpleNode(4ull, "Swizzle",
                    { MakePin("in", MaterialValueType::Float3) },
                    { { "out", MaterialValueType::Float2, std::nullopt, {} } });
                swzNode.Properties = { { "mask", std::string("xy") } };
                badTex.Nodes.push_back(std::move(swzNode));
                badTex.Nodes.push_back(MakePBRMaster(1ull, true, false));
                Connect(badTex, 3ull, "uv", 2ull, "uv");
                Connect(badTex, 4ull, "in", 3ull, "rgb");
                Connect(badTex, 1ull, "CustomizedUV0", 4ull, "out");

                MaterialHLSLSource dummy{};
                MaterialGraphDiagnostic badDiag{};
                const bool badOk = MaterialGraphHLSL::LowerBindless(badTex, dummy, nullptr, &badDiag);
                ok &= Check(!badOk && badDiag.Code == "MG_CUSTOM_UV_IMPLICIT_GRAD",
                            "Implicit SampleTexture2D in CustomizedUV0 must fail with MG_CUSTOM_UV_IMPLICIT_GRAD (got " + badDiag.Code + ")");
            }
        }

        if (RHI::RHIShaderCompiler::Get().IsInitialized()) {
            RHI::RHIShaderCompiler::Get().Shutdown();
        }
        std::cout << (ok ? "[PASS] TestCpuCustomUVAndInstanceData\n" : "[FAIL] TestCpuCustomUVAndInstanceData\n");
        return ok;
    }

    RHI::RHIResourceLayout FromNRILayout(nri::Layout l) {
        switch (l) {
            case nri::Layout::COLOR_ATTACHMENT:         return RHI::RHIResourceLayout::ColorAttachment;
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
        rbDesc.DebugName = "S09RB";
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

    void CleanupSubsystems() {
        RHI::RHIBindlessRegistry::Get().Shutdown();
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool TestGpuCustomUVAndInstanceData(RHI::RHIType backend, const char* label) {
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
            std::filesystem::temp_directory_path() / ("KiteCustomUVData_" + std::string(label));
        std::error_code ec;
        std::filesystem::remove_all(tempAssetRoot, ec);
        std::filesystem::create_directories(tempAssetRoot / "Materials", ec);
        ScopedAssetDir assetScope(tempAssetRoot);

        {
            auto cubeMesh = RHI::RHIMesh::CreateCube(4.0f);
            auto quadCubeMesh = RHI::RHIMesh::CreateCube(1.0f);

            // A. GPUInstanceStream 1,000-instance DeviceLocal CustomData dirty-range upload verification
            {
                GPUInstanceStream stream;
                GPUInstanceStreamDesc sdesc{};
                sdesc.InitialInstanceCapacity = 1024u;
                sdesc.MinSlots = 1u;
                sdesc.MaxSlots = 1u;
                sdesc.DebugName = "S09CustomDataStream";
                ok &= Check(stream.Init(sdesc), std::string(label) + ": GPUInstanceStream::Init failed");

                RenderWorld world;
                RenderMeshRecord rec{};
                rec.NativeMesh = quadCubeMesh;
                rec.NativeView = quadCubeMesh->CaptureView();
                RenderMaterialRecord matRec{};
                for (uint32_t i = 0u; i < 1000u; ++i) {
                    RenderMeshInstance inst{};
                    inst.EntityID = 1000u + i;
                    inst.StableUUID = static_cast<uint64_t>(inst.EntityID);
                    inst.WorldTransform = glm::translate(glm::mat4(1.0f), glm::vec3(static_cast<float>(i % 40u), static_cast<float>(i / 40u), 0.0f));
                    inst.PrevWorldTransform = inst.WorldTransform;
                    inst.TransformEpoch = 1ull;
                    inst.CustomData[0] = static_cast<float>(i % 40u) / 39.0f;
                    inst.CustomData[4] = static_cast<float>(i / 40u) / 24.0f;
                    world.EmplaceMeshInstance(inst, rec, matRec);
                }

                auto submitStep = [&](GPUInstanceStreamSlice& outSlice) -> bool {
                    RHI::RHICommandBuffer cmd;
                    if (!cmd.Init(device.GetGraphicsQueue()) || !cmd.Begin()) return false;
                    outSlice = stream.BeginUploadSlice(world, nullptr, nullptr, &cmd, nullptr);
                    if (!outSlice.Valid || !cmd.End()) return false;
                    RHI::RHICompletionToken tok{};
                    if (!cmd.SubmitAsync(tok, device.GetGraphicsQueue())) return false;
                    stream.CommitSlice(outSlice, tok);
                    return device.WaitForCompletion(tok, 4000u);
                };

                GPUInstanceStreamSlice s0{}, s1{}, s2{};
                ok &= Check(submitStep(s0), std::string(label) + ": Stream frame 0 failed");
                const auto st0 = stream.GetStats();
                ok &= Check(st0.CustomDataIsDeviceLocal && s0.CustomDataBuffer != nullptr &&
                            st0.LastCustomDataUploadedBytes == 1000ull * sizeof(GPUInstanceCustomData),
                            std::string(label) + ": Frame 0 must upload 1000x32B into DeviceLocal CustomData SSBO");

                ok &= Check(submitStep(s1), std::string(label) + ": Stream frame 1 failed");
                const auto st1 = stream.GetStats();
                ok &= Check(st1.LastCustomDataUploadedBytes == 0ull && st1.LastUploadedBytes == 0ull,
                            std::string(label) + ": Unchanged frame 1 must upload 0 bytes (got " +
                            std::to_string(st1.LastCustomDataUploadedBytes) + ")");

                // Mutate ONLY instance 42 CustomData
                world.Meshes[42].CustomData[0] = 0.77f;
                world.Meshes[42].CustomData[7] = 0.33f;
                ok &= Check(submitStep(s2), std::string(label) + ": Stream frame 2 failed");
                const auto st2 = stream.GetStats();
                ok &= Check(st2.LastCustomDataUploadedBytes == sizeof(GPUInstanceCustomData) &&
                            st2.LastUploadedBytes == 0ull,
                            std::string(label) + ": Single dirty instance must upload 32B CustomData and 0B GPUInstanceData (got " +
                            std::to_string(st2.LastCustomDataUploadedBytes) + "/" + std::to_string(st2.LastUploadedBytes) + ")");
                stream.Shutdown();
            }

            auto writeGraph = [&](const MaterialGraphDocument& doc, const std::string& relPath) -> bool {
                std::string yaml;
                MaterialGraphDiagnostic d{};
                if (!MaterialGraph::Serialize(doc, yaml, &d)) return false;
                return WriteTextFile(tempAssetRoot / relPath, yaml);
            };
            const std::string customUVRel = "Materials/CustomUVParity.kiteasset";
            const std::string customDataRel = "Materials/CustomDataGrid.kiteasset";
            ok &= Check(writeGraph(BuildCustomUVParityGraph("CustomUVParity"), customUVRel) &&
                        writeGraph(BuildCustomDataColorGraph("CustomDataGrid"), customDataRel),
                        std::string(label) + ": Serialize S09 test materials failed");

            // B. CustomizedUV0 + CustomizedUV2 Forward vs VisBuffer linear-field PSNR >= 60 dB
            {
                constexpr uint32_t kW = 128u, kH = 128u;
                RHI::RHITexture colorTex, depthTex;
                auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S09ParityCol");
                colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::CopySource | RHI::RHITextureUsage::ShaderResource;
                auto depDesc = RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S09ParityDep");
                ok &= Check(colorTex.Init(colDesc) && depthTex.Init(depDesc), std::string(label) + ": Parity RT init failed");

                PerspectiveCamera cam;
                cam.SetPosition({ 0.0f, 0.0f, 4.0f });
                cam.SetPerspective(50.0f, 1.0f, 0.1f, 50.0f);

                uint64_t frameIdx = 1ull;
                auto renderParity = [&](GeometryVisibilityMode route, uint64_t viewKey, std::vector<uint8_t>& outImg) -> bool {
                    RenderWorld world;
                    RenderMeshRecord meshRec{};
                    meshRec.NativeMesh = cubeMesh;
                    meshRec.NativeView = cubeMesh->CaptureView();
                    RenderMeshInstance inst{};
                    inst.EntityID = 530901u;
                    inst.StableUUID = 530901ull;
                    inst.WorldTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -1.0f));
                    inst.PrevWorldTransform = inst.WorldTransform;
                    inst.CustomData[0] = 0.25f;
                    inst.CustomData[1] = 0.35f;
                    inst.CustomData[4] = 0.30f;
                    RenderMaterialRecord matRec{};
                    matRec.MaterialPath = customUVRel;
                    matRec.UseMaterialGraph = true;
                    matRec.ContentRevision = 1ull;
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
                    req.Settings.GeometryRouteMode = route;
                    req.Settings.EnableBindlessMaterials = true;
                    req.ColorTarget = &colorTex;
                    req.DepthTarget = &depthTex;
                    req.CameraCut = true;
                    req.ViewInstanceKey = viewKey;
                    req.ProfilerFrameIndex = frameIdx++;
                    const auto res = svc.RenderView(world, req);
                    if (!res.Success) return false;
                    return ReadbackRGBA8Image(device, colorTex, outImg);
                };

                std::vector<uint8_t> fwdImg, visImg;
                ok &= Check(renderParity(GeometryVisibilityMode::CPUForward, 0x530910ull, fwdImg) &&
                            renderParity(GeometryVisibilityMode::VisibilityIndexed, 0x530911ull, visImg),
                            std::string(label) + ": CustomizedUV0/2 parity render failed");
                if (!fwdImg.empty() && !visImg.empty()) {
                    double mse = 0.0;
                    size_t sampleCount = 0u;
                    uint8_t minR = 255u, maxR = 0u;
                    for (uint32_t y = 24u; y < 104u; ++y) {
                        for (uint32_t x = 24u; x < 104u; ++x) {
                            const size_t idx = (static_cast<size_t>(y) * kW + x) * 4u;
                            minR = (std::min)(minR, fwdImg[idx]);
                            maxR = (std::max)(maxR, fwdImg[idx]);
                            for (size_t c = 0u; c < 3u; ++c) {
                                const double d = (static_cast<double>(fwdImg[idx + c]) -
                                                  static_cast<double>(visImg[idx + c])) / 255.0;
                                mse += d * d;
                                ++sampleCount;
                            }
                        }
                    }
                    mse /= static_cast<double>(sampleCount);
                    const double psnr = (mse <= 1e-12) ? 99.0 : (10.0 * std::log10(1.0 / mse));
                    std::cout << "[PARITY] " << label << " CustomizedUV0+2 Forward vs VisBuffer: PSNR="
                              << std::fixed << std::setprecision(2) << psnr
                              << " dB (R range " << int(minR) << ".." << int(maxR) << ")\n";
                    ok &= Check(maxR > minR + 20u && psnr >= 60.0,
                                std::string(label) + ": CustomizedUV0+2 PSNR < 60 dB or flat field");
                }
            }

            // C. 1,000-instance grid visual verification across Forward & VisBuffer
            {
                constexpr uint32_t kGridCols = 40u;
                constexpr uint32_t kGridRows = 25u;
                constexpr uint32_t kGW = 400u;
                constexpr uint32_t kGH = 250u;
                RHI::RHITexture gridCol, gridDep;
                auto gColDesc = RHI::RHITextureDesc::RenderTarget2D(kGW, kGH, RHI::RHITextureFormat::RGBA8_UNORM, "S09GridCol");
                gColDesc.Usage = gColDesc.Usage | RHI::RHITextureUsage::CopySource | RHI::RHITextureUsage::ShaderResource;
                auto gDepDesc = RHI::RHITextureDesc::DepthStencil2D(kGW, kGH, RHI::RHITextureFormat::D32_FLOAT, "S09GridDep");
                ok &= Check(gridCol.Init(gColDesc) && gridDep.Init(gDepDesc), std::string(label) + ": Grid RT init failed");

                PerspectiveCamera cam;
                cam.SetPosition({ 0.0f, 0.0f, 36.0f });
                cam.SetPerspective(45.0f, static_cast<float>(kGW) / static_cast<float>(kGH), 0.1f, 100.0f);
                const glm::mat4 vp = cam.GetViewProjectionMatrix();

                auto renderGrid = [&](GeometryVisibilityMode route, uint64_t viewKey, std::vector<uint8_t>& outImg) -> bool {
                    RenderWorld world;
                    RenderMeshRecord meshRec{};
                    meshRec.NativeMesh = quadCubeMesh;
                    meshRec.NativeView = quadCubeMesh->CaptureView();
                    RenderMaterialRecord matRec{};
                    matRec.MaterialPath = customDataRel;
                    matRec.UseMaterialGraph = true;
                    matRec.ContentRevision = 1ull;

                    for (uint32_t r = 0u; r < kGridRows; ++r) {
                        for (uint32_t c = 0u; c < kGridCols; ++c) {
                            const uint32_t idx = r * kGridCols + c;
                            const float x = (static_cast<float>(c) - 19.5f) * 1.15f;
                            const float y = (static_cast<float>(r) - 12.0f) * 1.15f;
                            RenderMeshInstance inst{};
                            inst.EntityID = 600000u + idx;
                            inst.StableUUID = static_cast<uint64_t>(inst.EntityID);
                            inst.WorldTransform = glm::scale(glm::translate(glm::mat4(1.0f), glm::vec3(x, y, 0.0f)),
                                                             glm::vec3(0.85f));
                            inst.PrevWorldTransform = inst.WorldTransform;
                            inst.CustomData[0] = static_cast<float>(c) / static_cast<float>(kGridCols - 1u);
                            inst.CustomData[1] = static_cast<float>(r) / static_cast<float>(kGridRows - 1u);
                            inst.CustomData[4] = static_cast<float>((idx * 7u) % 29u) / 28.0f;
                            world.EmplaceMeshInstance(inst, meshRec, matRec);
                        }
                    }

                    ViewRequest req{};
                    req.Kind = RenderViewKind::Main;
                    req.Width = kGW;
                    req.Height = kGH;
                    req.Camera = cam;
                    req.Settings = TestSupport::MakeMinimalRenderSettings();
                    req.Settings.EnableShadows = false;
                    req.Settings.EnableSkybox = false;
                    req.Settings.EnableToneMapping = true;
                    req.Settings.ToneMappingMode = 3; // Linear Bypass
                    req.Settings.Gamma = 1.0f;
                    req.Settings.UseExactSRGBOETF = false;
                    req.Settings.Exposure = 1.0f;
                    req.Settings.GeometryRouteMode = route;
                    req.Settings.EnableBindlessMaterials = true;
                    req.ColorTarget = &gridCol;
                    req.DepthTarget = &gridDep;
                    req.CameraCut = true;
                    req.ViewInstanceKey = viewKey;
                    req.ProfilerFrameIndex = 100ull + static_cast<uint64_t>(route);
                    const auto res = svc.RenderView(world, req);
                    if (!res.Success) return false;
                    return ReadbackRGBA8Image(device, gridCol, outImg);
                };

                std::vector<uint8_t> fwdGrid, visGrid;
                ok &= Check(renderGrid(GeometryVisibilityMode::CPUForward, 0x530920ull, fwdGrid) &&
                            renderGrid(GeometryVisibilityMode::VisibilityIndexed, 0x530921ull, visGrid),
                            std::string(label) + ": 1000-instance CustomData grid render failed");

                if (!fwdGrid.empty() && !visGrid.empty()) {
                    const std::array<std::pair<uint32_t, uint32_t>, 6> probes{{
                        { 2u, 2u }, { 37u, 2u }, { 19u, 12u }, { 2u, 22u }, { 37u, 22u }, { 27u, 17u }
                    }};
                    for (const auto& [c, r] : probes) {
                        const uint32_t idx = r * kGridCols + c;
                        const float x = (static_cast<float>(c) - 19.5f) * 1.15f;
                        const float y = (static_cast<float>(r) - 12.0f) * 1.15f;
                        const glm::vec4 clip = vp * glm::vec4(x, y, 0.425f, 1.0f);
                        const glm::vec2 ndc = glm::vec2(clip.x, clip.y) / clip.w;
                        const uint32_t px = std::clamp<uint32_t>(
                            static_cast<uint32_t>((ndc.x * 0.5f + 0.5f) * static_cast<float>(kGW)), 0u, kGW - 1u);
                        const uint32_t py = std::clamp<uint32_t>(
                            static_cast<uint32_t>((0.5f - ndc.y * 0.5f) * static_cast<float>(kGH)), 0u, kGH - 1u);
                        const size_t pIdx = (static_cast<size_t>(py) * kGW + px) * 4u;
                        const int expR = static_cast<int>(std::lround(255.0 * static_cast<double>(c) / static_cast<double>(kGridCols - 1u)));
                        const int expG = static_cast<int>(std::lround(255.0 * static_cast<double>(r) / static_cast<double>(kGridRows - 1u)));
                        const int expB = static_cast<int>(std::lround(255.0 * static_cast<double>((idx * 7u) % 29u) / 28.0));

                        auto checkPix = [&](const std::vector<uint8_t>& img, const char* routeName) {
                            const int dr = std::abs(static_cast<int>(img[pIdx + 0]) - expR);
                            const int dg = std::abs(static_cast<int>(img[pIdx + 1]) - expG);
                            const int db = std::abs(static_cast<int>(img[pIdx + 2]) - expB);
                            return Check(dr <= 5 && dg <= 5 && db <= 5,
                                std::string(label) + " 1000-inst " + routeName + " cell(" + std::to_string(c) + "," + std::to_string(r) +
                                ") mismatch: expected (" + std::to_string(expR) + "," + std::to_string(expG) + "," + std::to_string(expB) +
                                ") got (" + std::to_string(img[pIdx + 0]) + "," + std::to_string(img[pIdx + 1]) + "," + std::to_string(img[pIdx + 2]) + ")");
                        };
                        ok &= checkPix(fwdGrid, "Forward");
                        ok &= checkPix(visGrid, "VisBuffer");
                    }
                }
            }

            ok &= Check(device.WaitIdle(), std::string(label) + ": WaitIdle failed");
            ok &= Check(RHI::GetRHIValidationErrorCount() == errBefore,
                        std::string(label) + ": NRI validation errors observed");
        }

        svc.Shutdown();
        CleanupSubsystems();
        std::filesystem::remove_all(tempAssetRoot, ec);
        std::cout << (ok ? "[PASS] TestGpuCustomUVAndInstanceData(" : "[FAIL] TestGpuCustomUVAndInstanceData(") << label << ")\n";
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
        ok &= Check(TestCpuCustomUVAndInstanceData(), "TestCpuCustomUVAndInstanceData");
    }
    if (runGpu) {
        ok &= Check(TestGpuCustomUVAndInstanceData(RHI::RHIType::Direct3D12, "D3D12"),
                    "TestGpuCustomUVAndInstanceData(D3D12)");
        ok &= Check(TestGpuCustomUVAndInstanceData(RHI::RHIType::Vulkan, "Vulkan"),
                    "TestGpuCustomUVAndInstanceData(Vulkan)");
    }

    if (!ok) {
        std::cerr << "[FAIL] KiteM53CustomUVAndInstanceDataTests failed.\n";
        return 1;
    }
    std::cout << "[PASS] All KiteM53CustomUVAndInstanceDataTests passed.\n";
    return 0;
}
