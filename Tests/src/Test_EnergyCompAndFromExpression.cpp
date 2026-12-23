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

#include <Kite/EngineSubsystem.hpp>
#include <Kite/EngineSubsystems.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>
#include <Kite/MaterialShadingModelFromExpression.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectRenderSettingsSync.hpp>
#include <Kite/RenderDiagnostics.hpp>
#include <Kite/RenderQualityPreset.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/Types.hpp>
#include <Kite/VisBufferBinningData.hpp>
#include <Kite/VisibilityBufferData.hpp>
#include <Kite/RHI/RHIBindless.hpp>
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

#include <glm/glm.hpp>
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

    uint16_t FloatToHalfBits(float val) {
        uint32_t bits = 0u;
        std::memcpy(&bits, &val, sizeof(bits));
        const uint32_t sign = (bits >> 16u) & 0x8000u;
        int32_t exp = static_cast<int32_t>((bits >> 23u) & 0xFFu) - 127 + 15;
        uint32_t mant = bits & 0x7FFFFFu;
        if (exp <= 0) {
            if (exp < -10) return static_cast<uint16_t>(sign);
            mant = (mant | 0x800000u) >> static_cast<uint32_t>(1 - exp);
            return static_cast<uint16_t>(sign | ((mant + 0x1000u) >> 13u));
        }
        if (exp >= 31) {
            return static_cast<uint16_t>(sign | 0x7C00u);
        }
        return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exp) << 10u) | ((mant + 0x1000u) >> 13u));
    }

    double RadicalInverseVdC(uint32_t bits) {
        bits = (bits << 16u) | (bits >> 16u);
        bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
        bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
        bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
        bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
        return static_cast<double>(bits) * 2.3283064365386963e-10;
    }

    // Matches Engine/Renderer/src/EnvironmentBake.cpp IntegrateEnvironmentBRDF (correlated Smith-GGX)
    glm::vec2 IntegrateCorrelatedGGXBRDF(float nDotV, float roughness, uint32_t samples = 512u) {
        constexpr double kPi = 3.14159265358979323846;
        const double nv = std::clamp(static_cast<double>(nDotV), 1e-4, 1.0);
        const double r = std::clamp(static_cast<double>(roughness), 0.0, 1.0);
        const double a = r * r;
        const glm::dvec3 v(std::sqrt(std::max(0.0, 1.0 - nv * nv)), 0.0, nv);
        double scale = 0.0;
        double bias = 0.0;
        for (uint32_t i = 0u; i < samples; ++i) {
            const double xi0 = static_cast<double>(i) / static_cast<double>(samples);
            const double xi1 = RadicalInverseVdC(i);
            const double phi = 2.0 * kPi * xi0;
            const double cosTheta = std::sqrt((1.0 - xi1) / (1.0 + (a * a - 1.0) * xi1));
            const double sinTheta = std::sqrt(std::max(0.0, 1.0 - cosTheta * cosTheta));
            const glm::dvec3 h(std::cos(phi) * sinTheta, std::sin(phi) * sinTheta, cosTheta);
            const double vh = std::max(glm::dot(v, h), 0.0);
            const double nh = std::max(h.z, 0.0);
            const glm::dvec3 l = 2.0 * vh * h - v;
            const double nl = std::max(l.z, 0.0);
            if (nl <= 0.0 || nh <= 0.0) continue;
            auto lambda = [a](double nw) {
                const double tan2 = (1.0 - nw * nw) / (nw * nw);
                return 0.5 * (std::sqrt(1.0 + a * a * tan2) - 1.0);
            };
            const double g = 1.0 / (1.0 + lambda(nv) + lambda(nl));
            const double vis = g * vh / (nh * nv);
            const double fc = std::pow(1.0 - vh, 5.0);
            scale += (1.0 - fc) * vis;
            bias += fc * vis;
        }
        return {
            static_cast<float>(scale / static_cast<double>(samples)),
            static_cast<float>(bias / static_cast<double>(samples))
        };
    }

    MaterialGraphPin MakePin(std::string name, MaterialValueType type, std::vector<float> def = {}) {
        MaterialGraphPin p;
        p.Name = std::move(name);
        p.Type = type;
        if (!def.empty()) {
            p.Default = MaterialValue{type, std::move(def)};
        }
        return p;
    }

    MaterialGraphNode MakePBRMasterWithShadingModel(uint64_t id,
                                                    bool includeClearcoatAndSheen,
                                                    bool includeSubsurface,
                                                    bool includeShadingModelPin) {
        MaterialGraphNode out;
        out.ID = id;
        out.Type = "PBRMasterOutput";
        out.Inputs = {
            MakePin("BaseColor", MaterialValueType::Float3, {0.8f, 0.25f, 0.2f}),
            MakePin("Metallic", MaterialValueType::Float, {0.0f}),
            MakePin("Roughness", MaterialValueType::Float, {0.35f}),
            MakePin("Normal", MaterialValueType::Float3, {0.0f, 0.0f, 1.0f}),
            MakePin("Emission", MaterialValueType::Float3, {0.0f, 0.0f, 0.0f}),
            MakePin("AO", MaterialValueType::Float, {1.0f}),
        };
        if (includeClearcoatAndSheen || includeSubsurface) {
            out.Inputs.push_back(MakePin("Clearcoat", MaterialValueType::Float, {includeClearcoatAndSheen ? 0.85f : 0.0f}));
            out.Inputs.push_back(MakePin("ClearcoatRoughness", MaterialValueType::Float, {0.08f}));
            out.Inputs.push_back(MakePin("Anisotropy", MaterialValueType::Float, {0.0f}));
            out.Inputs.push_back(MakePin("AnisotropyRotation", MaterialValueType::Float, {0.0f}));
            out.Inputs.push_back(MakePin("SheenColor", MaterialValueType::Float3, {0.2f, 0.1f, 0.5f}));
            out.Inputs.push_back(MakePin("SheenRoughness", MaterialValueType::Float, {includeClearcoatAndSheen ? 0.45f : -1.0f}));
            out.Inputs.push_back(MakePin("SubsurfaceColor", MaterialValueType::Float3, {0.9f, 0.4f, 0.3f}));
            out.Inputs.push_back(MakePin("SubsurfaceRadius", MaterialValueType::Float, {includeSubsurface ? 1.0f : 0.0f}));
            out.Inputs.push_back(MakePin("AbsorptionColor", MaterialValueType::Float3, {0.0f, 0.0f, 0.0f}));
            out.Inputs.push_back(MakePin("IOR", MaterialValueType::Float, {1.5f}));
            out.Inputs.push_back(MakePin("Dispersion", MaterialValueType::Float, {0.0f}));
        }
        if (includeShadingModelPin) {
            out.Inputs.push_back(MakePin("ShadingModel", MaterialValueType::Float, {1.0f}));
        }
        return out;
    }

    MaterialGraphNode MakeShadingModelIdNode(uint64_t id, std::string modelName) {
        MaterialGraphNode n;
        n.ID = id;
        n.Type = "ShadingModelId";
        n.Properties.push_back({"model", std::move(modelName)});
        n.Outputs.push_back(MakePin("id", MaterialValueType::Float));
        return n;
    }

    MaterialGraphNode MakeUVNode(uint64_t id) {
        MaterialGraphNode n;
        n.ID = id;
        n.Type = "InputUV";
        n.Outputs.push_back(MakePin("uv", MaterialValueType::Float2));
        return n;
    }

    MaterialGraphNode MakeSplitNode(uint64_t id) {
        MaterialGraphNode n;
        n.ID = id;
        n.Type = "Split";
        n.Inputs.push_back(MakePin("in", MaterialValueType::Float2, {0.0f, 0.0f}));
        n.Outputs.push_back(MakePin("r", MaterialValueType::Float));
        n.Outputs.push_back(MakePin("g", MaterialValueType::Float));
        return n;
    }

    MaterialGraphNode MakeBranchNode(uint64_t id, MaterialValueType type) {
        MaterialGraphNode n;
        n.ID = id;
        n.Type = "Branch";
        n.Inputs.push_back(MakePin("condition", MaterialValueType::Float, {0.0f}));
        std::vector<float> zero(type == MaterialValueType::Float3 ? 3u : 1u, 0.0f);
        n.Inputs.push_back(MakePin("true", type, zero));
        n.Inputs.push_back(MakePin("false", type, zero));
        n.Outputs.push_back(MakePin("result", type));
        return n;
    }

    MaterialGraphNode MakeConstNode(uint64_t id, MaterialValueType type, std::vector<float> comps) {
        MaterialGraphNode n;
        n.ID = id;
        n.Type = "Constant";
        n.Properties.push_back({"value", MaterialValue{type, comps}});
        n.Outputs.push_back(MakePin("value", type));
        return n;
    }

    void Connect(MaterialGraphDocument& doc, uint64_t toNode, std::string toPin, uint64_t fromNode, std::string fromPin) {
        doc.Connections.push_back({{fromNode, std::move(fromPin)}, {toNode, std::move(toPin)}});
    }

    // Builds a FromExpression graph splitting left (UV.x < 0.5) = modelA vs right (UV.x >= 0.5) = modelB.
    MaterialGraphDocument BuildSplitFromExpressionGraph(std::string name,
                                                        std::vector<std::string> declaredModels,
                                                        std::string leftModel,
                                                        std::string rightModel,
                                                        bool includeCoatAndSheen,
                                                        bool includeSubsurface) {
        MaterialGraphDocument doc = MaterialGraph::Create(std::move(name));
        doc.Nodes.clear();
        doc.SchemaVersion = 2u;
        doc.ShadingModel = "FromExpression";
        doc.ShadingModels = std::move(declaredModels);
        doc.SurfaceType = "Opaque";
        doc.CullMode = "Back";
        doc.DepthWrite = true;

        doc.Nodes.push_back(MakePBRMasterWithShadingModel(1ull, includeCoatAndSheen, includeSubsurface, true));
        doc.Nodes.push_back(MakeUVNode(2ull));
        doc.Nodes.push_back(MakeSplitNode(3ull));
        doc.Nodes.push_back(MakeShadingModelIdNode(4ull, std::move(rightModel)));
        doc.Nodes.push_back(MakeShadingModelIdNode(5ull, std::move(leftModel)));
        doc.Nodes.push_back(MakeBranchNode(6ull, MaterialValueType::Float));
        doc.Nodes.push_back(MakeConstNode(7ull, MaterialValueType::Float3, {0.20f, 0.65f, 0.90f}));
        doc.Nodes.push_back(MakeConstNode(8ull, MaterialValueType::Float3, {0.85f, 0.25f, 0.20f}));
        doc.Nodes.push_back(MakeBranchNode(9ull, MaterialValueType::Float3));

        Connect(doc, 3ull, "in", 2ull, "uv");
        Connect(doc, 6ull, "condition", 3ull, "r");
        Connect(doc, 6ull, "true", 4ull, "id");
        Connect(doc, 6ull, "false", 5ull, "id");
        Connect(doc, 1ull, "ShadingModel", 6ull, "result");

        Connect(doc, 9ull, "condition", 3ull, "r");
        Connect(doc, 9ull, "true", 7ull, "value");
        Connect(doc, 9ull, "false", 8ull, "value");
        Connect(doc, 1ull, "BaseColor", 9ull, "result");
        return doc;
    }

    MaterialGraphDocument BuildFourModelFromExpressionGraph() {
        MaterialGraphDocument doc = BuildSplitFromExpressionGraph(
            "FourModelFromExpr",
            {"DefaultLit", "ClearCoat", "Cloth", "SubsurfaceProfile"},
            "DefaultLit",
            "ClearCoat",
            true,
            true);
        doc.Nodes.push_back(MakeShadingModelIdNode(10ull, "Cloth"));
        doc.Nodes.push_back(MakeShadingModelIdNode(11ull, "SubsurfaceProfile"));
        doc.Nodes.push_back(MakeBranchNode(12ull, MaterialValueType::Float));
        doc.Nodes.push_back(MakeBranchNode(13ull, MaterialValueType::Float));

        // Upper-left / lower-left split via UV.y > 0.5, then UV.x > 0.5 selects right vs left pair
        Connect(doc, 12ull, "condition", 3ull, "g");
        Connect(doc, 12ull, "true", 10ull, "id");
        Connect(doc, 12ull, "false", 11ull, "id");

        doc.Connections.erase(
            std::remove_if(doc.Connections.begin(), doc.Connections.end(),
                           [](const MaterialGraphConnection& c) {
                               return c.To.NodeID == 1ull && c.To.Pin == "ShadingModel";
                           }),
            doc.Connections.end());

        Connect(doc, 13ull, "condition", 3ull, "r");
        Connect(doc, 13ull, "true", 6ull, "result");
        Connect(doc, 13ull, "false", 12ull, "result");
        Connect(doc, 1ull, "ShadingModel", 13ull, "result");
        return doc;
    }

    bool CompileHLSLCompute(const std::string& source,
                            const char* debugName,
                            const char* entryPoint,
                            RHI::RHIShaderFormat fmt,
                            const std::filesystem::path& shaderDir,
                            RHI::RHIShaderCompileResult& outRes) {
        RHI::RHIShaderCompileDesc cd{};
        cd.Source = source;
        cd.SourcePath = debugName;
        cd.IncludeDirs = { shaderDir.string() };
        cd.EntryPoint = entryPoint;
        cd.Stage = RHI::RHIShaderStage::Compute;
        cd.Format = fmt;
        cd.ShaderModel = "6_6";
        cd.HLSLVersion = "2021";
        outRes = RHI::RHIShaderCompiler::Get().Compile(cd);
        if (!outRes.Success) {
            std::cerr << "[ShaderCompile FAIL] " << debugName << ": " << outRes.ErrorMessage << "\n";
        }
        return outRes.Success && outRes.Bytecode.IsValid();
    }

    RHI::RHIResourceLayout FromNRILayout(nri::Layout l) {
        switch (l) {
            case nri::Layout::COLOR_ATTACHMENT:        return RHI::RHIResourceLayout::ColorAttachment;
            case nri::Layout::SHADER_RESOURCE:         return RHI::RHIResourceLayout::ShaderResource;
            case nri::Layout::SHADER_RESOURCE_STORAGE: return RHI::RHIResourceLayout::ShaderResourceStorage;
            case nri::Layout::COPY_SOURCE:             return RHI::RHIResourceLayout::CopySource;
            case nri::Layout::COPY_DESTINATION:        return RHI::RHIResourceLayout::CopyDest;
            case nri::Layout::PRESENT:                 return RHI::RHIResourceLayout::Present;
            case nri::Layout::UNDEFINED:
            default:                                   return RHI::RHIResourceLayout::Undefined;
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
        rbDesc.DebugName = "S11ReadbackRGBA8";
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

    double ComputeImagePSNR_RGBA8(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
        if (a.size() != b.size() || a.empty()) return 0.0;
        const size_t pxCount = a.size() / 4u;
        double sumSq = 0.0;
        for (size_t i = 0u; i < pxCount; ++i) {
            for (size_t c = 0u; c < 3u; ++c) {
                const double da = static_cast<double>(a[i * 4u + c]) / 255.0;
                const double db = static_cast<double>(b[i * 4u + c]) / 255.0;
                const double d = da - db;
                sumSq += d * d;
            }
        }
        const double mse = sumSq / static_cast<double>(pxCount * 3u);
        if (mse <= 1e-12) return 100.0;
        return 10.0 * std::log10(1.0 / mse);
    }

    bool TestCpuEnergyCompAndFromExpression() {
        bool ok = true;

        // 1. RenderQualityPreset toggle + ProjectRenderSettingsSync round-trip
        {
            const auto lowB = GetRenderQualityTierBudget(RenderQualityPreset::Low);
            const auto medB = GetRenderQualityTierBudget(RenderQualityPreset::Medium);
            const auto highB = GetRenderQualityTierBudget(RenderQualityPreset::High);
            const auto ultraB = GetRenderQualityTierBudget(RenderQualityPreset::Ultra);
            ok &= Check(!lowB.EnableGGXEnergyCompensation &&
                        medB.EnableGGXEnergyCompensation &&
                        highB.EnableGGXEnergyCompensation &&
                        ultraB.EnableGGXEnergyCompensation,
                        "RenderQualityPreset budgets: Low=false, Med/High/Ultra=true expected");

            for (auto preset : { RenderQualityPreset::Low, RenderQualityPreset::Medium,
                                 RenderQualityPreset::High, RenderQualityPreset::Ultra }) {
                SceneRenderSettings s{};
                ApplyRenderQualityPreset(s, preset);
                ok &= Check(DetectRenderQualityPreset(s) == preset,
                            "ApplyRenderQualityPreset/DetectRenderQualityPreset round-trip mismatch");
            }

            SceneRenderSettings customCheck{};
            ApplyRenderQualityPreset(customCheck, RenderQualityPreset::High);
            customCheck.EnableGGXEnergyCompensation = false;
            ok &= Check(DetectRenderQualityPreset(customCheck) == RenderQualityPreset::Custom,
                        "Disabling EnableGGXEnergyCompensation on High preset must resolve to Custom");

            ProjectRenderSettings proj{};
            proj.EnableGGXEnergyCompensation = false;
            SceneRenderSettings synced{};
            RenderSettingsSync::ApplyToSceneSettings(proj, synced);
            ok &= Check(!synced.EnableGGXEnergyCompensation, "RenderSettingsSync::ApplyToSceneSettings mismatch");
            synced.EnableGGXEnergyCompensation = true;
            RenderSettingsSync::SyncFromSceneSettings(synced, proj);
            ok &= Check(proj.EnableGGXEnergyCompensation, "RenderSettingsSync::SyncFromSceneSettings mismatch");
        }

        // 2. MaterialShadingModel enum + FromExpression Schema v2 & validation
        {
            ok &= Check(StringToMaterialShadingModel("FromExpression") == MaterialShadingModel::FromExpression &&
                        std::string_view(MaterialShadingModelToString(MaterialShadingModel::FromExpression)) == "FromExpression",
                        "MaterialShadingModel::FromExpression string conversion round-trip failed");

            // Schema v1 preservation check (plain DefaultLit without v2 fields stays version 1 without ShadingModels)
            MaterialGraphDocument v1Doc = MaterialGraph::Create("PlainV1");
            v1Doc.Nodes.clear();
            v1Doc.ShadingModel = "DefaultLit";
            v1Doc.SurfaceType = "Opaque";
            v1Doc.CullMode = "Back";
            v1Doc.DepthWrite = true;
            v1Doc.Nodes.push_back(MakePBRMasterWithShadingModel(1ull, false, false, false));
            std::string v1Text;
            MaterialGraphDiagnostic v1Diag{};
            ok &= Check(MaterialGraph::Serialize(v1Doc, v1Text, &v1Diag), "Serialize plain DefaultLit failed");
            ok &= Check(v1Text.find("schemaVersion: 1") != std::string::npos &&
                        v1Text.find("ShadingModels") == std::string::npos,
                        "Plain DefaultLit graph must remain schemaVersion 1 without ShadingModels block");

            // Schema v2 FromExpression serialize/deserialize round-trip (preserving declared order & SemanticKey)
            const auto splitDoc = BuildSplitFromExpressionGraph(
                "TwoModelFromExpr",
                {"DefaultLit", "ClearCoat"},
                "DefaultLit",
                "ClearCoat",
                true,
                false);
            std::string v2Text;
            MaterialGraphDiagnostic diag{};
            ok &= Check(MaterialGraph::Serialize(splitDoc, v2Text, &diag),
                        "Serialize 2-model FromExpression failed: " + diag.Message);
            ok &= Check(v2Text.find("schemaVersion: 2") != std::string::npos &&
                        v2Text.find("shadingModel: \"FromExpression\"") != std::string::npos &&
                        v2Text.find("ShadingModels") != std::string::npos,
                        "Serialized FromExpression graph missing schema v2 / ShadingModels");

            MaterialGraphDocument decoded{};
            ok &= Check(MaterialGraph::Parse(v2Text, decoded, &diag),
                        "Parse FromExpression failed: " + diag.Message);
            ok &= Check(decoded.SchemaVersion == 2u &&
                        decoded.ShadingModel == "FromExpression" &&
                        decoded.ShadingModels.size() == 2u &&
                        decoded.ShadingModels[0] == "DefaultLit" &&
                        decoded.ShadingModels[1] == "ClearCoat",
                        "Decoded FromExpression document mismatch");

            MaterialGraphIR irA{};
            ok &= Check(MaterialGraph::Validate(decoded, irA, &diag),
                        "Validate FromExpression failed: " + diag.Message);
            ok &= Check(irA.ShadingModel == "FromExpression" &&
                        irA.ShadingModels == decoded.ShadingModels &&
                        irA.SemanticKey.find("SE 2 DefaultLit ClearCoat") != std::string::npos,
                        "FromExpression IR / SemanticKey missing SE entries");

            // Compute VisBuffer eligibility stays true even when ClearCoat+Cloth or SubsurfaceProfile pins coexist
            MaterialGraphDocument dualDoc = BuildSplitFromExpressionGraph(
                "CoatClothFromExpr",
                {"DefaultLit", "ClearCoat", "Cloth"},
                "ClearCoat",
                "Cloth",
                true,
                false);
            MaterialGraphBindlessEligibility eligDual{};
            ok &= Check(MaterialGraphHLSL::EvaluateBindlessComputeEligibility(dualDoc, eligDual, &diag) && eligDual.Eligible,
                        "FromExpression {DefaultLit, ClearCoat, Cloth} must remain compute-VisBuffer eligible: " + eligDual.Reason);

            MaterialGraphDocument subsurfDoc = BuildSplitFromExpressionGraph(
                "CharFromExpr",
                {"DefaultLit", "SubsurfaceProfile"},
                "DefaultLit",
                "SubsurfaceProfile",
                false,
                true);
            MaterialGraphBindlessEligibility eligSubsurf{};
            ok &= Check(MaterialGraphHLSL::EvaluateBindlessComputeEligibility(subsurfDoc, eligSubsurf, &diag) && eligSubsurf.Eligible,
                        "FromExpression {DefaultLit, SubsurfaceProfile} must remain compute-VisBuffer eligible: " + eligSubsurf.Reason);

            // Rejections
            auto expectFail = [&](const MaterialGraphDocument& bad, const char* label) {
                MaterialGraphIR badIr{};
                MaterialGraphDiagnostic badDiag{};
                const bool okBad = MaterialGraph::Validate(bad, badIr, &badDiag);
                ok &= Check(!okBad, std::string("Expected validation failure for ") + label);
            };
            {
                auto d = splitDoc; d.ShadingModels.clear(); expectFail(d, "empty ShadingModels");
            }
            {
                auto d = splitDoc;
                d.ShadingModels = {"DefaultLit", "ClearCoat", "Cloth", "SubsurfaceProfile", "Eye"};
                expectFail(d, ">4 ShadingModels");
            }
            {
                auto d = splitDoc; d.ShadingModels = {"ClearCoat", "Clearcoat"}; expectFail(d, "duplicate ClearCoat/Clearcoat");
            }
            {
                auto d = splitDoc; d.ShadingModels = {"DefaultLit", "Unlit"}; expectFail(d, "unknown/unlit model in ShadingModels");
            }
            {
                auto d = splitDoc;
                for (auto& inp : d.Nodes[0].Inputs) {
                    if (inp.Name == "ShadingModel") inp.Name = "Removed";
                }
                d.Nodes[0].Inputs.pop_back();
                d.Connections.erase(
                    std::remove_if(d.Connections.begin(), d.Connections.end(),
                                   [](const MaterialGraphConnection& c) { return c.To.NodeID == 1ull && c.To.Pin == "ShadingModel"; }),
                    d.Connections.end());
                expectFail(d, "missing ShadingModel pin on PBRMasterOutput");
            }
            {
                auto d = v1Doc;
                d.ShadingModels = {"DefaultLit"};
                expectFail(d, "DefaultLit with non-empty ShadingModels");
            }
            {
                auto d = v1Doc;
                d.Nodes[0].Inputs.push_back(MakePin("ShadingModel", MaterialValueType::Float, {1.0f}));
                expectFail(d, "DefaultLit with ShadingModel pin on PBRMasterOutput");
            }
        }

        // 3. HLSL codegen & DXC compile (DXIL + SPIR-V) for 2-model and 4-model FromExpression graphs
        {
            auto& compiler = RHI::RHIShaderCompiler::Get();
            ok &= Check(compiler.Init(), "RHIShaderCompiler::Init failed");
            const std::filesystem::path shaderDir = std::filesystem::path(KITE_SOURCE_DIR) / "Engine" / "Resources" / "Shaders";

            const auto twoDoc = BuildSplitFromExpressionGraph(
                "Compile2", {"DefaultLit", "ClearCoat"}, "DefaultLit", "ClearCoat", true, false);
            const auto fourDoc = BuildFourModelFromExpressionGraph();

            auto verifyGraphHLSLCompile = [&](const MaterialGraphDocument& doc, const char* tag, bool expect4Models) {
                MaterialHLSLSource forwardSrc{}, visComputeSrc{};
                MaterialGraphDiagnostic d{};
                MaterialGraphBindlessEligibility elig{};
                ok &= Check(MaterialGraphHLSL::Lower(doc, forwardSrc, &d) &&
                            MaterialGraphHLSL::LowerBindlessCompute(doc, visComputeSrc, &elig, &d) &&
                            elig.Eligible,
                            std::string(tag) + ": MaterialGraphHLSL lowering failed: " + d.Message);
                ok &= Check(!forwardSrc.UsesDualCoatAndSheen && !visComputeSrc.UsesDualCoatAndSheen,
                            std::string(tag) + ": FromExpression must clear UsesDualCoatAndSheen");
                ok &= Check(forwardSrc.SurfaceFunction.find("surface.ShadingModelID = mg_selectedShadingId;") != std::string::npos &&
                            forwardSrc.SurfaceFunction.find("mg_rawShadingId == 2u") != std::string::npos,
                            std::string(tag) + ": Generated HLSL missing static ShadingModelID switch");
                if (expect4Models) {
                    ok &= Check(forwardSrc.SurfaceFunction.find("mg_rawShadingId == 3u") != std::string::npos &&
                                forwardSrc.SurfaceFunction.find("mg_rawShadingId == 6u") != std::string::npos &&
                                forwardSrc.SurfaceFunction.find("mg_rawShadingId == 7u") == std::string::npos,
                                "4-model FromExpression HLSL must emit only declared 1/2/3/6 IDs");
                }

                // Wrap generated KiteEvaluateMaterial inside a minimal compute shader verifying both DXIL and SPIR-V compile
                const std::string testShader =
                    "struct MaterialSurface {\n"
                    "    float3 BaseColor; float Metallic; float Roughness;\n"
                    "    float3 Normal; float3 Emission; float AO;\n"
                    "    float Clearcoat; float ClearcoatRoughness; float Anisotropy; float AnisotropyRotation;\n"
                    "    float3 SheenColor; float SheenRoughness; float3 SubsurfaceColor; float SubsurfaceRadius;\n"
                    "    float3 AbsorptionColor; float IOR; float Dispersion; uint FeatureFlags;\n"
                    "    float Opacity; float RefractionStrength; float Thickness; float3 RefractionTint;\n"
                    "    uint SurfaceType; float Specular; float MicroShadowStrength; float SpecularAAStrength;\n"
                    "    float PixelDepthOffset; uint ShadingModelID; uint SubsurfaceProfileIndex;\n"
                    "};\n" +
                    forwardSrc.Declarations + "\n" +
                    forwardSrc.SurfaceFunction + "\n"
                    "RWStructuredBuffer<uint> u_DummyOut : register(u0, space0);\n"
                    "[numthreads(1, 1, 1)]\n"
                    "void CSMain(uint3 tid : SV_DispatchThreadID) {\n"
                    "    MaterialSurface s = KiteEvaluateMaterial(float2(0.25, 0.75));\n"
                    "    u_DummyOut[0] = s.ShadingModelID;\n"
                    "}\n";
                RHI::RHIShaderCompileResult dxilRes, spvRes;
                ok &= Check(CompileHLSLCompute(testShader, tag, "CSMain", RHI::RHIShaderFormat::DXIL, shaderDir, dxilRes) &&
                            CompileHLSLCompute(testShader, tag, "CSMain", RHI::RHIShaderFormat::SPIRV, shaderDir, spvRes),
                            std::string(tag) + ": DXIL/SPIR-V compile failed");
            };

            verifyGraphHLSLCompile(twoDoc, "FromExpr2", false);
            verifyGraphHLSLCompile(fourDoc, "FromExpr4", true);
            compiler.Shutdown();
        }

        std::cout << (ok ? "[PASS] TestCpuEnergyCompAndFromExpression\n" : "[FAIL] TestCpuEnergyCompAndFromExpression\n");
        return ok;
    }

    const char* kWhiteFurnaceComputeHLSL = R"(
#include "RayTracingCommon.hlsli"

Texture2D<float4> u_TestBRDFLUT : register(t0, space0);

// Output layout: 50 * 5 floats = 250 floats + 4 RT test floats = 254 floats
// Per (ri * 5 + vi) block of 5 floats:
//   [0] = DefaultLit conductor (F0 = 1.0), compensation ON
//   [1] = DefaultLit dielectric (F0 = 0.04), compensation ON
//   [2] = ClearCoat (coatStrength = 1.0, base conductor F0 = 1.0), compensation ON
//   [3] = DefaultLit conductor (F0 = 1.0), compensation OFF
//   [4] = GGX single-scatter E_ss from BRDF LUT
RWStructuredBuffer<float> u_Results : register(u0, space1);

float2 SampleTestBRDFLUT(float NdotV, float roughness) {
    float fx = saturate(NdotV) * 128.0 - 0.5;
    float fy = saturate(roughness) * 128.0 - 0.5;
    int x0 = clamp(int(floor(fx)), 0, 127);
    int y0 = clamp(int(floor(fy)), 0, 127);
    int x1 = min(x0 + 1, 127);
    int y1 = min(y0 + 1, 127);
    float tx = saturate(fx - float(x0));
    float ty = saturate(fy - float(y0));
    float2 c00 = u_TestBRDFLUT.Load(int3(x0, y0, 0)).rg;
    float2 c10 = u_TestBRDFLUT.Load(int3(x1, y0, 0)).rg;
    float2 c01 = u_TestBRDFLUT.Load(int3(x0, y1, 0)).rg;
    float2 c11 = u_TestBRDFLUT.Load(int3(x1, y1, 0)).rg;
    return lerp(lerp(c00, c10, tx), lerp(c01, c11, tx), ty);
}

float RadicalInverseVdC(uint bits) {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10;
}

float3 ImportanceSampleGGXDir(float2 xi, float3 N, float roughness) {
    float a = roughness * roughness;
    float phi = 2.0 * KITE_SHADING_PI * xi.x;
    float cosTheta = sqrt(max(0.0, (1.0 - xi.y) / max(1.0 + (a * a - 1.0) * xi.y, 1e-6)));
    float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));
    float3 H = float3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);
    float3 up = abs(N.z) < 0.999 ? float3(0, 0, 1) : float3(1, 0, 0);
    float3 T = normalize(cross(up, N));
    float3 B = cross(N, T);
    return normalize(T * H.x + B * H.y + N * H.z);
}

[numthreads(5, 10, 1)]
void CSSweep(uint3 tid : SV_DispatchThreadID) {
    uint vi = tid.x;
    uint ri = tid.y;
    if (vi >= 5u || ri >= 10u) return;

    static const float kNdotVs[5] = { 0.15, 0.35, 0.55, 0.75, 0.95 };
    float NdotV = kNdotVs[vi];
    float roughness = lerp(0.05, 1.0, float(ri) / 9.0);
    float3 N = float3(0.0, 0.0, 1.0);
    float3 V = float3(sqrt(max(0.0, 1.0 - NdotV * NdotV)), 0.0, NdotV);

    float2 lut = SampleTestBRDFLUT(NdotV, roughness);
    float Ess = clamp(lut.x + lut.y, 0.05, 1.0);
    float3 compCond = KiteComputeGGXEnergyCompensation(float3(1.0, 1.0, 1.0), Ess, true);
    float3 compDiel = KiteComputeGGXEnergyCompensation(float3(0.04, 0.04, 0.04), Ess, true);
    float  coatComp = KiteComputeClearcoatEnergyCompensation(Ess, true);
    float  coatDirAlbedo = saturate((0.04 * lut.x + lut.y) * coatComp);
    float3 dielSpecAlb = min((float3(0.04, 0.04, 0.04) * lut.x + lut.y) * compDiel, float3(1.0, 1.0, 1.0));

    float sumCondOn = 0.0;
    float sumCondOff = 0.0;
    float sumDielOn = 0.0;
    float sumCoatOn = 0.0;

    const uint kSamples = 4096u;
    for (uint s = 0u; s < kSamples; ++s) {
        float2 xi = float2(float(s) / float(kSamples), RadicalInverseVdC(s));
        float3 H = ImportanceSampleGGXDir(xi, N, roughness);
        float VdotH = saturate(dot(V, H));
        float3 L = normalize(2.0 * VdotH * H - V);
        float NdotL = saturate(dot(N, L));
        float NdotH = saturate(dot(N, H));
        if (NdotL > 0.0 && NdotH > 0.0 && VdotH > 0.0) {
            float D = KiteDistributionGGX(N, H, roughness);
            float pdf = max(D * NdotH / max(4.0 * VdotH, 1e-6), 1e-6);

            float3 outDiff = 0.0, condOnSpec = 0.0, condOffSpec = 0.0;
            KiteEvaluateStandardDirectBRDF(N, V, L, float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0), roughness, compCond, outDiff, condOnSpec);
            sumCondOn += condOnSpec.r / pdf;

            KiteEvaluateStandardDirectBRDF(N, V, L, float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0), roughness, float3(1.0, 1.0, 1.0), outDiff, condOffSpec);
            sumCondOff += condOffSpec.r / pdf;

            float3 dDiff = 0.0, dSpec = 0.0;
            KiteEvaluateStandardDirectBRDF(N, V, L, float3(0.0, 0.0, 0.0), float3(0.04, 0.04, 0.04), roughness, compDiel, dDiff, dSpec);
            sumDielOn += dSpec.r / pdf;

            float3 dummyDiff = float3(0.0, 0.0, 0.0);
            float3 coatSpec = condOnSpec;
            ApplyClearcoatSplit(dummyDiff, coatSpec, N, V, L, NdotL, 1.0, roughness, 1.0, coatComp, coatDirAlbedo);
            sumCoatOn += coatSpec.r / pdf;
        }
    }

    uint baseIdx = (ri * 5u + vi) * 5u;
    u_Results[baseIdx + 0u] = sumCondOn / float(kSamples);
    // White furnace dielectric = directional specular albedo (GGX) + energy-balanced diffuse complement (1 - specAlb)
    u_Results[baseIdx + 1u] = (sumDielOn / float(kSamples)) + (1.0 - dielSpecAlb.r);
    u_Results[baseIdx + 2u] = sumCoatOn / float(kSamples);
    u_Results[baseIdx + 3u] = sumCondOff / float(kSamples);
    u_Results[baseIdx + 4u] = Ess;

    if (vi == 0u && ri == 0u) {
        KiteRTHitSurface hit = KiteMakeEmptyRTHitSurface();
        hit.Hit = true;
        hit.WorldNormal = float3(0.0, 0.0, 1.0);
        hit.Albedo = float4(1.0, 1.0, 1.0, 1.0);
        hit.Metallic = 1.0;
        hit.Roughness = 0.95;
        float3 testV = normalize(float3(sqrt(1.0 - 0.35 * 0.35), 0.0, 0.35));
        float3 testL = normalize(float3(-sqrt(1.0 - 0.35 * 0.35), 0.0, 0.35));
        float3 rtDiffOn = 0.0, rtSpecOn = 0.0, rtDiffOff = 0.0, rtSpecOff = 0.0;
        KiteEvaluateRTHitBRDF(hit, testV, testL, true, rtDiffOn, rtSpecOn);
        KiteEvaluateRTHitBRDF(hit, testV, testL, false, rtDiffOff, rtSpecOff);
        u_Results[250u] = rtSpecOn.r;
        u_Results[251u] = rtSpecOff.r;
        u_Results[252u] = rtDiffOn.r;
        u_Results[253u] = rtDiffOff.r;
    }
}
)";

    bool CreateCorrelatedBRDFLUT(RHI::RHIDevice& device, std::shared_ptr<RHI::RHITexture>& outLUT) {
        constexpr uint32_t kSize = 128u;
        auto tex = std::make_shared<RHI::RHITexture>();
        RHI::RHITextureDesc desc{};
        desc.Width = kSize;
        desc.Height = kSize;
        desc.Format = RHI::RHITextureFormat::RGBA16_FLOAT;
        desc.Usage = RHI::RHITextureUsage::ShaderResource;
        desc.DebugName = "S11BRDFLUT128";
        if (!tex->Init(desc)) return false;

        std::vector<uint16_t> pixels(static_cast<size_t>(kSize) * kSize * 4u, 0u);
        for (uint32_t y = 0u; y < kSize; ++y) {
            const float r = (static_cast<float>(y) + 0.5f) / static_cast<float>(kSize);
            for (uint32_t x = 0u; x < kSize; ++x) {
                const float nv = (static_cast<float>(x) + 0.5f) / static_cast<float>(kSize);
                const glm::vec2 rg = IntegrateCorrelatedGGXBRDF(nv, r, 1024u);
                const size_t idx = (static_cast<size_t>(y) * kSize + x) * 4u;
                pixels[idx + 0u] = FloatToHalfBits(rg.x);
                pixels[idx + 1u] = FloatToHalfBits(rg.y);
                pixels[idx + 2u] = 0u;
                pixels[idx + 3u] = FloatToHalfBits(1.0f);
            }
        }

        nri::TextureSubresourceUploadDesc sub{};
        sub.slices = pixels.data();
        sub.sliceNum = 1u;
        sub.rowPitch = kSize * 4u * sizeof(uint16_t);
        sub.slicePitch = static_cast<uint32_t>(pixels.size() * sizeof(uint16_t));
        nri::TextureUploadDesc up{};
        up.subresources = &sub;
        up.texture = tex->GetNative();
        up.planes = nri::PlaneBits::COLOR;
        up.after.access = nri::AccessBits::SHADER_RESOURCE;
        up.after.layout = nri::Layout::SHADER_RESOURCE;
        up.after.stages = nri::StageBits::COMPUTE_SHADER | nri::StageBits::FRAGMENT_SHADER;
        if (device.UploadData(&up, 1u, nullptr, 0u) != nri::Result::SUCCESS) return false;
        outLUT = std::move(tex);
        return true;
    }

    bool CreateWhiteCubemap(RHI::RHIDevice& device, std::shared_ptr<RHI::RHITexture>& outCube, const char* name) {
        constexpr uint32_t kSize = 16u;
        auto tex = std::make_shared<RHI::RHITexture>();
        const auto desc = RHI::RHITextureDesc::Cubemap(kSize, 1u, RHI::RHITextureFormat::RGBA16_FLOAT, name);
        if (!tex->Init(desc)) return false;

        const uint16_t oneHalf = FloatToHalfBits(1.0f);
        std::vector<uint16_t> facePixels(static_cast<size_t>(kSize) * kSize * 4u, oneHalf);
        std::array<nri::TextureSubresourceUploadDesc, 6u> subs{};
        for (uint32_t f = 0u; f < 6u; ++f) {
            subs[f].slices = facePixels.data();
            subs[f].sliceNum = 1u;
            subs[f].rowPitch = kSize * 4u * sizeof(uint16_t);
            subs[f].slicePitch = static_cast<uint32_t>(facePixels.size() * sizeof(uint16_t));
        }
        nri::TextureUploadDesc up{};
        up.subresources = subs.data();
        up.texture = tex->GetNative();
        up.planes = nri::PlaneBits::COLOR;
        up.after.access = nri::AccessBits::SHADER_RESOURCE;
        up.after.layout = nri::Layout::SHADER_RESOURCE;
        up.after.stages = nri::StageBits::COMPUTE_SHADER | nri::StageBits::FRAGMENT_SHADER;
        if (device.UploadData(&up, 1u, nullptr, 0u) != nri::Result::SUCCESS) return false;
        outCube = std::move(tex);
        return true;
    }

    void CleanupGpuSubsystems() {
        RHI::RHIBindlessRegistry::Get().Shutdown();
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool TestGpuEnergyCompAndFromExpression(RHI::RHIType backend, const char* tag) {
        auto& device = RHI::RHIDevice::Get();
        RHI::RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = backend;
        devDesc.AllowFallback = false;
        devDesc.Headless = true;
        devDesc.EnableValidation = true;
        if (!device.Init(devDesc)) {
            std::cerr << "[WARN] Headless " << tag << " unavailable; skipping\n";
            return true;
        }
        JobSystem::Init();
        auto& shaderComp = RHI::RHIShaderCompiler::Get();
        const std::filesystem::path shaderDir = std::filesystem::path(KITE_SOURCE_DIR) / "Engine" / "Resources" / "Shaders";
        RHI::RHIShaderLibrary::Get().SetShaderRootDirectory(shaderDir.string());
        if (!Check(shaderComp.Init(), std::string(tag) + ": RHIShaderCompiler::Init failed")) {
            CleanupGpuSubsystems();
            return false;
        }

        const uint64_t valBefore = RHI::GetRHIValidationErrorCount();
        bool ok = true;
        const RHI::RHIShaderFormat shaderFmt =
            (backend == RHI::RHIType::Vulkan) ? RHI::RHIShaderFormat::SPIRV : RHI::RHIShaderFormat::DXIL;

        std::shared_ptr<RHI::RHITexture> brdfLUT, whiteIrr, whitePref;
        ok &= Check(CreateCorrelatedBRDFLUT(device, brdfLUT) &&
                    CreateWhiteCubemap(device, whiteIrr, "S11WhiteIrr") &&
                    CreateWhiteCubemap(device, whitePref, "S11WhitePref"),
                    std::string(tag) + ": BRDF LUT / white cubemap init failed");

        // ---------------------------------------------------------------------
        // Test A: Compute White-Furnace Sweep (50 cells) + RT BRDF Energy Comp
        // ---------------------------------------------------------------------
        if (brdfLUT && whiteIrr && whitePref) {
            bool okA = true;
            RHI::RHIShaderCompileResult sweepRes{};
            okA &= Check(CompileHLSLCompute(kWhiteFurnaceComputeHLSL, "WhiteFurnaceSweep.hlsl", "CSSweep", shaderFmt, shaderDir, sweepRes),
                         std::string(tag) + ": Test A compute compile failed");
            if (okA) {
                const auto layoutDesc = sweepRes.Reflection.BuildPipelineLayoutDesc(0u);
                RHI::RHIPipelineLayout layout;
                okA &= Check(layout.Init(layoutDesc) && layoutDesc.DescriptorSets.size() == 2u,
                             std::string(tag) + ": Test A pipeline layout failed");

                RHI::RHIDescriptorPool pool;
                RHI::RHIDescriptorPoolDesc pdesc{};
                pdesc.MaxDescriptorSets = 4u;
                pdesc.MaxTextures = 4u;
                pdesc.MaxStorageStructuredBuffers = 4u;
                okA &= Check(pool.Init(pdesc), std::string(tag) + ": Test A descriptor pool init failed");

                constexpr uint32_t kResultFloats = 254u;
                RHI::RHIBuffer outBuf, rbBuf;
                okA &= Check(outBuf.Init(RHI::RHIBufferDesc::Structured(kResultFloats, sizeof(float), true, RHI::RHIMemoryLocation::Device, "S11WFSweepOut")),
                             std::string(tag) + ": Test A outBuf init failed");
                RHI::RHIBufferDesc rbDesc{};
                rbDesc.Size = kResultFloats * sizeof(float);
                rbDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
                rbDesc.DebugName = "S11WFSweepRB";
                okA &= Check(rbBuf.Init(rbDesc), std::string(tag) + ": Test A rbBuf init failed");

                nri::DescriptorSet* set0 = pool.AllocateDescriptorSet(layout, 0u);
                nri::DescriptorSet* set1 = pool.AllocateDescriptorSet(layout, 1u);
                nri::Pipeline* pso = RHI::RHIPipelineCache::Get().GetOrCreateComputePipeline({ &layout, sweepRes.Bytecode });
                okA &= Check(set0 != nullptr && set1 != nullptr && pso != nullptr,
                             std::string(tag) + ": Test A sets/PSO init failed");

                if (okA) {
                    const std::array<nri::Descriptor*, 1> srvLut = { brdfLUT->GetSRV() };
                    const std::array<nri::Descriptor*, 1> uavRes = { outBuf.GetUAV() };
                    okA &= Check(pool.UpdateTextureRange(set0, 0u, 0u, srvLut) &&
                                 pool.UpdateBufferRange(set1, 0u, 0u, uavRes),
                                 std::string(tag) + ": Test A descriptor updates failed");

                    RHI::RHICommandBuffer cmd;
                    okA &= Check(cmd.Init(device.GetGraphicsQueue()) && cmd.Begin(),
                                 std::string(tag) + ": Test A cmd begin failed");
                    if (okA) {
                        cmd.KeepAlive(brdfLUT->AcquireLease());
                        cmd.KeepAlive(outBuf.AcquireLease());
                        cmd.KeepAlive(rbBuf.AcquireLease());
                        cmd.TransitionBuffer(outBuf.GetNative(), RHI::RHIAccess::None, RHI::RHIAccess::ShaderResourceStorage);
                        cmd.SetPipelineLayout(nri::BindPoint::COMPUTE, layout);
                        pool.Bind(cmd.GetNative());
                        RHI::RHIDescriptorPool::BindDescriptorSet(cmd.GetNative(), 0u, set0, nri::BindPoint::COMPUTE);
                        RHI::RHIDescriptorPool::BindDescriptorSet(cmd.GetNative(), 1u, set1, nri::BindPoint::COMPUTE);
                        cmd.SetPipeline(pso);
                        cmd.Dispatch(1u, 1u, 1u);
                        cmd.TransitionBuffer(outBuf.GetNative(), RHI::RHIAccess::ShaderResourceStorage, RHI::RHIAccess::CopySource);
                        cmd.CopyBuffer(*rbBuf.GetNative(), 0ull, *outBuf.GetNative(), 0ull, kResultFloats * sizeof(float));
                        cmd.TransitionBuffer(outBuf.GetNative(), RHI::RHIAccess::CopySource, RHI::RHIAccess::ShaderResourceStorage);
                        okA &= Check(cmd.End() && cmd.Submit() && device.WaitIdle(),
                                     std::string(tag) + ": Test A execute/wait failed");
                    }

                    if (okA) {
                        const auto* vals = static_cast<const float*>(rbBuf.Map());
                        okA &= Check(vals != nullptr, std::string(tag) + ": Test A readback map failed");
                        if (vals) {
                            float minCond = 10.0f, maxCond = 0.0f;
                            float minDiel = 10.0f, maxDiel = 0.0f;
                            float minCoat = 10.0f, maxCoat = 0.0f;
                            float minOffRough = 10.0f;
                            for (uint32_t ri = 0u; ri < 10u; ++ri) {
                                for (uint32_t vi = 0u; vi < 5u; ++vi) {
                                    const uint32_t b = (ri * 5u + vi) * 5u;
                                    const float cOn = vals[b + 0u];
                                    const float dOn = vals[b + 1u];
                                    const float kOn = vals[b + 2u];
                                    const float cOff = vals[b + 3u];
                                    minCond = (std::min)(minCond, cOn); maxCond = (std::max)(maxCond, cOn);
                                    minDiel = (std::min)(minDiel, dOn); maxDiel = (std::max)(maxDiel, dOn);
                                    minCoat = (std::min)(minCoat, kOn); maxCoat = (std::max)(maxCoat, kOn);
                                    if (ri == 9u && vi <= 2u) {
                                        minOffRough = (std::min)(minOffRough, cOff);
                                    }
                                    okA &= Check(cOn >= 0.97f && cOn <= 1.01f,
                                                 std::string(tag) + ": Cond white furnace out of [0.97,1.01] ri=" + std::to_string(ri) +
                                                 " vi=" + std::to_string(vi) + " val=" + std::to_string(cOn));
                                    okA &= Check(dOn >= 0.97f && dOn <= 1.01f,
                                                 std::string(tag) + ": Diel white furnace out of [0.97,1.01] ri=" + std::to_string(ri) +
                                                 " vi=" + std::to_string(vi) + " val=" + std::to_string(dOn));
                                    okA &= Check(kOn >= 0.97f && kOn <= 1.01f,
                                                 std::string(tag) + ": ClearCoat white furnace out of [0.97,1.01] ri=" + std::to_string(ri) +
                                                 " vi=" + std::to_string(vi) + " val=" + std::to_string(kOn));
                                }
                            }
                            const float rtSpecOn = vals[250u];
                            const float rtSpecOff = vals[251u];
                            std::cout << "[WHITE_FURNACE] " << tag
                                      << " Cond=[" << std::fixed << std::setprecision(4) << minCond << "," << maxCond
                                      << "] Diel=[" << minDiel << "," << maxDiel
                                      << "] Coat=[" << minCoat << "," << maxCoat
                                      << "] UncompRoughMin=" << minOffRough
                                      << " RTSpecOn/Off=" << rtSpecOn << "/" << rtSpecOff << "\n";
                            okA &= Check(minOffRough < 0.55f, std::string(tag) + ": Uncompensated rough conductor drop expected < 0.55");
                            okA &= Check(std::isfinite(rtSpecOn) && std::isfinite(rtSpecOff) &&
                                         rtSpecOff > 1e-4f && rtSpecOn > rtSpecOff * 1.5f,
                                         std::string(tag) + ": RayTracingCommon KiteEvaluateRTHitBRDF energy comp ratio < 1.5x");
                            rbBuf.Unmap();
                        }
                    }
                }
                outBuf.Shutdown();
                rbBuf.Shutdown();
                pool.Shutdown();
                layout.Shutdown();
            }
            ok &= okA;
        }

        // ---------------------------------------------------------------------
        // Test B & Test C via RenderService (White-IBL toggle + FromExpression VisBuffer routing/parity)
        // ---------------------------------------------------------------------
        auto& svc = RenderService::Get();
        if (!Check(svc.Init(), std::string(tag) + ": RenderService::Init failed")) {
            CleanupGpuSubsystems();
            return false;
        }

        // Release our local LUT/cubemap shared_ptrs cleanly at end; Renderer holds its own refs via SetIBLMaps
        if (brdfLUT && whiteIrr && whitePref) {
            auto* renderer = svc.GetSceneRendererForTest();
            ok &= Check(renderer != nullptr, std::string(tag) + ": GetSceneRendererForTest null");
            if (renderer) {
                renderer->SetIBLMaps(whiteIrr, whitePref, brdfLUT);
                renderer->SetUseIBL(true);
            }

            constexpr uint32_t kW = 128u, kH = 128u;
            RHI::RHITexture colTex, depTex;
            auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S11LiveCol");
            colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
            ok &= Check(colTex.Init(colDesc) &&
                        depTex.Init(RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S11LiveDep")),
                        std::string(tag) + ": Test B/C RT init failed");

            auto sphereMesh = RHI::RHIMesh::CreateSphere(1.0f, 24u, 32u);
            auto cubeMesh = RHI::RHIMesh::CreateCube(4.0f);
            RHI::RHIMaterialDesc roughMetalDesc{};
            roughMetalDesc.Name = "S11RoughMetal";
            roughMetalDesc.ShadingModel = RHI::RHIShadingModel::SolidColor;
            roughMetalDesc.BaseColor = {1.0f, 1.0f, 1.0f, 1.0f};
            roughMetalDesc.Metallic = 1.0f;
            roughMetalDesc.Roughness = 0.95f;
            auto roughMetalMat = std::make_shared<RHI::RHIMaterial>(roughMetalDesc);

            // Test B: Rough metal sphere under uniform white IBL with EnableGGXEnergyCompensation true vs false
            {
                bool okB = true;
                RenderWorld iblWorld{};
                RenderDirectionalLight iblLight{};
                iblLight.Direction = glm::normalize(glm::vec3(0.0f, -1.0f, 0.0f));
                iblLight.Color = {1.0f, 1.0f, 1.0f};
                iblLight.Intensity = 0.0f;
                iblLight.AmbientIntensity = 1.0f;
                iblWorld.DirectionalLight = iblLight;
                iblWorld.Skybox.Authored = true;
                iblWorld.Skybox.Enabled = true;
                iblWorld.Skybox.EnvironmentLighting = true;
                iblWorld.Skybox.Type = 1;
                iblWorld.Skybox.HDRPath.clear();
                iblWorld.Skybox.Intensity = 1.0f;
                iblWorld.Skybox.Exposure = 1.0f;

                RenderMeshRecord mr{};
                mr.NativeMesh = sphereMesh;
                mr.NativeView = sphereMesh->CaptureView();
                RenderMaterialRecord matR{};
                matR.RHIMaterialAsset = roughMetalMat;
                matR.MaterialUUID = 531101ull;
                matR.PatternMode = 3;
                matR.AlbedoColor = {1.0f, 1.0f, 1.0f, 1.0f};
                matR.Metallic = 1.0f;
                matR.Roughness = 0.95f;
                RenderMeshInstance inst{};
                inst.EntityID = 531101u;
                inst.StableUUID = 531101ull;
                inst.WorldTransform = glm::mat4(1.0f);
                inst.PrevWorldTransform = glm::mat4(1.0f);
                iblWorld.EmplaceMeshInstance(inst, mr, matR);

                PerspectiveCamera cam;
                cam.SetPerspective(45.0f, 1.0f, 0.1f, 50.0f);
                cam.SetViewMatrix(glm::lookAt(glm::vec3(0.0f, 0.0f, 3.2f), glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f)),
                                  glm::vec3(0.0f, 0.0f, 3.2f));

                auto renderSphere = [&](bool compOn, uint64_t viewKey, std::vector<uint8_t>& outPx) -> bool {
                    ViewRequest req{};
                    req.Kind = RenderViewKind::Main;
                    req.Width = kW;
                    req.Height = kH;
                    req.Camera = cam;
                    req.Settings = TestSupport::MakeMinimalRenderSettings();
                    req.Settings.EnableShadows = false;
                    req.Settings.EnableSkybox = true;
                    req.Settings.EnableToneMapping = true;
                    req.Settings.ToneMappingMode = 3; // Linear Bypass
                    req.Settings.Gamma = 1.0f;
                    req.Settings.UseExactSRGBOETF = false;
                    req.Settings.Exposure = 1.0f;
                    req.Settings.GeometryRouteMode = GeometryVisibilityMode::CPUForward;
                    req.Settings.EnableGGXEnergyCompensation = compOn;
                    req.ColorTarget = &colTex;
                    req.DepthTarget = &depTex;
                    req.CameraCut = true;
                    req.ViewInstanceKey = viewKey;
                    const auto res = svc.RenderView(iblWorld, req);
                    if (!res.Success) return false;
                    device.WaitIdle();
                    return ReadbackRGBA8Image(device, colTex, outPx);
                };

                std::vector<uint8_t> onPx, offPx;
                okB &= Check(renderSphere(true, 0x531101ull, onPx) && renderSphere(false, 0x531102ull, offPx),
                             std::string(tag) + ": Test B white-IBL sphere render failed");
                if (okB) {
                    auto centerMeanLum = [&](const std::vector<uint8_t>& px) {
                        double sum = 0.0;
                        uint32_t cnt = 0u;
                        for (uint32_t y = 56u; y < 72u; ++y) {
                            for (uint32_t x = 56u; x < 72u; ++x) {
                                const size_t i = (static_cast<size_t>(y) * kW + x) * 4u;
                                sum += (static_cast<double>(px[i]) + static_cast<double>(px[i + 1u]) + static_cast<double>(px[i + 2u])) / (3.0 * 255.0);
                                ++cnt;
                            }
                        }
                        return cnt ? (sum / static_cast<double>(cnt)) : 0.0;
                    };
                    const double meanOn = centerMeanLum(onPx);
                    const double meanOff = centerMeanLum(offPx);
                    std::cout << "[WHITE_IBL_SPHERE] " << tag << " High(CompON)=" << std::fixed << std::setprecision(4)
                              << meanOn << " Low(CompOFF)=" << meanOff << " ratio=" << (meanOff > 1e-4 ? meanOn / meanOff : 0.0) << "\n";
                    okB &= Check(meanOn >= 0.90 && meanOn <= 1.02 && meanOn > meanOff * 1.25,
                                 std::string(tag) + ": Test B rough metallic white-IBL toggle check failed");
                }
                ok &= okB;
            }

            // Test C: FromExpression MaterialGraph VisBuffer tile routing + Forward/Vis parity
            {
                bool okC = true;
                const std::filesystem::path tempAssetRoot =
                    std::filesystem::temp_directory_path() / ("KiteFromExprTest_" + std::string(tag));
                std::error_code ec;
                std::filesystem::remove_all(tempAssetRoot, ec);
                std::filesystem::create_directories(tempAssetRoot / "Materials", ec);
                ScopedAssetDir assetScope(tempAssetRoot);

                const std::string coatRel = "Materials/FromExprCoatSplit.kiteasset";
                const std::string charRel = "Materials/FromExprCharSplit.kiteasset";
                auto writeDoc = [&](const MaterialGraphDocument& doc, const std::string& rel) {
                    std::string yaml;
                    MaterialGraphDiagnostic d{};
                    if (!MaterialGraph::Serialize(doc, yaml, &d)) return false;
                    return WriteTextFile(tempAssetRoot / rel, yaml);
                };
                okC &= Check(writeDoc(BuildSplitFromExpressionGraph("CoatSplit", {"DefaultLit", "ClearCoat"}, "DefaultLit", "ClearCoat", true, false), coatRel) &&
                             writeDoc(BuildSplitFromExpressionGraph("CharSplit", {"DefaultLit", "SubsurfaceProfile"}, "DefaultLit", "SubsurfaceProfile", false, true), charRel),
                             std::string(tag) + ": Test C serialize temp materials failed");

                PerspectiveCamera cam;
                cam.SetPerspective(50.0f, 1.0f, 0.1f, 50.0f);
                cam.SetPosition({ 0.0f, 0.0f, 4.0f });

                uint64_t frameNum = 10ull;
                auto runFromExprView = [&](const std::string& matRel, GeometryVisibilityMode route, uint64_t viewKey,
                                           std::vector<uint8_t>& outImg, VisDeferredTileTelemetry* outTelem, uint32_t* outCharTiles) -> bool {
                    RenderWorld w;
                    w.Skybox.Authored = true;
                    w.Skybox.Enabled = false;
                    w.Skybox.EnvironmentLighting = false;
                    RenderDirectionalLight sun{};
                    sun.Direction = glm::normalize(glm::vec3(-0.3f, -0.7f, -0.6f));
                    sun.Color = {1.0f, 0.96f, 0.92f};
                    sun.Intensity = 2.5f;
                    w.DirectionalLight = sun;

                    RenderMeshRecord mr{};
                    mr.NativeMesh = cubeMesh;
                    mr.NativeView = cubeMesh->CaptureView();
                    RenderMeshInstance inst{};
                    inst.EntityID = 531102u;
                    inst.StableUUID = 531102ull;
                    inst.WorldTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -1.0f));
                    inst.PrevWorldTransform = inst.WorldTransform;
                    RenderMaterialRecord matR{};
                    matR.MaterialPath = matRel;
                    matR.UseMaterialGraph = true;
                    matR.ContentRevision = 1ull;
                    w.EmplaceMeshInstance(inst, mr, matR);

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
                    req.Settings.EnableDeferredLightingTileBinning = (route == GeometryVisibilityMode::VisibilityIndexed);
                    req.ColorTarget = &colTex;
                    req.DepthTarget = &depTex;
                    req.ViewInstanceKey = viewKey;
                    for (uint32_t wIdx = 0u; wIdx < 3u; ++wIdx) {
                        req.CameraCut = (wIdx == 0u);
                        req.ProfilerFrameIndex = frameNum++;
                        const auto resWarm = svc.RenderView(w, req);
                        if (!resWarm.Success) return false;
                    }
                    req.CameraCut = false;
                    req.ProfilerFrameIndex = frameNum++;
                    const auto res = svc.RenderView(w, req);
                    if (!res.Success) return false;
                    device.WaitIdle();
                    if (outTelem && svc.GetSceneRendererForTest()) {
                        svc.GetSceneRendererForTest()->ReadbackLastDeferredTileTelemetry(*outTelem);
                    }
                    if (outCharTiles) {
                        *outCharTiles = svc.GetLastFrameDiagnostics().DeferredTileBinningTelemetry.CharacterTiles;
                    }
                    return ReadbackRGBA8Image(device, colTex, outImg);
                };

                // 1) {DefaultLit, ClearCoat} parity + Simple & Extended tile queues
                std::vector<uint8_t> fwdPx, visPx;
                VisDeferredTileTelemetry coatTelem{};
                uint32_t coatChar = 0u;
                okC &= Check(runFromExprView(coatRel, GeometryVisibilityMode::CPUForward, 0x531110ull, fwdPx, nullptr, nullptr) &&
                             runFromExprView(coatRel, GeometryVisibilityMode::VisibilityIndexed, 0x531111ull, visPx, &coatTelem, &coatChar),
                             std::string(tag) + ": Test C DefaultLit/ClearCoat render failed");
                if (okC) {
                    const double psnr = ComputeImagePSNR_RGBA8(fwdPx, visPx);
                    std::cout << "[FROM_EXPR_PARITY] " << tag << " {DefaultLit,ClearCoat}: PSNR="
                              << std::fixed << std::setprecision(2) << psnr << " dB | Simple=" << coatTelem.SimpleTiles
                              << " Extended=" << coatTelem.ExtendedTiles << " Character=" << coatChar << "\n";
                    okC &= Check(psnr >= 45.0, std::string(tag) + ": Test C Forward vs VisBuffer PSNR < 45 dB");
                    okC &= Check(coatTelem.SimpleTiles > 0u && coatTelem.ExtendedTiles > 0u,
                                 std::string(tag) + ": Test C expected both SimpleTiles > 0 and ExtendedTiles > 0");
                }

                // 2) {DefaultLit, SubsurfaceProfile} Simple & Character tile queues
                std::vector<uint8_t> charVisPx;
                VisDeferredTileTelemetry charTelem{};
                uint32_t charTiles = 0u;
                okC &= Check(runFromExprView(charRel, GeometryVisibilityMode::VisibilityIndexed, 0x531112ull, charVisPx, &charTelem, &charTiles),
                             std::string(tag) + ": Test C DefaultLit/SubsurfaceProfile render failed");
                if (okC) {
                    std::cout << "[FROM_EXPR_CHAR] " << tag << " {DefaultLit,SubsurfaceProfile}: Simple=" << charTelem.SimpleTiles
                              << " Extended=" << charTelem.ExtendedTiles << " Character=" << charTiles << "\n";
                    okC &= Check(charTelem.SimpleTiles > 0u && charTiles > 0u,
                                 std::string(tag) + ": Test C expected both SimpleTiles > 0 and CharacterTiles > 0");
                }

                std::filesystem::remove_all(tempAssetRoot, ec);
                ok &= okC;
            }
            colTex.Shutdown();
            depTex.Shutdown();
        }

        brdfLUT.reset();
        whiteIrr.reset();
        whitePref.reset();
        ok &= Check(device.WaitIdle(), std::string(tag) + ": WaitIdle failed");
        ok &= Check(RHI::GetRHIValidationErrorCount() == valBefore,
                    std::string(tag) + ": NRI validation errors detected");
        svc.Shutdown();
        CleanupGpuSubsystems();
        std::cout << (ok ? "[PASS] TestGpuEnergyCompAndFromExpression(" : "[FAIL] TestGpuEnergyCompAndFromExpression(") << tag << ")\n";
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

    RegisterCoreEngineSubsystems();
    auto& subsystems = EngineSubsystemRegistry::Get();
    std::string subErr;
    if (!Check(subsystems.InitAll(&subErr), "EngineSubsystemRegistry::InitAll failed: " + subErr)) {
        return 1;
    }

    bool ok = true;
    if (runCpu) {
        ok &= Check(TestCpuEnergyCompAndFromExpression(), "TestCpuEnergyCompAndFromExpression");
    }
    if (runGpu) {
        ok &= Check(TestGpuEnergyCompAndFromExpression(RHI::RHIType::Direct3D12, "D3D12"),
                    "TestGpuEnergyCompAndFromExpression(D3D12)");
        ok &= Check(TestGpuEnergyCompAndFromExpression(RHI::RHIType::Vulkan, "Vulkan"),
                    "TestGpuEnergyCompAndFromExpression(Vulkan)");
    }
    subsystems.ShutdownAll();
    return ok ? 0 : 1;
}
