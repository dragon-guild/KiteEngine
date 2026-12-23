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

#include <Kite/FileSystem.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/MaterialSwitchAndDerivatives.hpp>
#include <Kite/PerspectiveCamera.hpp>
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

    MaterialGraphNode MakeConst3Node(uint64_t id, std::string_view paramName, float r, float g, float b) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "ParameterRef";
        n.Attributes = { { "parameter", std::string(paramName), {} } };
        n.Outputs = { { "value", MaterialValueType::Float3, std::nullopt, {} } };
        return n;
    }

    MaterialGraphDocument BuildQualitySwitchGraph(const std::string& name, bool omitMedium = false) {
        MaterialGraphDocument doc = MaterialGraph::Create(name);
        doc.Nodes.clear();
        doc.SurfaceType = "Opaque";
        doc.Parameters = {
            { "ColorDefault", MaterialValue{ MaterialValueType::Float3, { 0.8f, 0.8f, 0.8f } }, {} },
            { "ColorLow",     MaterialValue{ MaterialValueType::Float3, { 0.9f, 0.1f, 0.1f } }, {} },
            { "ColorMedium",  MaterialValue{ MaterialValueType::Float3, { 0.1f, 0.9f, 0.1f } }, {} },
            { "ColorHigh",    MaterialValue{ MaterialValueType::Float3, { 0.1f, 0.2f, 0.9f } }, {} },
            { "ColorUltra",   MaterialValue{ MaterialValueType::Float3, { 0.9f, 0.8f, 0.1f } }, {} }
        };

        doc.Nodes.push_back(MakeConst3Node(10ull, "ColorDefault", 0.8f, 0.8f, 0.8f));
        doc.Nodes.push_back(MakeConst3Node(11ull, "ColorLow",     0.9f, 0.1f, 0.1f));
        if (!omitMedium) {
            doc.Nodes.push_back(MakeConst3Node(12ull, "ColorMedium", 0.1f, 0.9f, 0.1f));
        }
        doc.Nodes.push_back(MakeConst3Node(13ull, "ColorHigh",    0.1f, 0.2f, 0.9f));
        doc.Nodes.push_back(MakeConst3Node(14ull, "ColorUltra",   0.9f, 0.8f, 0.1f));

        MaterialGraphNode qsw{};
        qsw.ID = 20ull;
        qsw.Type = "QualitySwitch";
        qsw.Properties = { { "activeQuality", std::string("Default"), {} } };
        qsw.Inputs = {
            MakePin("Default", MaterialValueType::Float3),
            { "Low",    MaterialValueType::Float3, std::nullopt, {} },
            { "Medium", MaterialValueType::Float3, std::nullopt, {} },
            { "High",   MaterialValueType::Float3, std::nullopt, {} },
            { "Ultra",  MaterialValueType::Float3, std::nullopt, {} }
        };
        qsw.Outputs = { { "result", MaterialValueType::Float3, std::nullopt, {} } };
        doc.Nodes.push_back(std::move(qsw));

        MaterialGraphNode out = MakePBRMaster(1ull);
        SetDefault(out, "BaseColor", MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f } });
        SetDefault(out, "Roughness", MaterialValue{ MaterialValueType::Float, { 1.0f } });
        doc.Nodes.push_back(std::move(out));

        Connect(doc, 20ull, "Default", 10ull, "value");
        Connect(doc, 20ull, "Low",     11ull, "value");
        if (!omitMedium) {
            Connect(doc, 20ull, "Medium", 12ull, "value");
        }
        Connect(doc, 20ull, "High",    13ull, "value");
        Connect(doc, 20ull, "Ultra",   14ull, "value");
        Connect(doc, 1ull,  "Emission", 20ull, "result");
        return doc;
    }

    MaterialGraphDocument BuildShadingPathSwitchGraph(const std::string& name, bool rawSampleInForward = false) {
        MaterialGraphDocument doc = MaterialGraph::Create(name);
        doc.Nodes.clear();
        doc.SurfaceType = "Opaque";
        doc.Parameters = {
            { "ForwardCol", MaterialValue{ MaterialValueType::Float3, { 0.90f, 0.20f, 0.15f } }, {} },
            { "VisCol",     MaterialValue{ MaterialValueType::Float3, { 0.15f, 0.75f, 0.90f } }, {} },
            { "DefaultCol", MaterialValue{ MaterialValueType::Float3, { 0.40f, 0.40f, 0.40f } }, {} }
        };

        doc.Nodes.push_back(MakeConst3Node(10ull, "DefaultCol", 0.40f, 0.40f, 0.40f));
        doc.Nodes.push_back(MakeConst3Node(12ull, "VisCol",     0.15f, 0.75f, 0.90f));

        if (rawSampleInForward) {
            MaterialGraphNode texObj{};
            texObj.ID = 15ull;
            texObj.Type = "TextureObject";
            texObj.Properties = {
                { "textureType", std::string("Texture2D"), {} },
                { "texturePath", std::string("textures/dummy.png"), {} },
                { "colorSpace",  std::string("Linear"), {} },
                { "sampler",     std::string("LinearRepeat"), {} },
                { "fallback",    std::string("White"), {} }
            };
            texObj.Outputs = { { "texture", MaterialValueType::Texture2D, std::nullopt, {} } };
            doc.Nodes.push_back(std::move(texObj));

            MaterialGraphNode custom{};
            custom.ID = 11ull;
            custom.Type = "CustomHLSL";
            custom.Properties = { { "code", std::string("return tex.Sample(tex_Sampler, float2(0.5, 0.5)).rgb;"), {} } };
            custom.Inputs = { { "tex", MaterialValueType::Texture2D, std::nullopt, {} } };
            custom.Outputs = { { "result", MaterialValueType::Float3, std::nullopt, {} } };
            doc.Nodes.push_back(std::move(custom));
            Connect(doc, 11ull, "tex", 15ull, "texture");
        } else {
            doc.Nodes.push_back(MakeConst3Node(11ull, "ForwardCol", 0.90f, 0.20f, 0.15f));
        }

        MaterialGraphNode sps{};
        sps.ID = 20ull;
        sps.Type = "ShadingPathSwitch";
        sps.Properties = { { "activeShadingPath", std::string("Default"), {} } };
        sps.Inputs = {
            MakePin("Default", MaterialValueType::Float3),
            { "Forward",    MaterialValueType::Float3, std::nullopt, {} },
            { "Visibility", MaterialValueType::Float3, std::nullopt, {} },
            { "Decal",      MaterialValueType::Float3, std::nullopt, {} },
            { "Preview",    MaterialValueType::Float3, std::nullopt, {} }
        };
        sps.Outputs = { { "result", MaterialValueType::Float3, std::nullopt, {} } };
        doc.Nodes.push_back(std::move(sps));

        MaterialGraphNode out = MakePBRMaster(1ull);
        SetDefault(out, "BaseColor", MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f } });
        SetDefault(out, "Roughness", MaterialValue{ MaterialValueType::Float, { 1.0f } });
        doc.Nodes.push_back(std::move(out));

        Connect(doc, 20ull, "Default",    10ull, "value");
        Connect(doc, 20ull, "Forward",    11ull, rawSampleInForward ? "result" : "value");
        Connect(doc, 20ull, "Visibility", 12ull, "value");
        Connect(doc, 1ull,  "Emission",   20ull, "result");
        return doc;
    }

    // Smooth analytic field f(u, v) = (u * 0.6 + 0.25 * sin(u * pi), v * 0.6 + 0.25 * cos(v * pi), u * v * 0.5)
    // Emission = abs(DDX(f)) * scale + abs(DDY(f)) * scale
    MaterialGraphDocument BuildAnalyticDerivativeGraph(const std::string& name, bool includeDerivatives, float scale = 20.0f) {
        MaterialGraphDocument doc = MaterialGraph::Create(name);
        doc.Nodes.clear();
        doc.SurfaceType = "Opaque";

        MaterialGraphNode out = MakePBRMaster(1ull);
        SetDefault(out, "BaseColor", MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f } });
        SetDefault(out, "Roughness", MaterialValue{ MaterialValueType::Float, { 1.0f } });
        doc.Nodes.push_back(std::move(out));

        // UV -> Split -> (u, v)
        MaterialGraphNode uvNode{};
        uvNode.ID = 10ull;
        uvNode.Type = "InputUV";
        uvNode.Outputs = { { "uv", MaterialValueType::Float2, std::nullopt, {} } };
        doc.Nodes.push_back(std::move(uvNode));

        MaterialGraphNode splitNode{};
        splitNode.ID = 11ull;
        splitNode.Type = "Split";
        splitNode.Inputs = { MakePin("in", MaterialValueType::Float2) };
        splitNode.Outputs = {
            { "r", MaterialValueType::Float, std::nullopt, {} },
            { "g", MaterialValueType::Float, std::nullopt, {} }
        };
        doc.Nodes.push_back(std::move(splitNode));
        Connect(doc, 11ull, "in", 10ull, "uv");

        auto makeUnary = [](uint64_t id, std::string type, float scalarB = 1.0f) {
            MaterialGraphNode n{};
            n.ID = id;
            n.Type = std::move(type);
            if (n.Type == "Sin" || n.Type == "Cos") {
                n.Inputs = { MakePin("x", MaterialValueType::Float) };
            } else {
                auto a = MakePin("a", MaterialValueType::Float);
                auto b = MakePin("b", MaterialValueType::Float);
                b.Default = MaterialValue{ MaterialValueType::Float, { scalarB } };
                n.Inputs = { a, b };
            }
            n.Outputs = { { "result", MaterialValueType::Float, std::nullopt, {} } };
            return n;
        };

        // fx = u * 0.6 + sin(u * pi) * 0.25
        doc.Nodes.push_back(makeUnary(20ull, "Multiply", 3.14159265f));
        doc.Nodes.push_back(makeUnary(21ull, "Sin"));
        doc.Nodes.push_back(makeUnary(22ull, "Multiply", 0.25f));
        doc.Nodes.push_back(makeUnary(23ull, "Multiply", 0.60f));
        doc.Nodes.push_back(makeUnary(24ull, "Add"));
        Connect(doc, 20ull, "a", 11ull, "r");
        Connect(doc, 21ull, "x", 20ull, "result");
        Connect(doc, 22ull, "a", 21ull, "result");
        Connect(doc, 23ull, "a", 11ull, "r");
        Connect(doc, 24ull, "a", 23ull, "result");
        Connect(doc, 24ull, "b", 22ull, "result");

        // fy = v * 0.6 + cos(v * pi) * 0.25
        doc.Nodes.push_back(makeUnary(30ull, "Multiply", 3.14159265f));
        doc.Nodes.push_back(makeUnary(31ull, "Cos"));
        doc.Nodes.push_back(makeUnary(32ull, "Multiply", 0.25f));
        doc.Nodes.push_back(makeUnary(33ull, "Multiply", 0.60f));
        doc.Nodes.push_back(makeUnary(34ull, "Add"));
        Connect(doc, 30ull, "a", 11ull, "g");
        Connect(doc, 31ull, "x", 30ull, "result");
        Connect(doc, 32ull, "a", 31ull, "result");
        Connect(doc, 33ull, "a", 11ull, "g");
        Connect(doc, 34ull, "a", 33ull, "result");
        Connect(doc, 34ull, "b", 32ull, "result");

        // fz = u * v * 0.5
        doc.Nodes.push_back(makeUnary(40ull, "Multiply"));
        doc.Nodes.push_back(makeUnary(41ull, "Multiply", 0.5f));
        Connect(doc, 40ull, "a", 11ull, "r");
        Connect(doc, 40ull, "b", 11ull, "g");
        Connect(doc, 41ull, "a", 40ull, "result");

        MaterialGraphNode comb{};
        comb.ID = 50ull;
        comb.Type = "Combine";
        auto combA = MakePin("a", MaterialValueType::Float);
        combA.Default = MaterialValue{ MaterialValueType::Float, { 1.0f } };
        comb.Inputs = {
            MakePin("r", MaterialValueType::Float),
            MakePin("g", MaterialValueType::Float),
            MakePin("b", MaterialValueType::Float),
            combA
        };
        comb.Outputs = {
            { "rgba", MaterialValueType::Float4, std::nullopt, {} },
            { "rgb",  MaterialValueType::Float3, std::nullopt, {} },
            { "rg",   MaterialValueType::Float2, std::nullopt, {} }
        };
        doc.Nodes.push_back(std::move(comb));
        Connect(doc, 50ull, "r", 24ull, "result");
        Connect(doc, 50ull, "g", 34ull, "result");
        Connect(doc, 50ull, "b", 41ull, "result");

        if (!includeDerivatives) {
            // Identical smooth upstream graph, directly wired without DDX/DDY for cost baseline
            Connect(doc, 1ull, "Emission", 50ull, "rgb");
            return doc;
        }

        auto makeDeriv = [](uint64_t id, std::string type) {
            MaterialGraphNode n{};
            n.ID = id;
            n.Type = std::move(type);
            n.Inputs = { MakePin("value", MaterialValueType::Float3) };
            n.Outputs = { { "result", MaterialValueType::Float3, std::nullopt, {} } };
            return n;
        };
        auto makeVec3Op = [](uint64_t id, std::string type, float scaleVal = 1.0f) {
            MaterialGraphNode n{};
            n.ID = id;
            n.Type = std::move(type);
            if (n.Type == "Abs") {
                n.Inputs = { MakePin("x", MaterialValueType::Float3) };
            } else {
                auto a = MakePin("a", MaterialValueType::Float3);
                auto b = MakePin("b", MaterialValueType::Float3);
                b.Default = MaterialValue{ MaterialValueType::Float3, { scaleVal, scaleVal, scaleVal } };
                n.Inputs = { a, b };
            }
            n.Outputs = { { "result", MaterialValueType::Float3, std::nullopt, {} } };
            return n;
        };

        doc.Nodes.push_back(makeDeriv(60ull, "DDX"));
        doc.Nodes.push_back(makeDeriv(61ull, "DDY"));
        doc.Nodes.push_back(makeVec3Op(62ull, "Abs"));
        doc.Nodes.push_back(makeVec3Op(63ull, "Abs"));
        doc.Nodes.push_back(makeVec3Op(64ull, "Add"));
        doc.Nodes.push_back(makeVec3Op(65ull, "Multiply", scale));

        Connect(doc, 60ull, "value", 50ull, "rgb");
        Connect(doc, 61ull, "value", 50ull, "rgb");
        Connect(doc, 62ull, "x",     60ull, "result");
        Connect(doc, 63ull, "x",     61ull, "result");
        Connect(doc, 64ull, "a",     62ull, "result");
        Connect(doc, 64ull, "b",     63ull, "result");
        Connect(doc, 65ull, "a",     64ull, "result");
        Connect(doc, 1ull,  "Emission", 65ull, "result");
        return doc;
    }

    bool TestCpuSwitchesAndDerivatives() {
        bool ok = true;
        const auto& builtins = MaterialNodeRegistry::Builtins();
        ok &= Check(builtins.Find("QualitySwitch") != nullptr, "QualitySwitch must be registered");
        ok &= Check(builtins.Find("ShadingPathSwitch") != nullptr, "ShadingPathSwitch must be registered");
        ok &= Check(builtins.Find("DDX") != nullptr, "DDX must be registered");
        ok &= Check(builtins.Find("DDY") != nullptr, "DDY must be registered");

        // 1. QualitySwitch IR pruning & tier fallback
        {
            const MaterialGraphDocument doc = BuildQualitySwitchGraph("QSwitchTest", true); // Medium omitted -> fallback Default
            auto checkTier = [&](std::string_view overrideTier, std::string_view expectedParam) {
                const MaterialGraphDocument overridden = MaterialGraph::ApplyQualityOverride(doc, overrideTier);
                MaterialGraphIR ir{};
                MaterialGraphDiagnostic diag{};
                const bool validOk = MaterialGraph::Validate(overridden, ir, &diag);
                if (!Check(validOk,
                           "QualitySwitch validation failed for tier " + std::string(overrideTier) + ": " + diag.Message)) {
                    ok = false;
                    return;
                }
                ok &= Check(ir.Parameters.size() == 1u && ir.Parameters[0].Name == expectedParam,
                            "Tier " + std::string(overrideTier) + " expected pruned parameter '" +
                            std::string(expectedParam) + "'");
            };
            checkTier("Low",     "ColorLow");
            checkTier("Medium",  "ColorDefault"); // Unconnected Medium falls back cleanly to Default
            checkTier("High",    "ColorHigh");
            checkTier("Ultra",   "ColorUltra");
            checkTier("Default", "ColorDefault");
        }

        // 2. QualitySwitch with Texture2D object pins (inactive texture pruned, count stays 1)
        {
            MaterialGraphDocument doc = MaterialGraph::Create("QSwitchTexObj");
            doc.Nodes.clear();
            auto makeTexObj = [](uint64_t id, std::string_view pName, std::string_view path) {
                MaterialGraphNode t{};
                t.ID = id;
                t.Type = "TextureObjectParameter";
                t.Properties = {
                    { "parameterName", std::string(pName), {} },
                    { "textureType",   std::string("Texture2D"), {} },
                    { "texturePath",   std::string(path), {} },
                    { "colorSpace",    std::string("sRGB"), {} },
                    { "sampler",       std::string("LinearRepeat"), {} },
                    { "fallback",      std::string("White"), {} }
                };
                t.Outputs = { { "texture", MaterialValueType::Texture2D, std::nullopt, {} } };
                return t;
            };
            doc.Nodes.push_back(makeTexObj(10ull, "TexDef",  "textures/def.png"));
            doc.Nodes.push_back(makeTexObj(11ull, "TexLow",  "textures/low.png"));
            doc.Nodes.push_back(makeTexObj(12ull, "TexUltra","textures/ultra.png"));

            MaterialGraphNode qsw{};
            qsw.ID = 20ull;
            qsw.Type = "QualitySwitch";
            qsw.Properties = { { "activeQuality", std::string("Default"), {} } };
            qsw.Inputs = {
                { "Default", MaterialValueType::Texture2D, std::nullopt, {} },
                { "Low",     MaterialValueType::Texture2D, std::nullopt, {} },
                { "Medium",  MaterialValueType::Texture2D, std::nullopt, {} },
                { "High",    MaterialValueType::Texture2D, std::nullopt, {} },
                { "Ultra",   MaterialValueType::Texture2D, std::nullopt, {} }
            };
            qsw.Outputs = { { "result", MaterialValueType::Texture2D, std::nullopt, {} } };
            doc.Nodes.push_back(std::move(qsw));

            MaterialGraphNode smp{};
            smp.ID = 30ull;
            smp.Type = "SampleTexture2D";
            smp.Inputs = {
                { "texture", MaterialValueType::Texture2D, std::nullopt, {} },
                MakePin("uv", MaterialValueType::Float2)
            };
            smp.Outputs = {
                { "rgba", MaterialValueType::Float4, std::nullopt, {} },
                { "rgb",  MaterialValueType::Float3, std::nullopt, {} },
                { "a",    MaterialValueType::Float,  std::nullopt, {} }
            };
            doc.Nodes.push_back(std::move(smp));
            doc.Nodes.push_back(MakePBRMaster(1ull));
            Connect(doc, 20ull, "Default", 10ull, "texture");
            Connect(doc, 20ull, "Low",     11ull, "texture");
            Connect(doc, 20ull, "Ultra",   12ull, "texture");
            Connect(doc, 30ull, "texture", 20ull, "result");
            Connect(doc, 1ull,  "BaseColor", 30ull, "rgb");

            const MaterialGraphDocument ultraDoc = MaterialGraph::ApplyQualityOverride(doc, "Ultra");
            MaterialHLSLSource hlsl{};
            MaterialGraphDiagnostic diag{};
            const bool lowerOk = MaterialGraphHLSL::LowerBindless(ultraDoc, hlsl, nullptr, &diag);
            ok &= Check(lowerOk, "TextureObject QualitySwitch lowering failed: " + diag.Message);
            ok &= Check(hlsl.Textures.size() == 1u && hlsl.Textures[0].Path == "textures/ultra.png",
                        "QualitySwitch(Ultra) must bind only textures/ultra.png (slot count = 1)");
        }

        // 3. ShadingPathSwitch automatic route routing (including raw .Sample on Forward only)
        {
            const MaterialGraphDocument doc = BuildShadingPathSwitchGraph("PathSwitchRawFwd", true);
            MaterialGraphBindlessEligibility visElig{};
            MaterialHLSLSource fwdSrc{}, visSrc{};
            MaterialGraphDiagnostic diag{};
            const bool fwdOk = MaterialGraphHLSL::LowerBindless(doc, fwdSrc, nullptr, &diag);
            ok &= Check(fwdOk && fwdSrc.Textures.size() == 1u,
                        "Forward route must select CustomHLSL branch with texture binding: " + diag.Message);
            const bool eligCallOk = MaterialGraphHLSL::EvaluateBindlessComputeEligibility(doc, visElig, &diag);
            ok &= Check(eligCallOk && visElig.Eligible,
                        "ShadingPathSwitch must allow VisBuffer compute when raw .Sample is only on Forward branch: " + visElig.Reason);
            const bool visLowerOk = MaterialGraphHLSL::LowerBindlessCompute(doc, visSrc, nullptr, &diag);
            ok &= Check(visLowerOk &&
                        visSrc.Textures.empty() && visSrc.Parameters.size() == 1u && visSrc.Parameters[0].Name == "VisCol",
                        "VisBuffer compute route must prune Forward branch and select VisCol: " + diag.Message);
        }

        // 4. DDX / DDY lowering + DXC DXIL/SPIR-V compile + non-derivative baseline parity
        {
            const MaterialGraphDocument derivDoc = BuildAnalyticDerivativeGraph("DerivTest", true);
            const MaterialGraphDocument baseDoc  = BuildAnalyticDerivativeGraph("BaseTest", false);

            MaterialHLSLSource derivFwd{}, derivVis{}, baseVis{};
            MaterialGraphDiagnostic diag{};
            const bool dFwdOk = MaterialGraphHLSL::LowerBindless(derivDoc, derivFwd, nullptr, &diag);
            ok &= Check(dFwdOk, "LowerBindless DDX/DDY failed: " + diag.Message);
            ok &= Check(derivFwd.SurfaceFunction.find("ddx(") != std::string::npos &&
                        derivFwd.SurfaceFunction.find("ddy(") != std::string::npos,
                        "Forward DDX/DDY must emit native HLSL ddx()/ddy()");

            const bool dVisOk = MaterialGraphHLSL::LowerBindlessCompute(derivDoc, derivVis, nullptr, &diag);
            ok &= Check(dVisOk, "LowerBindlessCompute DDX/DDY failed: " + diag.Message);
            ok &= Check(derivVis.UsesComputeDerivatives &&
                        derivVis.ComputeDerivativeNodeCount == 2u &&
                        derivVis.ComputeDerivativeAncestorEvalCount > 0u,
                        "VisBuffer compute DDX/DDY must report compute derivative metrics");
            ok &= Check(derivVis.SurfaceFunction.find("mg_sv_uv") != std::string::npos,
                        "VisBuffer compute DDX/DDY must emit neighbor-difference block");

            const bool bVisOk = MaterialGraphHLSL::LowerBindlessCompute(baseDoc, baseVis, nullptr, &diag);
            ok &= Check(bVisOk, "LowerBindlessCompute baseline failed: " + diag.Message);
            ok &= Check(!baseVis.UsesComputeDerivatives &&
                        baseVis.ComputeDerivativeNodeCount == 0u &&
                        baseVis.ComputeDerivativeAncestorEvalCount == 0u &&
                        baseVis.SurfaceFunction.find("mg_sv_uv") == std::string::npos,
                        "Baseline graph without DDX/DDY must emit zero compute derivative overhead");

            for (const auto& [format, target] : std::array<std::pair<RHI::RHIShaderFormat, RHI::RHIType>, 2>{
                    std::pair{ RHI::RHIShaderFormat::DXIL,  RHI::RHIType::Direct3D12 },
                    std::pair{ RHI::RHIShaderFormat::SPIRV, RHI::RHIType::Vulkan } }) {
                CompiledMaterialGraphProgram prog{};
                const bool compOk = MaterialGraphProgram::Compile(derivDoc, format, prog, &diag,
                                MaterialNodeRegistry::Builtins(), MaterialHLSLRegistry::Builtins(),
                                MaterialGraphCompilerBackend::DXC, target);
                ok &= Check(compOk &&
                            prog.Fragment.IsValid() &&
                            prog.BindlessFragment.IsValid() &&
                            prog.VisMaterialEvalCS.IsValid(),
                            std::string("DXC compile failed for DDX/DDY graph (") +
                            (target == RHI::RHIType::Vulkan ? "SPIR-V" : "DXIL") + "): " + diag.Message);

                // Cutout graph exercises VisBufferRasterCutoutGraph.hlsl pixel shader compile with DDX/DDY
                MaterialGraphDocument cutoutDeriv = derivDoc;
                cutoutDeriv.SurfaceType = "Cutout";
                cutoutDeriv.BlendMode = "Masked";
                CompiledMaterialGraphProgram cutoutProg{};
                const bool cutCompOk = MaterialGraphProgram::Compile(cutoutDeriv, format, cutoutProg, &diag,
                                MaterialNodeRegistry::Builtins(), MaterialHLSLRegistry::Builtins(),
                                MaterialGraphCompilerBackend::DXC, target);
                ok &= Check(cutCompOk &&
                            cutoutProg.VisCutoutGraphPS.IsValid() &&
                            cutoutProg.VisMaterialEvalCS.IsValid(),
                            std::string("DXC Cutout compile failed for DDX/DDY graph: ") + diag.Message);
            }
        }

        // 5. DDX/DDY rejected cleanly if feeding WorldPositionOffset (vertex stage)
        {
            MaterialGraphDocument wpoDeriv = MaterialGraph::Create("WPODerivInvalid");
            wpoDeriv.Nodes.clear();
            MaterialGraphNode uv{};
            uv.ID = 10ull; uv.Type = "InputUV";
            uv.Outputs = { { "uv", MaterialValueType::Float2, std::nullopt, {} } };
            wpoDeriv.Nodes.push_back(std::move(uv));
            MaterialGraphNode ddx{};
            ddx.ID = 11ull; ddx.Type = "DDX";
            ddx.Inputs = { MakePin("value", MaterialValueType::Float2) };
            ddx.Outputs = { { "result", MaterialValueType::Float2, std::nullopt, {} } };
            wpoDeriv.Nodes.push_back(std::move(ddx));
            MaterialGraphNode comb{};
            comb.ID = 12ull; comb.Type = "Combine";
            comb.Inputs = { MakePin("r", MaterialValueType::Float), MakePin("g", MaterialValueType::Float), MakePin("b", MaterialValueType::Float), MakePin("a", MaterialValueType::Float) };
            comb.Outputs = { { "rgba", MaterialValueType::Float4, std::nullopt, {} }, { "rgb", MaterialValueType::Float3, std::nullopt, {} }, { "rg", MaterialValueType::Float2, std::nullopt, {} } };
            wpoDeriv.Nodes.push_back(std::move(comb));
            MaterialGraphNode spl{};
            spl.ID = 13ull; spl.Type = "Split";
            spl.Inputs = { MakePin("in", MaterialValueType::Float2) };
            spl.Outputs = { { "r", MaterialValueType::Float, std::nullopt, {} }, { "g", MaterialValueType::Float, std::nullopt, {} } };
            wpoDeriv.Nodes.push_back(std::move(spl));
            wpoDeriv.Nodes.push_back(MakePBRMaster(1ull));
            Connect(wpoDeriv, 11ull, "value", 10ull, "uv");
            Connect(wpoDeriv, 13ull, "in",    11ull, "result");
            Connect(wpoDeriv, 12ull, "r",     13ull, "r");
            Connect(wpoDeriv, 1ull,  "WorldPositionOffset", 12ull, "rgb");

            MaterialHLSLSource dummy{};
            MaterialGraphDiagnostic err{};
            ok &= Check(!MaterialGraphHLSL::LowerBindless(wpoDeriv, dummy, nullptr, &err),
                        "DDX feeding WorldPositionOffset must be rejected");
        }

        if (RHI::RHIShaderCompiler::Get().IsInitialized()) {
            RHI::RHIShaderCompiler::Get().Shutdown();
        }
        std::cout << (ok ? "[PASS] TestCpuSwitchesAndDerivatives\n" : "[FAIL] TestCpuSwitchesAndDerivatives\n");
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
        rbDesc.DebugName = "SwitchesDerivativesReadback";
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

    bool TestGpuBackendSwitchesAndDerivatives(RHI::RHIType backend, const char* label) {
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
            std::filesystem::temp_directory_path() / ("KiteSwitchesDerivatives_" + std::string(label));
        std::error_code ec;
        std::filesystem::remove_all(tempAssetRoot, ec);
        std::filesystem::create_directories(tempAssetRoot / "Materials", ec);
        ScopedAssetDir assetScope(tempAssetRoot);

        {
            auto cubeMesh = RHI::RHIMesh::CreateCube(4.0f);
            constexpr uint32_t kW = 128u, kH = 128u;
            RHI::RHITexture colorTex, depthTex;
            auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S08Col");
            colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::CopySource | RHI::RHITextureUsage::ShaderResource;
            auto depDesc = RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S08Dep");
            ok &= Check(colorTex.Init(colDesc) && depthTex.Init(depDesc), std::string(label) + ": RT init failed");

            PerspectiveCamera cam;
            cam.SetPosition({ 0.0f, 0.0f, 4.0f });
            cam.SetPerspective(50.0f, 1.0f, 0.1f, 50.0f);

            auto writeGraph = [&](const MaterialGraphDocument& doc, const std::string& relPath) -> bool {
                std::string yaml;
                MaterialGraphDiagnostic d{};
                if (!MaterialGraph::Serialize(doc, yaml, &d)) return false;
                return WriteTextFile(tempAssetRoot / relPath, yaml);
            };

            const std::string qRel = "Materials/QSwitch.kiteasset";
            const std::string sRel = "Materials/PathSwitch.kiteasset";
            const std::string dRel = "Materials/AnalyticDeriv.kiteasset";
            const std::string bRel = "Materials/AnalyticBaseline.kiteasset";

            const MaterialGraphDocument dDoc = BuildAnalyticDerivativeGraph("AnalyticDeriv", true, 20.0f);
            const MaterialGraphDocument bDoc = BuildAnalyticDerivativeGraph("AnalyticBaseline", false, 20.0f);
            MaterialHLSLSource derivVisInfo{}, baseVisInfo{};
            ok &= Check(MaterialGraphHLSL::LowerBindlessCompute(dDoc, derivVisInfo) &&
                        MaterialGraphHLSL::LowerBindlessCompute(bDoc, baseVisInfo),
                        std::string(label) + ": LowerBindlessCompute info failed");

            ok &= Check(writeGraph(BuildQualitySwitchGraph("QSwitch"), qRel) &&
                        writeGraph(BuildShadingPathSwitchGraph("PathSwitch", false), sRel) &&
                        writeGraph(dDoc, dRel) &&
                        writeGraph(bDoc, bRel),
                        std::string(label) + ": Serialize material fixtures failed");

            uint64_t frameIdx = 1ull;
            auto renderMaterial = [&](const std::string& matRel,
                                      uint32_t entityId,
                                      GeometryVisibilityMode route,
                                      RenderQualityPreset preset,
                                      RenderQualityPreset customMaterialQuality,
                                      uint64_t viewKey,
                                      std::vector<uint8_t>& outImg,
                                      double* outMs = nullptr) -> bool {
                RenderWorld world;
                RenderMeshRecord meshRec{};
                meshRec.NativeMesh = cubeMesh;
                meshRec.NativeView = cubeMesh->CaptureView();
                RenderMeshInstance inst{};
                inst.EntityID = entityId;
                inst.StableUUID = static_cast<uint64_t>(entityId);
                inst.WorldTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -1.0f));
                inst.PrevWorldTransform = inst.WorldTransform;
                RenderMaterialRecord matRec{};
                matRec.MaterialPath = matRel;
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
                req.Settings.QualityPreset = preset;
                req.Settings.MaterialQualityOverride = customMaterialQuality;
                req.Settings.GeometryRouteMode = route;
                req.Settings.EnableBindlessMaterials = true;
                req.ColorTarget = &colorTex;
                req.DepthTarget = &depthTex;
                req.CameraCut = true;
                req.ViewInstanceKey = viewKey;
                req.ProfilerFrameIndex = frameIdx++;

                const auto t0 = std::chrono::steady_clock::now();
                const auto res = svc.RenderView(world, req);
                const auto t1 = std::chrono::steady_clock::now();
                if (outMs) {
                    *outMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
                }
                if (!res.Success) return false;
                return ReadbackRGBA8Image(device, colorTex, outImg);
            };

            // 1. QualitySwitch across Low, Medium, High, Ultra, and Custom -> Low on VisBuffer & Forward
            struct QualityExpectation {
                RenderQualityPreset Preset;
                RenderQualityPreset CustomOverride;
                std::array<uint8_t, 3> ExpectedRGB;
                const char* Name;
            };
            const std::array<QualityExpectation, 5> qCases{{
                { RenderQualityPreset::Low,    RenderQualityPreset::High, {{ 230,  26,  26 }}, "Low" },
                { RenderQualityPreset::Medium, RenderQualityPreset::High, {{  26, 230,  26 }}, "Medium" },
                { RenderQualityPreset::High,   RenderQualityPreset::High, {{  26,  51, 230 }}, "High" },
                { RenderQualityPreset::Ultra,  RenderQualityPreset::High, {{ 230, 204,  26 }}, "Ultra" },
                { RenderQualityPreset::Custom, RenderQualityPreset::Low,  {{ 230,  26,  26 }}, "Custom(Low)" }
            }};
            for (const auto route : { GeometryVisibilityMode::CPUForward, GeometryVisibilityMode::VisibilityIndexed }) {
                for (const auto& qc : qCases) {
                    std::vector<uint8_t> img;
                    ok &= Check(renderMaterial(qRel, 530801u, route, qc.Preset, qc.CustomOverride,
                                               0x530800ull + static_cast<uint64_t>(route) * 16ull + static_cast<uint64_t>(qc.Preset), img),
                                std::string(label) + " QualitySwitch render failed (" + qc.Name + ")");
                    if (!img.empty()) {
                        const size_t c = (static_cast<size_t>(kH / 2u) * kW + (kW / 2u)) * 4u;
                        const int dr = std::abs(static_cast<int>(img[c + 0]) - static_cast<int>(qc.ExpectedRGB[0]));
                        const int dg = std::abs(static_cast<int>(img[c + 1]) - static_cast<int>(qc.ExpectedRGB[1]));
                        const int db = std::abs(static_cast<int>(img[c + 2]) - static_cast<int>(qc.ExpectedRGB[2]));
                        ok &= Check(dr <= 4 && dg <= 4 && db <= 4,
                                    std::string(label) + " QualitySwitch(" + qc.Name + ") mismatch: got (" +
                                    std::to_string(img[c + 0]) + "," + std::to_string(img[c + 1]) + "," + std::to_string(img[c + 2]) + ")");
                    }
                }
            }

            // 2. ShadingPathSwitch Forward vs Visibility differentiation
            {
                std::vector<uint8_t> fwdImg, visImg;
                ok &= Check(renderMaterial(sRel, 530802u, GeometryVisibilityMode::CPUForward,
                                           RenderQualityPreset::High, RenderQualityPreset::High, 0x530830ull, fwdImg) &&
                            renderMaterial(sRel, 530802u, GeometryVisibilityMode::VisibilityIndexed,
                                           RenderQualityPreset::High, RenderQualityPreset::High, 0x530831ull, visImg),
                            std::string(label) + " ShadingPathSwitch render failed");
                if (!fwdImg.empty() && !visImg.empty()) {
                    const size_t c = (static_cast<size_t>(kH / 2u) * kW + (kW / 2u)) * 4u;
                    // Forward: (0.90, 0.20, 0.15) -> ~(230, 51, 38)
                    ok &= Check(fwdImg[c + 0] > 215 && fwdImg[c + 2] < 55,
                                std::string(label) + " ShadingPathSwitch(Forward) mismatch");
                    // Visibility: (0.15, 0.75, 0.90) -> ~(38, 191, 230)
                    ok &= Check(visImg[c + 0] < 55 && visImg[c + 2] > 215,
                                std::string(label) + " ShadingPathSwitch(Visibility) mismatch");
                }
            }

            // 3. DDX/DDY VisBuffer Compute vs Forward Pixel Shader parity on smooth analytic field (<= 1% error)
            {
                std::vector<uint8_t> fwdDerivImg, visDerivImg;
                ok &= Check(renderMaterial(dRel, 530803u, GeometryVisibilityMode::CPUForward,
                                           RenderQualityPreset::High, RenderQualityPreset::High, 0x530840ull, fwdDerivImg) &&
                            renderMaterial(dRel, 530803u, GeometryVisibilityMode::VisibilityIndexed,
                                           RenderQualityPreset::High, RenderQualityPreset::High, 0x530841ull, visDerivImg),
                            std::string(label) + " Analytic DDX/DDY render failed");
                if (!fwdDerivImg.empty() && !visDerivImg.empty()) {
                    double sumAbsErr = 0.0;
                    double maxAbsDiff = 0.0;
                    double sumRefMag = 0.0;
                    size_t sampleCount = 0u;
                    for (uint32_t y = 32u; y < 96u; ++y) {
                        for (uint32_t x = 32u; x < 96u; ++x) {
                            const size_t idx = (static_cast<size_t>(y) * kW + x) * 4u;
                            for (size_t c = 0u; c < 3u; ++c) {
                                const double refVal = static_cast<double>(fwdDerivImg[idx + c]) / 255.0;
                                const double visVal = static_cast<double>(visDerivImg[idx + c]) / 255.0;
                                const double diff = std::abs(visVal - refVal);
                                sumAbsErr += diff;
                                sumRefMag += refVal;
                                maxAbsDiff = (std::max)(maxAbsDiff, diff);
                                ++sampleCount;
                            }
                        }
                    }
                    const double meanAbsErrPct = (sampleCount > 0u) ? (100.0 * sumAbsErr / static_cast<double>(sampleCount)) : 100.0;
                    const double relErrPct = (sumRefMag > 1e-6) ? (100.0 * sumAbsErr / sumRefMag) : 100.0;
                    std::cout << "[PARITY] " << label << " DDX/DDY VisBuffer vs Forward: relErr="
                              << std::fixed << std::setprecision(4) << relErrPct
                              << "% meanAbsErr=" << meanAbsErrPct
                              << "% maxAbsDiff=" << (maxAbsDiff * 100.0) << "%\n";
                    ok &= Check(relErrPct <= 1.0 && meanAbsErrPct <= 1.0,
                                std::string(label) + " DDX/DDY VisBuffer vs Forward error exceeded 1.0%");
                }
            }

            // 4. Compute cost comparison report (warmed up 10 frames each)
            {
                std::vector<uint8_t> scratch;
                double baseTotalMs = 0.0, derivTotalMs = 0.0;
                for (int i = 0; i < 12; ++i) {
                    double ms = 0.0;
                    ok &= Check(renderMaterial(bRel, 530804u, GeometryVisibilityMode::VisibilityIndexed,
                                               RenderQualityPreset::High, RenderQualityPreset::High, 0x530850ull, scratch, &ms),
                                std::string(label) + " baseline timing render failed");
                    if (i >= 2) baseTotalMs += ms;
                }
                for (int i = 0; i < 12; ++i) {
                    double ms = 0.0;
                    ok &= Check(renderMaterial(dRel, 530803u, GeometryVisibilityMode::VisibilityIndexed,
                                               RenderQualityPreset::High, RenderQualityPreset::High, 0x530851ull, scratch, &ms),
                                std::string(label) + " deriv timing render failed");
                    if (i >= 2) derivTotalMs += ms;
                }
                std::cout << "[COST] " << label << " VisBuffer frame avg (no-deriv=" << (baseTotalMs / 10.0)
                          << " ms, with-DDX/DDY=" << (derivTotalMs / 10.0)
                          << " ms, derivNodes=" << derivVisInfo.ComputeDerivativeNodeCount
                          << ", ancestorReEvals=" << derivVisInfo.ComputeDerivativeAncestorEvalCount
                          << ", baselineHasComputeDeriv=" << (baseVisInfo.UsesComputeDerivatives ? 1 : 0) << ")\n";
            }

            ok &= Check(device.WaitIdle(), std::string(label) + ": WaitIdle failed");
            ok &= Check(RHI::GetRHIValidationErrorCount() == errBefore,
                        std::string(label) + ": NRI validation errors observed");
        }

        svc.Shutdown();
        CleanupSubsystems();
        std::filesystem::remove_all(tempAssetRoot, ec);
        std::cout << (ok ? "[PASS] TestGpuBackendSwitchesAndDerivatives(" : "[FAIL] TestGpuBackendSwitchesAndDerivatives(") << label << ")\n";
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
        ok &= Check(TestCpuSwitchesAndDerivatives(), "TestCpuSwitchesAndDerivatives");
    }
    if (runGpu) {
        ok &= Check(TestGpuBackendSwitchesAndDerivatives(RHI::RHIType::Direct3D12, "D3D12"),
                    "TestGpuBackendSwitchesAndDerivatives(D3D12)");
        ok &= Check(TestGpuBackendSwitchesAndDerivatives(RHI::RHIType::Vulkan, "Vulkan"),
                    "TestGpuBackendSwitchesAndDerivatives(Vulkan)");
    }

    if (!ok) {
        std::cerr << "[FAIL] KiteM53SwitchesAndDerivativesTests failed.\n";
        return 1;
    }
    std::cout << "[PASS] All KiteM53SwitchesAndDerivativesTests passed.\n";
    return 0;
}
