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

#include <Kite/MaterialFunction.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/MaterialInstance.hpp>
#include <Kite/RHI/RHIShader.hpp>

#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

using namespace Kite;

namespace {

    bool Check(bool cond, const std::string& msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
        }
        return cond;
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
        } else if (type == MaterialValueType::MaterialAttributes) {
            p.Default = MaterialValue{ MaterialValueType::MaterialAttributes, {} };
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

    bool TestFunctionTextureInputEquivalence() {
        bool ok = true;
        // Graph A: Function taking Texture2D + Float2 UV, expanding via custom MaterialFunctionLookupFn
        MaterialFunctionDocument fnDoc = MaterialFunctionCodec::Create("MF_SampleTex2D", "Test");
        fnDoc.Identity = 530401ull;
        fnDoc.Inputs = {
            { "tex", MaterialValueType::Texture2D, std::nullopt },
            { "uv", MaterialValueType::Float2, MaterialValue{ MaterialValueType::Float2, { 0.0f, 0.0f } } }
        };
        fnDoc.Outputs = { { "rgb", MaterialValueType::Float3 } };

        {
            MaterialGraphNode inTex{};
            inTex.ID = 1u;
            inTex.Type = "FunctionInput";
            inTex.Properties = { { "name", std::string("tex"), {} } };
            inTex.Outputs = { { "value", MaterialValueType::Texture2D, std::nullopt, {} } };
            fnDoc.Nodes.push_back(std::move(inTex));

            MaterialGraphNode inUV{};
            inUV.ID = 2u;
            inUV.Type = "FunctionInput";
            inUV.Properties = {
                { "name", std::string("uv"), {} },
                { "defaultValue", MaterialValue{ MaterialValueType::Float2, { 0.0f, 0.0f } }, {} }
            };
            inUV.Outputs = { { "value", MaterialValueType::Float2, std::nullopt, {} } };
            fnDoc.Nodes.push_back(std::move(inUV));

            MaterialGraphNode sample{};
            sample.ID = 3u;
            sample.Type = "SampleTexture2D";
            sample.Inputs = {
                { "texture", MaterialValueType::Texture2D, std::nullopt, {} },
                MakePin("uv", MaterialValueType::Float2)
            };
            sample.Outputs = {
                { "rgba", MaterialValueType::Float4, std::nullopt, {} },
                { "rgb", MaterialValueType::Float3, std::nullopt, {} },
                { "a", MaterialValueType::Float, std::nullopt, {} }
            };
            fnDoc.Nodes.push_back(std::move(sample));

            MaterialGraphNode outRgb{};
            outRgb.ID = 4u;
            outRgb.Type = "FunctionOutput";
            outRgb.Properties = { { "name", std::string("rgb"), {} } };
            outRgb.Inputs = { MakePin("value", MaterialValueType::Float3) };
            fnDoc.Nodes.push_back(std::move(outRgb));

            fnDoc.Connections = {
                { { 1u, "value" }, { 3u, "texture" }, {} },
                { { 2u, "value" }, { 3u, "uv" }, {} },
                { { 3u, "rgb" }, { 4u, "value" }, {} }
            };
        }

        // Round-trip serialize/parse MaterialFunction with Texture2D input
        const std::string serializedFn = MaterialFunctionCodec::Serialize(fnDoc);
        MaterialFunctionDocument reparsedFn{};
        MaterialGraphDiagnostic diag{};
        ok &= Check(MaterialFunctionCodec::Parse(serializedFn, reparsedFn, &diag),
                    "MaterialFunctionCodec::Parse with Texture2D input failed: " + diag.Message);
        ok &= Check(reparsedFn.Inputs.size() == 2u && reparsedFn.Inputs[0].Type == MaterialValueType::Texture2D,
                    "Parsed MaterialFunction lost Texture2D input type");

        MaterialGraphDocument callGraph = MaterialGraph::Create("S04FuncCallGraph");
        callGraph.Identity = 530402ull;
        callGraph.Nodes.clear();
        {
            MaterialGraphNode texParam{};
            texParam.ID = 1u;
            texParam.Type = "TextureObjectParameter";
            texParam.Properties = {
                { "parameterName", std::string("AlbedoTex"), {} },
                { "textureType", std::string("Texture2D"), {} },
                { "texturePath", std::string("textures/test_albedo.ktx2"), {} },
                { "colorSpace", std::string("sRGB"), {} },
                { "sampler", std::string("LinearRepeat"), {} },
                { "fallback", std::string("White"), {} }
            };
            texParam.Outputs = { { "texture", MaterialValueType::Texture2D, std::nullopt, {} } };
            callGraph.Nodes.push_back(std::move(texParam));

            MaterialGraphNode uvNode{};
            uvNode.ID = 2u;
            uvNode.Type = "InputUV";
            uvNode.Outputs = { { "uv", MaterialValueType::Float2, std::nullopt, {} } };
            callGraph.Nodes.push_back(std::move(uvNode));

            MaterialGraphNode call{};
            call.ID = 3u;
            call.Type = "MaterialFunctionCall";
            call.Properties = { { "functionPath", std::string("test://functions/MF_SampleTex2D"), {} } };
            call.Inputs = {
                { "tex", MaterialValueType::Texture2D, std::nullopt, {} },
                MakePin("uv", MaterialValueType::Float2)
            };
            call.Outputs = { { "rgb", MaterialValueType::Float3, std::nullopt, {} } };
            callGraph.Nodes.push_back(std::move(call));

            callGraph.Nodes.push_back(MakePBRMaster(4u));
            callGraph.Connections = {
                { { 1u, "texture" }, { 3u, "tex" }, {} },
                { { 2u, "uv" }, { 3u, "uv" }, {} },
                { { 3u, "rgb" }, { 4u, "BaseColor" }, {} }
            };
        }

        // Expand explicitly with custom lookup and compare against manually inlined graph
        MaterialGraphDocument expandedGraph{};
        std::vector<std::string> refs;
        auto lookup = [&](std::string_view p, MaterialFunctionDocument& outF, MaterialGraphDiagnostic*) {
            if (p == "test://functions/MF_SampleTex2D") {
                outF = reparsedFn;
                return true;
            }
            return false;
        };
        ok &= Check(MaterialGraphFunctionInliner::ExpandDocument(callGraph, expandedGraph, refs, lookup, &diag),
                    "ExpandDocument failed: " + diag.Message);

        MaterialGraphDocument inlineGraph = MaterialGraph::Create("S04FuncCallGraph");
        inlineGraph.Identity = 530402ull;
        inlineGraph.Nodes.clear();
        {
            inlineGraph.Nodes.push_back(callGraph.Nodes[0]); // TextureObjectParameter (id 1)
            inlineGraph.Nodes.push_back(callGraph.Nodes[1]); // InputUV (id 2)

            MaterialGraphNode sample{};
            sample.ID = 10u;
            sample.Type = "SampleTexture2D";
            sample.Inputs = {
                { "texture", MaterialValueType::Texture2D, std::nullopt, {} },
                MakePin("uv", MaterialValueType::Float2)
            };
            sample.Outputs = {
                { "rgba", MaterialValueType::Float4, std::nullopt, {} },
                { "rgb", MaterialValueType::Float3, std::nullopt, {} },
                { "a", MaterialValueType::Float, std::nullopt, {} }
            };
            inlineGraph.Nodes.push_back(std::move(sample));
            inlineGraph.Nodes.push_back(MakePBRMaster(4u));
            inlineGraph.Connections = {
                { { 1u, "texture" }, { 10u, "texture" }, {} },
                { { 2u, "uv" }, { 10u, "uv" }, {} },
                { { 10u, "rgb" }, { 4u, "BaseColor" }, {} }
            };
        }

        MaterialHLSLSource hlslExpanded{};
        MaterialHLSLSource hlslInlined{};
        {
            const bool lowerExpOk = MaterialGraphHLSL::Lower(expandedGraph, hlslExpanded, &diag);
            ok &= Check(lowerExpOk, "Lower(expanded) failed: " + diag.Message);
            const bool lowerInlOk = MaterialGraphHLSL::Lower(inlineGraph, hlslInlined, &diag);
            ok &= Check(lowerInlOk, "Lower(inlined) failed: " + diag.Message);
        }

        ok &= Check(hlslExpanded.Textures.size() == 1u && hlslInlined.Textures.size() == 1u,
                    "Expected 1 bound texture slot for TextureObjectParameter");
        if (!hlslExpanded.Textures.empty() && !hlslInlined.Textures.empty()) {
            ok &= Check(hlslExpanded.Textures[0].Path == hlslInlined.Textures[0].Path &&
                        hlslExpanded.Textures[0].ParameterName == "AlbedoTex" &&
                        hlslExpanded.Textures[0].ParameterName == hlslInlined.Textures[0].ParameterName,
                        "Expanded function texture slot differs from inlined graph");
        }

        // Compile both to DXIL & SPIR-V via MaterialGraphProgram::Compile
        if (RHI::RHIShaderCompiler::Get().Init()) {
            for (const auto fmt : { RHI::RHIShaderFormat::DXIL, RHI::RHIShaderFormat::SPIRV }) {
                CompiledMaterialGraphProgram progExpanded{};
                CompiledMaterialGraphProgram progInlined{};
                ok &= Check(MaterialGraphProgram::Compile(expandedGraph, fmt, progExpanded, &diag),
                            "Compile(expanded) failed: " + diag.Message);
                ok &= Check(MaterialGraphProgram::Compile(inlineGraph, fmt, progInlined, &diag),
                            "Compile(inlined) failed: " + diag.Message);
                ok &= Check(progExpanded.BindlessFragment.IsValid() && progInlined.BindlessFragment.IsValid(),
                            "Expected bindless fragment shader to compile cleanly");
            }
            RHI::RHIShaderCompiler::Get().Shutdown();
        }

        std::cout << (ok ? "[PASS] TestFunctionTextureInputEquivalence\n" : "[FAIL] TestFunctionTextureInputEquivalence\n");
        return ok;
    }

    bool TestTextureObjectSlotDeduplication() {
        bool ok = true;
        MaterialGraphDocument doc = MaterialGraph::Create("S04SharedTexObj");
        doc.Identity = 530403ull;
        doc.Nodes.clear();

        MaterialGraphNode texParam{};
        texParam.ID = 1u;
        texParam.Type = "TextureObjectParameter";
        texParam.Properties = {
            { "parameterName", std::string("SharedAlbedo"), {} },
            { "textureType", std::string("Texture2D"), {} },
            { "texturePath", std::string("textures/shared.ktx2"), {} },
            { "colorSpace", std::string("sRGB"), {} },
            { "sampler", std::string("LinearRepeat"), {} },
            { "fallback", std::string("White"), {} }
        };
        texParam.Outputs = { { "texture", MaterialValueType::Texture2D, std::nullopt, {} } };
        doc.Nodes.push_back(std::move(texParam));

        MaterialGraphNode uvNode{};
        uvNode.ID = 2u;
        uvNode.Type = "InputUV";
        uvNode.Outputs = { { "uv", MaterialValueType::Float2, std::nullopt, {} } };
        doc.Nodes.push_back(std::move(uvNode));

        for (uint64_t sid : { 3ull, 4ull }) {
            MaterialGraphNode sample{};
            sample.ID = sid;
            sample.Type = "SampleTexture2D";
            sample.Inputs = {
                { "texture", MaterialValueType::Texture2D, std::nullopt, {} },
                MakePin("uv", MaterialValueType::Float2)
            };
            sample.Outputs = {
                { "rgba", MaterialValueType::Float4, std::nullopt, {} },
                { "rgb", MaterialValueType::Float3, std::nullopt, {} },
                { "a", MaterialValueType::Float, std::nullopt, {} }
            };
            doc.Nodes.push_back(std::move(sample));
        }

        MaterialGraphNode addNode{};
        addNode.ID = 5u;
        addNode.Type = "Add";
        addNode.Inputs = { MakePin("a", MaterialValueType::Float3), MakePin("b", MaterialValueType::Float3) };
        addNode.Outputs = { { "result", MaterialValueType::Float3, std::nullopt, {} } };
        doc.Nodes.push_back(std::move(addNode));

        doc.Nodes.push_back(MakePBRMaster(6u));
        doc.Connections = {
            { { 1u, "texture" }, { 3u, "texture" }, {} },
            { { 2u, "uv" }, { 3u, "uv" }, {} },
            { { 1u, "texture" }, { 4u, "texture" }, {} },
            { { 2u, "uv" }, { 4u, "uv" }, {} },
            { { 3u, "rgb" }, { 5u, "a" }, {} },
            { { 4u, "rgb" }, { 5u, "b" }, {} },
            { { 5u, "result" }, { 6u, "BaseColor" }, {} }
        };

        MaterialHLSLSource hlsl{};
        MaterialGraphDiagnostic diag{};
        const bool lowerSharedOk = MaterialGraphHLSL::Lower(doc, hlsl, &diag);
        ok &= Check(lowerSharedOk, "Shared TextureObjectParameter lowering failed: " + diag.Message);
        ok &= Check(hlsl.Textures.size() == 1u,
                    "Expected 1 deduplicated texture slot for two samples of same TextureObjectParameter, got " +
                        std::to_string(hlsl.Textures.size()));

        std::cout << (ok ? "[PASS] TestTextureObjectSlotDeduplication\n" : "[FAIL] TestTextureObjectSlotDeduplication\n");
        return ok;
    }

    bool TestTextureObjectValidationRejections() {
        bool ok = true;

        auto baseTexDoc = []() {
            MaterialGraphDocument doc = MaterialGraph::Create("S04Invalid");
            doc.Identity = 530404ull;
            doc.Nodes.clear();

            MaterialGraphNode texObj{};
            texObj.ID = 1u;
            texObj.Type = "TextureObject";
            texObj.Properties = {
                { "textureType", std::string("Texture2D"), {} },
                { "texturePath", std::string("textures/test.ktx2"), {} },
                { "colorSpace", std::string("sRGB"), {} },
                { "sampler", std::string("LinearRepeat"), {} },
                { "fallback", std::string("White"), {} }
            };
            texObj.Outputs = { { "texture", MaterialValueType::Texture2D, std::nullopt, {} } };
            doc.Nodes.push_back(std::move(texObj));
            doc.Nodes.push_back(MakePBRMaster(10u));
            return doc;
        };

        // 1. Branching on a Texture2D object must fail validation
        {
            MaterialGraphDocument doc = baseTexDoc();
            MaterialGraphNode branch{};
            branch.ID = 2u;
            branch.Type = "Branch";
            branch.Inputs = {
                MakePin("condition", MaterialValueType::Float),
                { "true", MaterialValueType::Texture2D, std::nullopt, {} },
                { "false", MaterialValueType::Texture2D, std::nullopt, {} }
            };
            branch.Outputs = { { "result", MaterialValueType::Texture2D, std::nullopt, {} } };
            doc.Nodes.push_back(std::move(branch));

            MaterialGraphNode sample{};
            sample.ID = 3u;
            sample.Type = "SampleTexture2D";
            sample.Inputs = {
                { "texture", MaterialValueType::Texture2D, std::nullopt, {} },
                MakePin("uv", MaterialValueType::Float2)
            };
            sample.Outputs = {
                { "rgba", MaterialValueType::Float4, std::nullopt, {} },
                { "rgb", MaterialValueType::Float3, std::nullopt, {} },
                { "a", MaterialValueType::Float, std::nullopt, {} }
            };
            doc.Nodes.push_back(std::move(sample));
            doc.Connections = {
                { { 1u, "texture" }, { 2u, "true" }, {} },
                { { 1u, "texture" }, { 2u, "false" }, {} },
                { { 2u, "result" }, { 3u, "texture" }, {} },
                { { 3u, "rgb" }, { 10u, "BaseColor" }, {} }
            };

            MaterialGraphIR ir{};
            MaterialGraphDiagnostic diag{};
            ok &= Check(!MaterialGraph::Validate(doc, ir, &diag),
                        "Branching on Texture2D object must fail validation");
        }

        // 2. Arithmetic / Lerp on Texture2D object must fail validation
        for (const char* opType : { "Add", "Multiply", "Lerp" }) {
            MaterialGraphDocument doc = baseTexDoc();
            MaterialGraphNode op{};
            op.ID = 2u;
            op.Type = opType;
            if (std::string_view(opType) == "Lerp") {
                op.Inputs = {
                    { "a", MaterialValueType::Texture2D, std::nullopt, {} },
                    { "b", MaterialValueType::Texture2D, std::nullopt, {} },
                    MakePin("alpha", MaterialValueType::Float)
                };
                doc.Connections = {
                    { { 1u, "texture" }, { 2u, "a" }, {} },
                    { { 1u, "texture" }, { 2u, "b" }, {} }
                };
            } else {
                op.Inputs = {
                    { "a", MaterialValueType::Texture2D, std::nullopt, {} },
                    MakePin("b", MaterialValueType::Float)
                };
                doc.Connections = {
                    { { 1u, "texture" }, { 2u, "a" }, {} }
                };
            }
            op.Outputs = { { "result", MaterialValueType::Texture2D, std::nullopt, {} } };
            doc.Nodes.push_back(std::move(op));
            doc.Connections.push_back({ { 2u, "result" }, { 10u, "BaseColor" }, {} });

            MaterialGraphIR ir{};
            MaterialGraphDiagnostic diag{};
            ok &= Check(!MaterialGraph::Validate(doc, ir, &diag),
                        std::string(opType) + " on Texture2D object must fail validation");
        }

        // 3. Dimension mismatch (TextureCube into SampleTexture2D) must fail validation
        {
            MaterialGraphDocument doc = MaterialGraph::Create("S04Mismatch");
            doc.Identity = 530405ull;
            doc.Nodes.clear();
            MaterialGraphNode texCube{};
            texCube.ID = 1u;
            texCube.Type = "TextureObject";
            texCube.Properties = {
                { "textureType", std::string("TextureCube"), {} },
                { "texturePath", std::string("textures/env.ktx2"), {} }
            };
            texCube.Outputs = { { "texture", MaterialValueType::TextureCube, std::nullopt, {} } };
            doc.Nodes.push_back(std::move(texCube));

            MaterialGraphNode sample{};
            sample.ID = 2u;
            sample.Type = "SampleTexture2D";
            sample.Inputs = {
                { "texture", MaterialValueType::Texture2D, std::nullopt, {} },
                MakePin("uv", MaterialValueType::Float2)
            };
            sample.Outputs = {
                { "rgba", MaterialValueType::Float4, std::nullopt, {} },
                { "rgb", MaterialValueType::Float3, std::nullopt, {} },
                { "a", MaterialValueType::Float, std::nullopt, {} }
            };
            doc.Nodes.push_back(std::move(sample));
            doc.Nodes.push_back(MakePBRMaster(10u));
            doc.Connections = {
                { { 1u, "texture" }, { 2u, "texture" }, {} },
                { { 2u, "rgb" }, { 10u, "BaseColor" }, {} }
            };

            MaterialGraphIR ir{};
            MaterialGraphDiagnostic diag{};
            ok &= Check(!MaterialGraph::Validate(doc, ir, &diag),
                        "TextureCube wired into SampleTexture2D must fail validation");
        }

        // 4. Legacy v1 SampleTexture2D missing texturePath still fails with MG_RESOURCE_PATH
        {
            MaterialGraphDocument doc = MaterialGraph::Create("S04LegacyMissingPath");
            doc.Identity = 530406ull;
            doc.Nodes.clear();
            MaterialGraphNode sample{};
            sample.ID = 2u;
            sample.Type = "SampleTexture2D";
            sample.Properties = {
                { "colorSpace", std::string("sRGB"), {} },
                { "sampler", std::string("LinearRepeat"), {} }
            };
            sample.Inputs = { MakePin("uv", MaterialValueType::Float2) };
            sample.Outputs = {
                { "rgba", MaterialValueType::Float4, std::nullopt, {} },
                { "rgb", MaterialValueType::Float3, std::nullopt, {} },
                { "a", MaterialValueType::Float, std::nullopt, {} }
            };
            doc.Nodes.push_back(std::move(sample));
            doc.Nodes.push_back(MakePBRMaster(10u));
            doc.Connections = { { { 2u, "rgb" }, { 10u, "BaseColor" }, {} } };

            MaterialGraphIR ir{};
            MaterialGraphDiagnostic diag{};
            const bool valid = MaterialGraph::Validate(doc, ir, &diag);
            ok &= Check(!valid && diag.Code == "MG_RESOURCE_PATH",
                        "Legacy SampleTexture2D without texturePath must fail with MG_RESOURCE_PATH (got '" + diag.Code + "')");
        }

        std::cout << (ok ? "[PASS] TestTextureObjectValidationRejections\n" : "[FAIL] TestTextureObjectValidationRejections\n");
        return ok;
    }

    bool TestInstanceTextureObjectOverrideNoRecompile() {
        bool ok = true;
        MaterialGraphDocument masterDoc = MaterialGraph::Create("S04Master");
        masterDoc.Identity = 530407ull;
        masterDoc.Nodes.clear();
        {
            MaterialGraphNode texParam{};
            texParam.ID = 1u;
            texParam.Type = "TextureObjectParameter";
            texParam.Properties = {
                { "parameterName", std::string("SurfaceTintMap"), {} },
                { "textureType", std::string("Texture2D"), {} },
                { "texturePath", std::string("textures/default_tint.ktx2"), {} },
                { "colorSpace", std::string("sRGB"), {} },
                { "sampler", std::string("LinearRepeat"), {} },
                { "fallback", std::string("White"), {} }
            };
            texParam.Outputs = { { "texture", MaterialValueType::Texture2D, std::nullopt, {} } };
            masterDoc.Nodes.push_back(std::move(texParam));

            MaterialGraphNode uvNode{};
            uvNode.ID = 2u;
            uvNode.Type = "InputUV";
            uvNode.Outputs = { { "uv", MaterialValueType::Float2, std::nullopt, {} } };
            masterDoc.Nodes.push_back(std::move(uvNode));

            MaterialGraphNode sample{};
            sample.ID = 3u;
            sample.Type = "SampleTexture2D";
            sample.Inputs = {
                { "texture", MaterialValueType::Texture2D, std::nullopt, {} },
                MakePin("uv", MaterialValueType::Float2)
            };
            sample.Outputs = {
                { "rgba", MaterialValueType::Float4, std::nullopt, {} },
                { "rgb", MaterialValueType::Float3, std::nullopt, {} },
                { "a", MaterialValueType::Float, std::nullopt, {} }
            };
            masterDoc.Nodes.push_back(std::move(sample));
            masterDoc.Nodes.push_back(MakePBRMaster(4u));
            masterDoc.Connections = {
                { { 1u, "texture" }, { 3u, "texture" }, {} },
                { { 2u, "uv" }, { 3u, "uv" }, {} },
                { { 3u, "rgb" }, { 4u, "BaseColor" }, {} }
            };
        }

        std::string serializedMaster;
        MaterialGraphDiagnostic diag{};
        ok &= Check(MaterialGraph::Serialize(masterDoc, serializedMaster, &diag),
                    "Serialize master with TextureObjectParameter failed: " + diag.Message);
        MaterialGraphDocument reparsedMaster{};
        ok &= Check(MaterialGraph::Parse(serializedMaster, reparsedMaster, &diag),
                    "Parse master with TextureObjectParameter failed: " + diag.Message);

        MaterialInstanceDocument inst = MaterialInstanceCodec::Create("S04Instance", "test://masters/S04Master.kiteasset", 530407ull);
        inst.Identity = 530408ull;
        inst.TextureOverrides["SurfaceTintMap"] = "textures/override_tint.ktx2";

        auto lookup = [&](std::string_view assetPath, UUID) -> MaterialInstanceLoadedAsset {
            MaterialInstanceLoadedAsset loaded{};
            if (assetPath == "test://masters/S04Master.kiteasset") {
                loaded.AssetKind = MaterialInstanceLoadedAsset::Kind::Graph;
                loaded.CanonicalPath = std::string(assetPath);
                loaded.IdentityUUID = 530407ull;
                loaded.Graph = reparsedMaster;
            }
            return loaded;
        };

        ResolvedMaterialInstance resolved{};
        ok &= Check(MaterialInstanceResolver::Resolve(inst, "test://instances/S04Instance.kiteasset", lookup, resolved, &diag),
                    "MaterialInstanceResolver::Resolve failed: " + diag.Message);
        ok &= Check(resolved.Warnings.empty(),
                    "Expected zero warnings for TextureObjectParameter override on MaterialInstance");
        auto ovIt = resolved.EffectiveTextureOverrides.find("SurfaceTintMap");
        ok &= Check(ovIt != resolved.EffectiveTextureOverrides.end() && ovIt->second == "textures/override_tint.ktx2",
                    "Missing resolved TextureObjectParameter override");

        // Compare CompilerKey before/after override: must be identical (zero DXC recompile)
        MaterialHLSLSource srcMaster{};
        MaterialHLSLSource srcEffective{};
        ok &= Check(MaterialGraphHLSL::Lower(masterDoc, srcMaster, &diag) &&
                    MaterialGraphHLSL::Lower(resolved.EffectiveMasterGraph, srcEffective, &diag),
                    "Lower master/effective failed: " + diag.Message);
        ok &= Check(srcMaster.CompilerKey == srcEffective.CompilerKey &&
                    srcMaster.SemanticKey == srcEffective.SemanticKey &&
                    srcEffective.Textures.size() == 1u &&
                    srcEffective.Textures[0].ParameterName == "SurfaceTintMap",
                    "TextureObjectParameter override must not alter CompilerKey or SemanticKey");

        std::cout << (ok ? "[PASS] TestInstanceTextureObjectOverrideNoRecompile\n"
                         : "[FAIL] TestInstanceTextureObjectOverrideNoRecompile\n");
        return ok;
    }

} // namespace

int main() {
    bool ok = true;
    ok &= TestFunctionTextureInputEquivalence();
    ok &= TestTextureObjectSlotDeduplication();
    ok &= TestTextureObjectValidationRejections();
    ok &= TestInstanceTextureObjectOverrideNoRecompile();
    if (!ok) {
        std::cerr << "[FAIL] KiteM53TextureObjectsTests\n";
        return 1;
    }
    std::cout << "[PASS] KiteM53TextureObjectsTests\n";
    return 0;
}
