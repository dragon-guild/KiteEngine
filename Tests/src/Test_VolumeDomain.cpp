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
#include <Kite/CookGraph.hpp>
#include <Kite/CustomShaderInterface.hpp>
#include <Kite/Entity.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/LocalFogVolumeComponent.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/MaterialSurfaceShader.hpp>
#include <Kite/MaterialVolumeDomain.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectSerializer.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneSerializer.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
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
#include <string>
#include <vector>

namespace {
    using namespace Kite;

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

    bool WriteTextFile(const std::filesystem::path& p, const std::string& text) {
        std::filesystem::create_directories(p.parent_path());
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        return static_cast<bool>(out);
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

    MaterialGraphDocument MakeEmissiveVolumeGraph(const std::string& name,
                                                  const std::array<float, 3>& color = { 0.8f, 0.5f, 0.2f },
                                                  float opacity = 0.6f,
                                                  bool withTime = false) {
        MaterialGraphDocument doc = MaterialGraph::Create(name);
        doc.Domain = "Volume";
        doc.SurfaceType = "Transparent";
        doc.BlendMode = "Translucent";
        EnsureOutputPin(doc, "Opacity", MaterialValueType::Float);
        EnsureOutputPin(doc, "BaseColor", MaterialValueType::Float3);
        EnsureOutputPin(doc, "Emission", MaterialValueType::Float3);

        MaterialGraphNode baseCol{};
        baseCol.ID = 2;
        baseCol.Type = "Constant";
        baseCol.Properties.push_back({ "value", MaterialValue{ MaterialValueType::Float3, { color[0], color[1], color[2] } }, {} });
        baseCol.Outputs.push_back({ "value", MaterialValueType::Float3, std::nullopt });
        doc.Nodes.push_back(std::move(baseCol));

        MaterialGraphNode op{};
        op.ID = 3;
        op.Type = "Constant";
        op.Properties.push_back({ "value", MaterialValue{ MaterialValueType::Float, { opacity } }, {} });
        op.Outputs.push_back({ "value", MaterialValueType::Float, std::nullopt });
        doc.Nodes.push_back(std::move(op));

        doc.Connections.push_back({ { 2, "value" }, { 1, "BaseColor" } });
        doc.Connections.push_back({ { 3, "value" }, { 1, "Opacity" } });

        if (withTime) {
            MaterialGraphNode t{};
            t.ID = 4;
            t.Type = "InputTime";
            t.Outputs.push_back({ "time", MaterialValueType::Float, std::nullopt });
            doc.Nodes.push_back(std::move(t));

            MaterialGraphNode em{};
            em.ID = 5;
            em.Type = "CustomHLSL";
            em.Properties.push_back({ "code", std::string("return float3(a * (0.5 + 0.5 * abs(sin(t))), a * 0.25, a * 0.1);"), {} });
            em.Inputs.push_back({ "a", MaterialValueType::Float, MaterialValue{ MaterialValueType::Float, { 1.0f } }, {} });
            em.Inputs.push_back({ "t", MaterialValueType::Float, MaterialValue{ MaterialValueType::Float, { 0.0f } }, {} });
            em.Outputs.push_back({ "result", MaterialValueType::Float3, std::nullopt });
            doc.Nodes.push_back(std::move(em));

            doc.Connections.push_back({ { 4, "time" }, { 5, "t" } });
            doc.Connections.push_back({ { 5, "result" }, { 1, "Emission" } });
        } else {
            doc.Connections.push_back({ { 2, "value" }, { 1, "Emission" } });
        }
        return doc;
    }

    MaterialGraphDocument MakeNoise3DVolumeGraph(const std::string& name, const std::string& paramName) {
        MaterialGraphDocument doc = MaterialGraph::Create(name);
        doc.Domain = "Volume";
        doc.SurfaceType = "Transparent";
        doc.BlendMode = "Translucent";
        EnsureOutputPin(doc, "Opacity", MaterialValueType::Float);
        EnsureOutputPin(doc, "BaseColor", MaterialValueType::Float3);
        EnsureOutputPin(doc, "Emission", MaterialValueType::Float3);

        MaterialGraphNode texParam{};
        texParam.ID = 2;
        texParam.Type = "TextureObjectParameter";
        texParam.Properties = {
            { "parameterName", paramName, {} },
            { "textureType", std::string("Texture3D"), {} },
            { "texturePath", std::string(""), {} },
            { "colorSpace", std::string("Linear"), {} },
            { "sampler", std::string("LinearClamp"), {} },
            { "fallback", std::string("White"), {} }
        };
        texParam.Outputs.push_back({ "texture", MaterialValueType::Texture3D, std::nullopt, {} });
        doc.Nodes.push_back(std::move(texParam));

        MaterialGraphNode uvw{};
        uvw.ID = 3;
        uvw.Type = "Constant";
        uvw.Properties.push_back({ "value", MaterialValue{ MaterialValueType::Float3, { 0.5f, 0.5f, 0.5f } }, {} });
        uvw.Outputs.push_back({ "value", MaterialValueType::Float3, std::nullopt });
        doc.Nodes.push_back(std::move(uvw));

        MaterialGraphNode samp{};
        samp.ID = 4;
        samp.Type = "SampleTexture3D";
        samp.Properties.push_back({ "colorSpace", std::string("Linear"), {} });
        samp.Properties.push_back({ "sampler", std::string("LinearClamp"), {} });
        samp.Properties.push_back({ "fallback", std::string("White"), {} });
        samp.Inputs.push_back({ "texture", MaterialValueType::Texture3D, std::nullopt, {} });
        samp.Inputs.push_back({ "uvw", MaterialValueType::Float3, MaterialValue{ MaterialValueType::Float3, { 0.5f, 0.5f, 0.5f } }, {} });
        samp.Inputs.push_back({ "mipLevel", MaterialValueType::Float, MaterialValue{ MaterialValueType::Float, { 0.0f } }, {} });
        samp.Outputs.push_back({ "rgba", MaterialValueType::Float4, std::nullopt });
        samp.Outputs.push_back({ "rgb", MaterialValueType::Float3, std::nullopt });
        samp.Outputs.push_back({ "a", MaterialValueType::Float, std::nullopt });
        doc.Nodes.push_back(std::move(samp));

        doc.Connections.push_back({ { 2, "texture" }, { 4, "texture" } });
        doc.Connections.push_back({ { 3, "value" }, { 4, "uvw" } });
        doc.Connections.push_back({ { 4, "rgb" }, { 1, "BaseColor" } });
        doc.Connections.push_back({ { 4, "rgb" }, { 1, "Emission" } });
        doc.Connections.push_back({ { 4, "a" }, { 1, "Opacity" } });
        return doc;
    }

    std::shared_ptr<RHI::RHITexture> CreateSolidNoise3D(RHI::RHIDevice& device,
                                                        const std::array<uint8_t, 4>& rgba) {
        auto tex = std::make_shared<RHI::RHITexture>();
        RHI::RHITextureDesc desc{};
        desc.Width = 4u;
        desc.Height = 4u;
        desc.Depth = 4u;
        desc.MipLevels = 1u;
        desc.Format = RHI::RHITextureFormat::RGBA8_UNORM;
        desc.Usage = RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopyDest;
        desc.DebugName = "VolTestNoise3D";
        if (!tex->Init(desc)) return nullptr;
        std::vector<uint8_t> data(4u * 4u * 4u * 4u);
        for (size_t i = 0; i < 64u; ++i) {
            std::memcpy(data.data() + i * 4u, rgba.data(), 4u);
        }
        if (!tex->UploadVolume3D(data.data(), data.size(), nri::StageBits::ALL)) return nullptr;
        device.GetResources().DefineViewAccess(tex->GetSRV(), nri::AccessBits::SHADER_RESOURCE, nri::Layout::SHADER_RESOURCE);
        return tex;
    }

    RHI::RHIResourceLayout FromNRILayout(nri::Layout layout) {
        switch (layout) {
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

    bool ReadbackAllRGBA8(RHI::RHIDevice& device,
                          RHI::RHITexture& tex,
                          uint32_t& outW,
                          uint32_t& outH,
                          std::vector<uint8_t>& outRGBA) {
        outW = tex.GetWidth();
        outH = tex.GetHeight();
        const uint32_t rowPitch = ((outW * 4u) + 255u) & ~255u;
        const uint64_t bufSize = static_cast<uint64_t>(rowPitch) * outH;
        RHI::RHIBuffer rb{};
        RHI::RHIBufferDesc rbDesc{};
        rbDesc.Size = bufSize;
        rbDesc.Usage = RHI::RHIBufferUsage::None;
        rbDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
        rbDesc.DebugName = "VolReadbackRB";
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
        region.width = static_cast<nri::Dim_t>(outW);
        region.height = static_cast<nri::Dim_t>(outH);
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
        outRGBA.resize(static_cast<size_t>(outW) * outH * 4u);
        for (uint32_t y = 0; y < outH; ++y) {
            std::memcpy(outRGBA.data() + static_cast<size_t>(y) * outW * 4u,
                        src + static_cast<size_t>(y) * rowPitch,
                        static_cast<size_t>(outW) * 4u);
        }
        rb.Unmap();
        return true;
    }

    float PixelLuma(const std::vector<uint8_t>& rgba, uint32_t w, uint32_t x, uint32_t y) {
        const size_t idx = (static_cast<size_t>(y) * w + x) * 4u;
        const float r = rgba[idx + 0] / 255.0f;
        const float g = rgba[idx + 1] / 255.0f;
        const float b = rgba[idx + 2] / 255.0f;
        return 0.2126f * r + 0.7152f * g + 0.0722f * b;
    }

    bool RunCpuTests() {
        bool ok = true;

        // 1. ValidateVolumeMaterialGraph: valid, domain mismatch, illegal output, illegal node, >16 textures
        {
            MaterialGraphDiagnostic diag{};
            const auto basic = MakeEmissiveVolumeGraph("BasicVol", { 0.8f, 0.5f, 0.2f }, 0.6f, true);
            ok &= Check(ValidateVolumeMaterialGraph(basic, &diag),
                        "Basic Volume graph must validate: " + diag.Message);
            ok &= Check(IsVolumeMaterialTimeVarying(basic),
                        "Volume graph with InputTime must be time-varying");

            MaterialGraphDocument wrongDomain = MaterialGraph::Create("WrongDomain");
            wrongDomain.Domain = "Surface";
            diag = {};
            ok &= Check(!ValidateVolumeMaterialGraph(wrongDomain, &diag) && diag.Code == "MG_DOMAIN_MISMATCH",
                        "Surface graph must fail ValidateVolumeMaterialGraph with MG_DOMAIN_MISMATCH");

            MaterialGraphDocument badPin = MaterialGraph::Create("BadVolPin");
            badPin.Domain = "Volume";
            EnsureOutputPin(badPin, "WorldPositionOffset", MaterialValueType::Float3);
            MaterialGraphNode c{};
            c.ID = 2;
            c.Type = "Constant";
            c.Properties.push_back({ "value", MaterialValue{ MaterialValueType::Float3, { 1, 0, 0 } }, {} });
            c.Outputs.push_back({ "value", MaterialValueType::Float3, std::nullopt });
            badPin.Nodes.push_back(c);
            badPin.Connections.push_back({ { 2, "value" }, { 1, "WorldPositionOffset" } });
            diag = {};
            ok &= Check(!ValidateVolumeMaterialGraph(badPin, &diag) && diag.Code == "MG_DOMAIN_ILLEGAL_OUTPUT",
                        "Volume graph writing WorldPositionOffset must fail with MG_DOMAIN_ILLEGAL_OUTPUT");

            MaterialGraphDocument badNode = MaterialGraph::Create("BadVolNode");
            badNode.Domain = "Volume";
            MaterialGraphNode vc{};
            vc.ID = 2;
            vc.Type = "VertexColor";
            vc.Outputs.push_back({ "rgb", MaterialValueType::Float3, std::nullopt });
            badNode.Nodes.push_back(vc);
            badNode.Connections.push_back({ { 2, "rgb" }, { 1, "BaseColor" } });
            diag = {};
            ok &= Check(!ValidateVolumeMaterialGraph(badNode, &diag) && diag.Code == "MG_DOMAIN_ILLEGAL_NODE",
                        "Volume graph using VertexColor must fail with MG_DOMAIN_ILLEGAL_NODE");

            diag = {};
            MaterialGraphDocument tooManyTex = MaterialGraph::Create("TooManyVolTex");
            tooManyTex.Domain = "Volume";
            uint64_t prevId = 0u;
            std::string prevPin = "rgb";
            for (uint32_t i = 0; i < 17u; ++i) {
                const uint64_t texId = 10u + i;
                MaterialGraphNode t{};
                t.ID = texId;
                t.Type = "SampleTexture2D";
                t.Properties.push_back({ "texturePath", "textures/v" + std::to_string(i) + ".png", {} });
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
            ok &= Check(!ValidateVolumeMaterialGraph(tooManyTex, &diag) && diag.Code == "MG_VOLUME_TEXTURE_BUDGET",
                        "Volume graph with 17 textures must fail with MG_VOLUME_TEXTURE_BUDGET (got code='" + diag.Code + "')");
        }

        // 2. Dual DXIL & SPIR-V compile + zero Vulkan collisions + <= 64 root DWORDs
        {
            const std::filesystem::path shaderDir = std::filesystem::path(KITE_SOURCE_DIR) / "Engine" / "Resources" / "Shaders";
            RHI::RHIShaderLibrary::Get().SetShaderRootDirectory(shaderDir.string());
            ok &= Check(RHI::RHIShaderCompiler::Get().Init(), "RHIShaderCompiler::Init failed");

            const auto timeDoc = MakeEmissiveVolumeGraph("CompileTimeVol", { 0.7f, 0.3f, 0.2f }, 0.8f, true);
            const auto tex3DDoc = MakeNoise3DVolumeGraph("CompileTex3DVol", "NoiseTex");
            for (auto fmt : { RHI::RHIShaderFormat::DXIL, RHI::RHIShaderFormat::SPIRV }) {
                CompiledMaterialGraphProgram pTime{}, pTex{};
                MaterialGraphDiagnostic diag{};
                ok &= Check(MaterialGraphProgram::Compile(timeDoc, fmt, pTime, &diag),
                            "Volume time graph compile failed: " + diag.Message);
                ok &= Check(pTime.VolumeCompute.IsValid() && pTime.VolumeUsesTime,
                            "Volume time graph must emit valid CS with VolumeUsesTime=true");

                ok &= Check(MaterialGraphProgram::Compile(tex3DDoc, fmt, pTex, &diag),
                            "Volume Texture3D graph compile failed: " + diag.Message);
                ok &= Check(pTex.VolumeCompute.IsValid(), "Volume Texture3D graph must emit valid CS");
                std::string collision;
                ok &= Check(!CustomShaderInterface::HasVulkanBindingCollision(pTex.Reflection, collision),
                            "Volume reflection must have 0 Vulkan collisions: " + collision);
                const auto autoLayout = pTex.Reflection.BuildPipelineLayoutDesc(9u);
                const uint32_t rootDwords = ComputeAutoPipelineLayoutRootDwords(autoLayout);
                ok &= Check(rootDwords <= 64u, "Volume root signature DWORDs must be <= 64 (got " + std::to_string(rootDwords) + ")");
            }
            RHI::RHIShaderCompiler::Get().Shutdown();
        }

        // 3. LocalFogVolumeComponent YAML round-trip
        {
            Scene sc;
            auto ent = sc.CreateEntity("FogBox");
            auto& vol = ent.AddComponent<LocalFogVolumeComponent>();
            vol.Enabled = true;
            vol.Shape = LocalFogVolumeShape::Sphere;
            vol.Extents = { 3.0f, 4.0f, 5.0f };
            vol.Radius = 6.5f;
            vol.EdgeSoftness = 0.45f;
            vol.Density = 1.25f;
            vol.Intensity = 2.0f;
            vol.AnisotropyG = 0.35f;
            vol.EmissiveScale = 1.5f;
            vol.Color = { 0.2f, 0.7f, 0.9f };
            vol.Priority = 7;
            vol.MaterialPath = "materials/TestVol.kiteasset";

            const std::string yaml = SceneSerializer(&sc).SerializeToString();
            Scene sc2;
            ok &= Check(SceneSerializer(&sc2).DeserializeFromString(yaml), "SceneSerializer round-trip deserialize failed");
            auto view = sc2.GetRegistry().view<LocalFogVolumeComponent>();
            bool found = false;
            for (auto e : view) {
                const auto& v2 = view.get<LocalFogVolumeComponent>(e);
                ok &= Check(v2.AuthoredEquals(vol), "LocalFogVolumeComponent YAML round-trip mismatch");
                found = true;
            }
            ok &= Check(found, "Deserialized scene missing LocalFogVolumeComponent");
        }

        // 4. Cooker M020 validation
        {
            const std::filesystem::path tempRoot = std::filesystem::temp_directory_path() / "kite_s24_m020_lint_test";
            std::filesystem::remove_all(tempRoot);
            std::filesystem::create_directories(tempRoot / "assets" / "materials");

            MaterialGraphDiagnostic mgErr{};
            ok &= Check(MaterialGraph::Save(tempRoot / "assets" / "materials" / "GoodVol.kiteasset", MakeEmissiveVolumeGraph("GoodVol"), &mgErr),
                        "Save GoodVol failed: " + mgErr.Message);
            MaterialGraphDocument surf = MaterialGraph::Create("BadSurfaceForVol");
            surf.Domain = "Surface";
            ok &= Check(MaterialGraph::Save(tempRoot / "assets" / "materials" / "BadSurf.kiteasset", surf, &mgErr),
                        "Save BadSurf failed: " + mgErr.Message);

            auto proj = std::make_shared<Project>();
            proj->GetConfig().SchemaVersion = ProjectConfig::CurrentSchemaVersion;
            proj->GetConfig().Name = "S24LintFixture";
            proj->GetConfig().AssetDirectory = "assets";
            proj->GetConfig().StartScene = "Main.kitescene";
            proj->GetConfig().DefaultCookProfile = "Shipping";
            proj->GetConfig().CookProfiles = ProjectConfig::MakeDefaultCookProfiles();
            const std::filesystem::path projPath = tempRoot / "S24LintFixture.kiteproj";
            ok &= Check(ProjectSerializer(proj).Serialize(projPath), "Serialize S24 lint project failed");

            auto writeScene = [&](const std::string& matPath) {
                Scene sc;
                auto ent = sc.CreateEntity("LocalFog");
                ent.AddComponent<LocalFogVolumeComponent>().MaterialPath = matPath;
                std::ofstream out(tempRoot / "assets" / "Main.kitescene");
                out << SceneSerializer(&sc).SerializeToString();
            };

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

            writeScene("materials/GoodVol.kiteasset");
            const auto goodReport = runLint();
            bool goodHasM020 = false;
            for (const auto& d : goodReport.Diagnostics) {
                if (d.Code == "M020" && d.Severity == CookGraphDiagnosticSeverity::Error) goodHasM020 = true;
            }
            ok &= Check(!goodHasM020, "Valid Volume material on LocalFogVolumeComponent must have 0 M020 errors");

            writeScene("materials/BadSurf.kiteasset");
            const auto badReport = runLint();
            bool badHasM020 = false;
            for (const auto& d : badReport.Diagnostics) {
                if (d.Code == "M020" && d.Severity == CookGraphDiagnosticSeverity::Error) badHasM020 = true;
            }
            ok &= Check(badHasM020, "Surface material on LocalFogVolumeComponent must fail Cooker M020 lint");

            std::error_code ec;
            std::filesystem::remove_all(tempRoot, ec);
        }

        std::cout << (ok ? "[PASS] RunCpuTests\n" : "[FAIL] RunCpuTests\n");
        return ok;
    }

    void CleanupSubsystems() {
        RHI::RHIBindlessRegistry::Get().Shutdown();
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool RunGpuBackend(RHI::RHIType backend, const char* label, bool enableValidation, double& outPerfGpuMs) {
        outPerfGpuMs = 0.0;
        const uint64_t errBefore = RHI::GetRHIValidationErrorCount();
        auto& device = RHI::RHIDevice::Get();
        RHI::RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = backend;
        devDesc.AllowFallback = false;
        devDesc.Headless = true;
        devDesc.EnableValidation = enableValidation;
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
            std::filesystem::temp_directory_path() / ("KiteM53Volume_" + std::string(label));
        std::error_code ec;
        std::filesystem::remove_all(tempAssetRoot, ec);
        std::filesystem::create_directories(tempAssetRoot / "Materials", ec);
        ScopedAssetDir assetScope(tempAssetRoot);

        {
            MaterialGraphDiagnostic mgErr{};
            ok &= Check(MaterialGraph::Save(tempAssetRoot / "Materials" / "NoiseVol.kiteasset",
                                            MakeNoise3DVolumeGraph("NoiseVol", "NoiseTex"), &mgErr),
                        std::string(label) + ": Save NoiseVol failed");
            ok &= Check(MaterialGraph::Save(tempAssetRoot / "Materials" / "SolidVol.kiteasset",
                                            MakeEmissiveVolumeGraph("SolidVol", { 0.9f, 0.4f, 0.1f }, 0.8f, false), &mgErr),
                        std::string(label) + ": Save SolidVol failed");
            MaterialGraphDocument surf = MaterialGraph::Create("WrongDomainSurf");
            surf.Domain = "Surface";
            ok &= Check(MaterialGraph::Save(tempAssetRoot / "Materials" / "WrongSurf.kiteasset", surf, &mgErr),
                        std::string(label) + ": Save WrongSurf failed");

            auto brightNoise = CreateSolidNoise3D(device, { 240, 200, 120, 220 });
            auto darkNoise = CreateSolidNoise3D(device, { 10, 10, 10, 20 });
            ok &= Check(brightNoise && darkNoise, std::string(label) + ": CreateSolidNoise3D failed");

            auto makeTarget = [&](uint32_t w, uint32_t h, RHI::RHITexture& color, RHI::RHITexture& depth) {
                RHI::RHITextureDesc cDesc{};
                cDesc.Width = w; cDesc.Height = h;
                cDesc.Format = RHI::RHITextureFormat::RGBA8_UNORM;
                cDesc.Usage = RHI::RHITextureUsage::ColorAttachment | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
                cDesc.DebugName = "VolTestColor";
                RHI::RHITextureDesc dDesc{};
                dDesc.Width = w; dDesc.Height = h;
                dDesc.Format = RHI::RHITextureFormat::D32_FLOAT;
                dDesc.Usage = RHI::RHITextureUsage::DepthStencil | RHI::RHITextureUsage::ShaderResource;
                dDesc.DebugName = "VolTestDepth";
                return color.Init(cDesc) && depth.Init(dDesc);
            };

            auto makeReq = [&](uint32_t w, uint32_t h, RHI::RHITexture& color, RHI::RHITexture& depth, uint64_t viewKey, uint64_t frameIdx) {
                PerspectiveCamera cam(60.0f, static_cast<float>(w) / static_cast<float>(h), 0.1f, 200.0f);
                cam.SetPosition({ 0.0f, 0.0f, 10.0f });
                cam.SetRotation({ 0.0f, 0.0f, 0.0f });
                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = w;
                req.Height = h;
                req.Camera = cam;
                req.Settings = TestSupport::MakeMinimalRenderSettings();
                req.Settings.EnableShadows = false;
                req.Settings.EnableSkybox = false;
                req.Settings.EnableVolumetricFog = false; // Local fog volumes alone must activate froxel pass
                req.Settings.EnableToneMapping = true;
                req.Settings.ToneMappingMode = 3; // Linear bypass
                req.Settings.Gamma = 1.0f;
                req.Settings.UseExactSRGBOETF = false;
                req.Settings.Exposure = 1.0f;
                req.Settings.EnableBindlessMaterials = true;
                req.ColorTarget = &color;
                req.DepthTarget = &depth;
                req.CameraCut = (frameIdx <= 2ull);
                req.ViewInstanceKey = viewKey;
                req.ProfilerFrameIndex = frameIdx;
                return req;
            };

            // [VOL_BOX_NOISE_TEXTURE3D]
            {
                RHI::RHITexture color, depth;
                ok &= Check(makeTarget(320, 180, color, depth), std::string(label) + ": target alloc failed");
                auto renderBox = [&](const std::shared_ptr<RHI::RHITexture>& noiseTex, uint64_t key, uint64_t& fIdx,
                                     std::vector<uint8_t>& outRGBA, uint32_t& outW, uint32_t& outH) {
                    RenderWorld world;
                    RenderLocalFogVolume v{};
                    v.EntityID = 1;
                    v.Enabled = true;
                    v.Shape = RenderLocalFogVolumeShape::Box;
                    v.WorldTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 0.0f));
                    v.Extents = { 2.0f, 2.0f, 2.0f };
                    v.EdgeSoftness = 0.1f;
                    v.Density = 1.0f;
                    v.Intensity = 1.0f;
                    v.EmissiveScale = 2.0f;
                    v.MaterialPath = "Materials/NoiseVol.kiteasset";
                    v.ProceduralTextureOverrides.push_back({ "NoiseTex", noiseTex, 1ull });
                    world.LocalFogVolumes.push_back(std::move(v));
                    for (int k = 0; k < 2; ++k) {
                        const auto res = svc.RenderView(world, makeReq(320, 180, color, depth, key, fIdx++));
                        ok &= Check(res.Success, std::string(label) + " [VOL_BOX_NOISE_TEXTURE3D]: RenderView failed");
                    }
                    return ReadbackAllRGBA8(device, color, outW, outH, outRGBA);
                };

                std::vector<uint8_t> brightPx, darkPx;
                uint32_t w = 0, h = 0;
                uint64_t fIdx = 1;
                ok &= Check(renderBox(brightNoise, 0x540101ull, fIdx, brightPx, w, h), "Readback brightNoise failed");
                ok &= Check(renderBox(darkNoise, 0x540102ull, fIdx, darkPx, w, h), "Readback darkNoise failed");
                const float brightCenter = PixelLuma(brightPx, w, w / 2, h / 2);
                const float darkCenter = PixelLuma(darkPx, w, w / 2, h / 2);
                const float brightOutside = PixelLuma(brightPx, w, 10, 10);
                std::cout << "[" << label << "][VOL_BOX_NOISE_TEXTURE3D] brightCenter=" << brightCenter
                          << " darkCenter=" << darkCenter << " outside=" << brightOutside << "\n";
                ok &= Check(brightCenter > darkCenter + 0.05f && brightCenter > brightOutside + 0.05f,
                            std::string(label) + " [VOL_BOX_NOISE_TEXTURE3D]: Texture3D modulation/box bounds mismatch");
            }

            // [VOL_SPHERE_EDGE_FALLOFF]
            {
                RHI::RHITexture color, depth;
                ok &= Check(makeTarget(320, 180, color, depth), std::string(label) + ": sphere target alloc failed");
                RenderWorld world;
                RenderLocalFogVolume v{};
                v.EntityID = 2;
                v.Enabled = true;
                v.Shape = RenderLocalFogVolumeShape::Sphere;
                v.WorldTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 0.0f));
                v.Radius = 3.0f;
                v.EdgeSoftness = 0.6f;
                v.Density = 1.0f;
                v.Intensity = 1.0f;
                v.EmissiveScale = 2.0f;
                v.MaterialPath = "Materials/SolidVol.kiteasset";
                world.LocalFogVolumes.push_back(std::move(v));
                uint64_t fIdx = 10;
                for (int k = 0; k < 2; ++k) {
                    const auto res = svc.RenderView(world, makeReq(320, 180, color, depth, 0x540201ull, fIdx++));
                    ok &= Check(res.Success, std::string(label) + " [VOL_SPHERE_EDGE_FALLOFF]: RenderView failed");
                }
                std::vector<uint8_t> rgba;
                uint32_t w = 0, h = 0;
                ok &= Check(ReadbackAllRGBA8(device, color, w, h, rgba), "Readback sphere failed");
                const float cL = PixelLuma(rgba, w, w / 2, h / 2);
                const float mL = PixelLuma(rgba, w, w / 2 + 38, h / 2);
                const float oL = PixelLuma(rgba, w, 10, 10);
                std::cout << "[" << label << "][VOL_SPHERE_EDGE_FALLOFF] center=" << cL << " mid=" << mL << " out=" << oL << "\n";
                ok &= Check(cL > mL && mL > oL,
                            std::string(label) + " [VOL_SPHERE_EDGE_FALLOFF]: expected center > mid > out");
            }

            // [VOL_OVERLAP_CAP_4_ENFORCED]
            {
                RHI::RHITexture color, depth;
                ok &= Check(makeTarget(320, 180, color, depth), std::string(label) + ": overlap target alloc failed");
                RenderWorld world;
                for (uint32_t i = 0; i < 6u; ++i) {
                    RenderLocalFogVolume v{};
                    v.EntityID = 10u + i;
                    v.Enabled = true;
                    v.Shape = RenderLocalFogVolumeShape::Box;
                    v.Extents = { 3.0f, 3.0f, 3.0f };
                    v.EdgeSoftness = 0.0f;
                    v.Density = 0.5f;
                    v.EmissiveScale = 0.5f;
                    v.Priority = static_cast<int32_t>(6u - i);
                    v.MaterialPath = "Materials/SolidVol.kiteasset";
                    world.LocalFogVolumes.push_back(std::move(v));
                }
                LocalFogVolumeTelemetry telem{};
                uint64_t fIdx = 20;
                for (int k = 0; k < 8; ++k) {
                    const auto res = svc.RenderView(world, makeReq(320, 180, color, depth, 0x540301ull, fIdx++));
                    ok &= Check(res.Success, std::string(label) + " [VOL_OVERLAP_CAP_4_ENFORCED]: RenderView failed");
                    telem = svc.GetSceneRendererForTest()->GetLastLocalFogVolumeTelemetry();
                }
                std::cout << "[" << label << "][VOL_OVERLAP_CAP_4_ENFORCED] eval=" << telem.EvaluatedFroxelVolumeCount
                          << " skipped=" << telem.SkippedOverlapCount
                          << " dispatched=" << telem.DispatchedVolumeCount << "\n";
                ok &= Check(telem.EvaluatedFroxelVolumeCount > 0u && telem.SkippedOverlapCount > 0u,
                            std::string(label) + " [VOL_OVERLAP_CAP_4_ENFORCED]: expected eval>0 and skipped>0");
            }

            // [VOL_INVALID_DOMAIN_FALLBACK]
            {
                RHI::RHITexture color, depth;
                ok &= Check(makeTarget(320, 180, color, depth), std::string(label) + ": fallback target alloc failed");
                RenderWorld world;
                RenderLocalFogVolume v{};
                v.EntityID = 30;
                v.Enabled = true;
                v.Shape = RenderLocalFogVolumeShape::Box;
                v.Extents = { 2.0f, 2.0f, 2.0f };
                v.MaterialPath = "Materials/WrongSurf.kiteasset";
                world.LocalFogVolumes.push_back(std::move(v));
                const auto res = svc.RenderView(world, makeReq(320, 180, color, depth, 0x540401ull, 40));
                ok &= Check(res.Success, std::string(label) + " [VOL_INVALID_DOMAIN_FALLBACK]: RenderView failed");
                const auto telem = svc.GetSceneRendererForTest()->GetLastLocalFogVolumeTelemetry();
                std::cout << "[" << label << "][VOL_INVALID_DOMAIN_FALLBACK] fallbackCount=" << telem.FallbackCount << "\n";
                ok &= Check(telem.FallbackCount >= 1u,
                            std::string(label) + " [VOL_INVALID_DOMAIN_FALLBACK]: expected FallbackCount >= 1");
            }

            // [VOL_4_VOLUMES_BUDGET_1080P]
            {
                RHI::RHITexture color, depth;
                ok &= Check(makeTarget(1920, 1080, color, depth), std::string(label) + ": 1080p target alloc failed");
                RenderWorld world;
                for (uint32_t i = 0; i < 4u; ++i) {
                    RenderLocalFogVolume v{};
                    v.EntityID = 100u + i;
                    v.Enabled = true;
                    v.Shape = (i % 2u == 0u) ? RenderLocalFogVolumeShape::Box : RenderLocalFogVolumeShape::Sphere;
                    const float xOff = -4.5f + static_cast<float>(i) * 3.0f;
                    v.WorldTransform = glm::translate(glm::mat4(1.0f), glm::vec3(xOff, 0.0f, -2.0f));
                    v.Extents = { 2.0f, 2.0f, 2.0f };
                    v.Radius = 2.0f;
                    v.EdgeSoftness = 0.25f;
                    v.Density = 0.6f;
                    v.EmissiveScale = 0.8f;
                    v.MaterialPath = "Materials/SolidVol.kiteasset";
                    world.LocalFogVolumes.push_back(std::move(v));
                }
                double sumMs = 0.0;
                uint32_t samples = 0u;
                uint64_t fIdx = 100;
                for (int k = 0; k < 32; ++k) {
                    const auto res = svc.RenderView(world, makeReq(1920, 1080, color, depth, 0x540501ull, fIdx++));
                    ok &= Check(res.Success, std::string(label) + " [VOL_4_VOLUMES_BUDGET_1080P]: RenderView failed");
                    if (k >= 16) {
                        const auto t = svc.GetSceneRendererForTest()->GetLastLocalFogVolumeTelemetry();
                        if (t.HasValidGpuTimestamp) {
                            sumMs += t.GpuMs;
                            ++samples;
                        }
                    }
                }
                const double avgMs = samples > 0u ? (sumMs / static_cast<double>(samples)) : 0.0;
                outPerfGpuMs = avgMs;
                std::cout << "[" << label << "][VOL_4_VOLUMES_BUDGET_1080P] avgGpuMs=" << avgMs
                          << " samples=" << samples << " validation=" << (enableValidation ? "on" : "off") << "\n";
                if (!enableValidation && backend == RHI::RHIType::Direct3D12 && samples > 0u) {
                    ok &= Check(avgMs <= 0.30,
                                std::string(label) + " [VOL_4_VOLUMES_BUDGET_1080P]: exceeded 0.30 ms budget (got " +
                                std::to_string(avgMs) + " ms)");
                }
            }

            ok &= Check(device.WaitIdle(), std::string(label) + ": WaitIdle failed");
            ok &= Check(RHI::GetRHIValidationErrorCount() == errBefore,
                        std::string(label) + ": NRI validation errors observed");
        }

        svc.Shutdown();
        CleanupSubsystems();
        std::filesystem::remove_all(tempAssetRoot, ec);
        std::cout << (ok ? "[PASS] RunGpuBackend(" : "[FAIL] RunGpuBackend(") << label << ")\n";
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    bool cpuOnly = false;
    bool runGpu = false;
    bool enableValidation = true;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--cpu-only") cpuOnly = true;
        else if (arg == "--gpu") runGpu = true;
        else if (arg == "--no-validation") enableValidation = false;
    }
    if (!cpuOnly && !runGpu) {
        cpuOnly = true;
        runGpu = true;
    }

    bool ok = true;
    if (cpuOnly) {
        ok &= RunCpuTests();
    }
    if (runGpu) {
        double d3dMs = 0.0;
        double vkMs = 0.0;
        ok &= RunGpuBackend(RHI::RHIType::Direct3D12, "D3D12", enableValidation, d3dMs);
        ok &= RunGpuBackend(RHI::RHIType::Vulkan, "Vulkan", enableValidation, vkMs);
        std::cout << "[PERF] 4 LocalFogVolumes 1080p: D3D12=" << d3dMs << " ms, Vulkan=" << vkMs
                  << " ms (validation=" << (enableValidation ? "on" : "off") << ")\n";
    }
    return ok ? 0 : 1;
}
