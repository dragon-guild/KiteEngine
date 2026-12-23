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
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/ResolvedSurface.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/Types.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iomanip>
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

    struct ScopedAssetDir {
        std::filesystem::path Prev;
        explicit ScopedAssetDir(const std::filesystem::path& next) : Prev(FileSystem::GetAssetDirectory()) {
            FileSystem::SetAssetDirectory(next);
        }
        ~ScopedAssetDir() {
            FileSystem::SetAssetDirectory(Prev);
        }
    };

    MaterialGraphPin MakePin(std::string name, MaterialValueType type, std::vector<float> def = {}) {
        MaterialGraphPin p;
        p.Name = std::move(name);
        p.Type = type;
        if (!def.empty()) {
            p.Default = MaterialValue{ type, std::move(def) };
        }
        return p;
    }

    MaterialGraphDocument MakeTranslucentLitDoc(
        uint64_t id,
        std::string name,
        std::string translucencyLighting,
        bool renderAfterDOF,
        std::array<float, 3> baseColor,
        std::array<float, 3> emission,
        float opacity) {
        MaterialGraphDocument doc = MaterialGraph::Create(std::move(name));
        doc.Identity = id;
        doc.SchemaVersion = 2u;
        doc.Domain = "Surface";
        doc.ShadingModel = "DefaultLit";
        doc.SurfaceType = "Transparent";
        doc.BlendMode = "Translucent";
        doc.CullMode = "Back";
        doc.DepthWrite = false;
        doc.TranslucencyLighting = std::move(translucencyLighting);
        doc.RenderAfterDOF = renderAfterDOF;

        MaterialGraphNode outNode;
        outNode.ID = 1u;
        outNode.Type = "PBRMasterOutput";
        outNode.Inputs = {
            MakePin("BaseColor", MaterialValueType::Float3, { baseColor[0], baseColor[1], baseColor[2] }),
            MakePin("Metallic", MaterialValueType::Float, { 0.0f }),
            MakePin("Roughness", MaterialValueType::Float, { 0.5f }),
            MakePin("Normal", MaterialValueType::Float3, { 0.0f, 0.0f, 1.0f }),
            MakePin("Emission", MaterialValueType::Float3, { emission[0], emission[1], emission[2] }),
            MakePin("AO", MaterialValueType::Float, { 1.0f }),
            MakePin("Opacity", MaterialValueType::Float, { opacity })
        };
        doc.Nodes = { std::move(outNode) };
        return doc;
    }

    MaterialGraphDocument MakeVertexColorStripedTranslucentDoc(
        uint64_t id,
        std::string name,
        bool renderAfterDOF,
        float opacity) {
        MaterialGraphDocument doc = MaterialGraph::Create(std::move(name));
        doc.Identity = id;
        doc.SchemaVersion = 2u;
        doc.Domain = "Surface";
        doc.ShadingModel = "DefaultLit";
        doc.SurfaceType = "Transparent";
        doc.BlendMode = "Translucent";
        doc.CullMode = "Back";
        doc.DepthWrite = false;
        doc.TranslucencyLighting = "SurfaceForward";
        doc.RenderAfterDOF = renderAfterDOF;

        MaterialGraphNode vcol;
        vcol.ID = 10u;
        vcol.Type = "VertexColor";
        vcol.Outputs = {
            MakePin("rgba", MaterialValueType::Float4),
            MakePin("rgb", MaterialValueType::Float3),
            MakePin("r", MaterialValueType::Float),
            MakePin("g", MaterialValueType::Float),
            MakePin("b", MaterialValueType::Float),
            MakePin("a", MaterialValueType::Float)
        };

        MaterialGraphNode outNode;
        outNode.ID = 1u;
        outNode.Type = "PBRMasterOutput";
        outNode.Inputs = {
            MakePin("BaseColor", MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f }),
            MakePin("Metallic", MaterialValueType::Float, { 0.0f }),
            MakePin("Roughness", MaterialValueType::Float, { 1.0f }),
            MakePin("Normal", MaterialValueType::Float3, { 0.0f, 0.0f, 1.0f }),
            MakePin("Emission", MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f }),
            MakePin("AO", MaterialValueType::Float, { 1.0f }),
            MakePin("Opacity", MaterialValueType::Float, { opacity })
        };
        doc.Nodes = { std::move(vcol), std::move(outNode) };
        doc.Connections = { MaterialGraphConnection{ { 10u, "rgb" }, { 1u, "Emission" } } };
        return doc;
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
        rbDesc.DebugName = "S17ReadbackRGBA8";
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
        if (!cmd.SubmitAsync(tok, device.GetGraphicsQueue()) || !device.WaitForCompletion(tok, 8000u)) return false;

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

    double ComputePSNR(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
        if (a.size() != b.size() || a.empty()) return 0.0;
        const size_t n = a.size() / 4u;
        double mse = 0.0;
        for (size_t i = 0u; i < n; ++i) {
            for (size_t c = 0u; c < 3u; ++c) {
                const double diff = static_cast<double>(a[i * 4u + c]) - static_cast<double>(b[i * 4u + c]);
                mse += diff * diff;
            }
        }
        mse /= static_cast<double>(n * 3u);
        if (mse <= 1e-12) return 120.0;
        return 10.0 * std::log10((255.0 * 255.0) / mse);
    }

    std::shared_ptr<RHI::RHIMesh> CreateFrontQuadMesh(float halfW, float halfH) {
        std::vector<RHI::RHIVertex3D> verts(4u);
        const glm::vec3 n(0.0f, 0.0f, 1.0f);
        const glm::vec4 t(1.0f, 0.0f, 0.0f, 1.0f);
        const glm::vec4 c(1.0f, 1.0f, 1.0f, 1.0f);
        verts[0] = { {-halfW, -halfH, 0.0f}, n, t, {0.0f, 1.0f}, c };
        verts[1] = { { halfW, -halfH, 0.0f}, n, t, {1.0f, 1.0f}, c };
        verts[2] = { { halfW,  halfH, 0.0f}, n, t, {1.0f, 0.0f}, c };
        verts[3] = { {-halfW,  halfH, 0.0f}, n, t, {0.0f, 0.0f}, c };
        std::vector<uint32_t> indices = { 0u, 1u, 2u, 0u, 2u, 3u };
        auto mesh = std::make_shared<RHI::RHIMesh>();
        if (!mesh->Init(verts, indices, "S17FrontQuad")) return nullptr;
        return mesh;
    }

    std::shared_ptr<RHI::RHIMesh> CreateStripedQuadMesh(float halfW, float halfH, uint32_t stripeCount) {
        std::vector<RHI::RHIVertex3D> verts;
        std::vector<uint32_t> indices;
        verts.reserve(stripeCount * 4u);
        indices.reserve(stripeCount * 6u);
        const glm::vec3 n(0.0f, 0.0f, 1.0f);
        const glm::vec4 t(1.0f, 0.0f, 0.0f, 1.0f);
        for (uint32_t s = 0u; s < stripeCount; ++s) {
            const float x0 = -halfW + (2.0f * halfW * static_cast<float>(s)) / static_cast<float>(stripeCount);
            const float x1 = -halfW + (2.0f * halfW * static_cast<float>(s + 1u)) / static_cast<float>(stripeCount);
            const glm::vec4 c = (s % 2u == 0u) ? glm::vec4(1.0f, 1.0f, 1.0f, 1.0f) : glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
            const uint32_t base = static_cast<uint32_t>(verts.size());
            verts.push_back({ { x0, -halfH, 0.0f }, n, t, { 0.0f, 1.0f }, c });
            verts.push_back({ { x1, -halfH, 0.0f }, n, t, { 1.0f, 1.0f }, c });
            verts.push_back({ { x1,  halfH, 0.0f }, n, t, { 1.0f, 0.0f }, c });
            verts.push_back({ { x0,  halfH, 0.0f }, n, t, { 0.0f, 0.0f }, c });
            indices.push_back(base + 0u);
            indices.push_back(base + 1u);
            indices.push_back(base + 2u);
            indices.push_back(base + 0u);
            indices.push_back(base + 2u);
            indices.push_back(base + 3u);
        }
        auto mesh = std::make_shared<RHI::RHIMesh>();
        if (!mesh->Init(verts, indices, "S17StripedQuad")) return nullptr;
        return mesh;
    }

    double ComputeHorizontalEdgeContrast(const std::vector<uint8_t>& rgba,
                                         uint32_t w,
                                         uint32_t h,
                                         uint32_t x0,
                                         uint32_t x1,
                                         uint32_t y0,
                                         uint32_t y1) {
        x0 = std::min(x0, w - 2u);
        x1 = std::min(x1, w - 1u);
        y0 = std::min(y0, h - 1u);
        y1 = std::min(y1, h);
        if (x1 <= x0 + 1u || y1 <= y0) return 0.0;
        double sum = 0.0;
        uint64_t count = 0u;
        for (uint32_t y = y0; y < y1; ++y) {
            for (uint32_t x = x0; x + 1u < x1; ++x) {
                const size_t i0 = (static_cast<size_t>(y) * w + x) * 4u;
                const size_t i1 = (static_cast<size_t>(y) * w + (x + 1u)) * 4u;
                const double r0 = static_cast<double>(rgba[i0]) / 255.0;
                const double r1 = static_cast<double>(rgba[i1]) / 255.0;
                sum += std::abs(r1 - r0);
                ++count;
            }
        }
        return count > 0u ? (sum / static_cast<double>(count)) : 0.0;
    }

    std::array<double, 3> SampleRegionMeanRGB01(const std::vector<uint8_t>& rgba,
                                                uint32_t w,
                                                uint32_t h,
                                                uint32_t x0,
                                                uint32_t x1,
                                                uint32_t y0,
                                                uint32_t y1) {
        x0 = std::min(x0, w - 1u);
        x1 = std::min(x1, w);
        y0 = std::min(y0, h - 1u);
        y1 = std::min(y1, h);
        std::array<double, 3> sum{ 0.0, 0.0, 0.0 };
        uint64_t count = 0u;
        for (uint32_t y = y0; y < y1; ++y) {
            for (uint32_t x = x0; x < x1; ++x) {
                const size_t idx = (static_cast<size_t>(y) * w + x) * 4u;
                sum[0] += static_cast<double>(rgba[idx + 0u]) / 255.0;
                sum[1] += static_cast<double>(rgba[idx + 1u]) / 255.0;
                sum[2] += static_cast<double>(rgba[idx + 2u]) / 255.0;
                ++count;
            }
        }
        if (count == 0u) return sum;
        return { sum[0] / count, sum[1] / count, sum[2] / count };
    }

    bool TestCpuTranslucencyLightingAndAfterDOF() {
        bool ok = true;

        // 1. TranslucencyLightingMode enum string roundtrip
        ok &= Check(std::string(TranslucencyLightingModeToString(TranslucencyLightingMode::SurfaceForward)) == "SurfaceForward",
                    "TranslucencyLightingModeToString SurfaceForward mismatch");
        ok &= Check(std::string(TranslucencyLightingModeToString(TranslucencyLightingMode::VolumetricNonDirectional)) == "VolumetricNonDirectional",
                    "TranslucencyLightingModeToString VolumetricNonDirectional mismatch");
        ok &= Check(StringToTranslucencyLightingMode("VolumetricNonDirectional") == TranslucencyLightingMode::VolumetricNonDirectional,
                    "StringToTranslucencyLightingMode VolumetricNonDirectional mismatch");
        ok &= Check(StringToTranslucencyLightingMode("SurfaceForward") == TranslucencyLightingMode::SurfaceForward,
                    "StringToTranslucencyLightingMode SurfaceForward mismatch");

        // 2. Schema v2 roundtrip, SemanticKey & CompilerKey sensitivity, HLSL lowering
        {
            const MaterialGraphDocument docBase = MakeTranslucentLitDoc(
                531701ull, "M_S17_SurfaceFwd", "SurfaceForward", false,
                { 0.7f, 0.7f, 0.7f }, { 0.0f, 0.0f, 0.0f }, 0.35f);
            MaterialGraphDocument docVol = MakeTranslucentLitDoc(
                531702ull, "M_S17_VolNonDir", "VolumetricNonDirectional", true,
                { 0.7f, 0.7f, 0.7f }, { 0.0f, 0.0f, 0.0f }, 0.35f);

            std::string yamlVol;
            MaterialGraphDiagnostic diag{};
            ok &= Check(MaterialGraph::Serialize(docVol, yamlVol, &diag),
                        "Serialize VolumetricNonDirectional + RenderAfterDOF failed: " + diag.Message);
            MaterialGraphDocument parsed{};
            ok &= Check(MaterialGraph::Parse(yamlVol, parsed, &diag),
                        "Parse VolumetricNonDirectional + RenderAfterDOF failed: " + diag.Message);
            ok &= Check(parsed.SchemaVersion == 2u &&
                        parsed.TranslucencyLighting == "VolumetricNonDirectional" &&
                        parsed.RenderAfterDOF,
                        "Schema v2 roundtrip lost TranslucencyLighting or RenderAfterDOF");

            MaterialGraphDocument parsedToggleDOF = parsed;
            parsedToggleDOF.RenderAfterDOF = false;
            MaterialGraphDocument parsedToggleLit = parsedToggleDOF;
            parsedToggleLit.TranslucencyLighting = "SurfaceForward";

            MaterialGraphIR irVol{}, irToggleDOF{}, irSurfaceFwd{};
            ok &= Check(MaterialGraph::Validate(parsed, irVol, &diag), "Validate Vol failed");
            ok &= Check(MaterialGraph::Validate(parsedToggleDOF, irToggleDOF, &diag), "Validate ToggleDOF failed");
            ok &= Check(MaterialGraph::Validate(parsedToggleLit, irSurfaceFwd, &diag), "Validate SurfaceFwd failed");

            ok &= Check(irVol.SemanticKey != irToggleDOF.SemanticKey,
                        "RenderAfterDOF must alter SemanticKey");
            ok &= Check(irToggleDOF.SemanticKey != irSurfaceFwd.SemanticKey,
                        "TranslucencyLighting must alter SemanticKey");
            ok &= Check(irVol.TranslucencyLighting == "VolumetricNonDirectional" && irVol.RenderAfterDOF,
                        "MaterialGraphIR missing TranslucencyLighting or RenderAfterDOF");

            MaterialHLSLSource hlslBase{}, hlslVol{};
            ok &= Check(MaterialGraphHLSL::Lower(docBase, hlslBase, &diag), "Lower Base failed");
            ok &= Check(MaterialGraphHLSL::Lower(parsed, hlslVol, &diag), "Lower Vol failed");

            ok &= Check(hlslBase.TranslucencyLighting == TranslucencyLightingMode::SurfaceForward && !hlslBase.RenderAfterDOF,
                        "MaterialHLSLSource base metadata mismatch");
            ok &= Check(hlslVol.TranslucencyLighting == TranslucencyLightingMode::VolumetricNonDirectional && hlslVol.RenderAfterDOF,
                        "MaterialHLSLSource vol metadata mismatch");
            ok &= Check(hlslVol.CompilerKey != hlslBase.CompilerKey,
                        "TranslucencyLighting must alter CompilerKey");
            ok &= Check(hlslVol.SurfaceFunction.find("KITE_TRANSLUCENCY_VOLUMETRIC_NON_DIRECTIONAL") != std::string::npos,
                        "HLSL missing KITE_TRANSLUCENCY_VOLUMETRIC_NON_DIRECTIONAL define");
            ok &= Check(hlslBase.SurfaceFunction.find("KITE_TRANSLUCENCY_VOLUMETRIC_NON_DIRECTIONAL") == std::string::npos,
                        "SurfaceForward HLSL unexpectedly emitted KITE_TRANSLUCENCY_VOLUMETRIC_NON_DIRECTIONAL");
        }

        // 3. ResolvedSurface packing & Flags.y bit 1 encoding
        {
            RHI::RHIMaterialDesc volDesc{};
            volDesc.SurfaceType = SurfaceType::Transparent;
            volDesc.DepthWrite = false;
            volDesc.TranslucencyLighting = TranslucencyLightingMode::VolumetricNonDirectional;
            volDesc.RenderAfterDOF = true;
            volDesc.SubsurfaceProfileIndex = 5u;
            volDesc.MaterialShadingModel = MaterialShadingModel::SubsurfaceProfile;
            volDesc.SubsurfaceOpacity = 0.5f;

            const auto resolvedVol = MaterialResolver::Resolve(RHI::RHIMaterial(volDesc));
            ok &= Check(resolvedVol.Valid &&
                        resolvedVol.TranslucencyLighting == TranslucencyLightingMode::VolumetricNonDirectional &&
                        resolvedVol.RenderAfterDOF,
                        "MaterialResolver did not preserve VolumetricNonDirectional / RenderAfterDOF");
            const auto constsVol = resolvedVol.ToMaterialConstants();
            ok &= Check((constsVol.Flags.y & 1u) != 0u, "Flags.y bit 0 corrupted");
            ok &= Check((constsVol.Flags.y & 2u) != 0u, "Flags.y bit 1 not set for VolumetricNonDirectional");
            ok &= Check(((constsVol.Flags.y >> 8u) & 0x3Fu) == 5u, "SubsurfaceProfileIndex corrupted in Flags.y");
            ok &= Check(((constsVol.Flags.y >> 16u) & 0x1Fu) == 6u, "ShadingModel corrupted in Flags.y");

            RHI::RHIMaterialDesc opaqueDesc = volDesc;
            opaqueDesc.SurfaceType = SurfaceType::Opaque;
            opaqueDesc.DepthWrite = true;
            const auto resolvedOpaque = MaterialResolver::Resolve(RHI::RHIMaterial(opaqueDesc));
            ok &= Check((resolvedOpaque.ToMaterialConstants().Flags.y & 2u) == 0u,
                        "Opaque material must not set VolumetricNonDirectional flag bit");
        }

        // 4. SeparateTranslucency hardware blend descriptors
        {
            const auto sepTrans = RHI::RHIBlendAttachmentDesc::SeparateTranslucency(SurfaceType::Transparent);
            ok &= Check(sepTrans.BlendEnabled &&
                        sepTrans.SrcColor == nri::BlendFactor::SRC_ALPHA &&
                        sepTrans.DstColor == nri::BlendFactor::ONE_MINUS_SRC_ALPHA &&
                        sepTrans.SrcAlpha == nri::BlendFactor::ZERO &&
                        sepTrans.DstAlpha == nri::BlendFactor::ONE_MINUS_SRC_ALPHA,
                        "SeparateTranslucency(Transparent) blend factors mismatch");

            const auto sepComp = RHI::RHIBlendAttachmentDesc::SeparateTranslucencyComposite();
            ok &= Check(sepComp.BlendEnabled &&
                        sepComp.SrcColor == nri::BlendFactor::ONE &&
                        sepComp.DstColor == nri::BlendFactor::SRC_ALPHA &&
                        sepComp.SrcAlpha == nri::BlendFactor::ZERO &&
                        sepComp.DstAlpha == nri::BlendFactor::ONE,
                        "SeparateTranslucencyComposite blend factors mismatch");
        }

        std::cout << (ok ? "[PASS] TestCpuTranslucencyLightingAndAfterDOF\n" : "[FAIL] TestCpuTranslucencyLightingAndAfterDOF\n");
        return ok;
    }

    void CleanupGpuSubsystems() {
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool TestGpuTranslucencyLightingAndAfterDOF(RHI::RHIType backend,
                                                const char* tag,
                                                bool enableValidation,
                                                std::vector<uint8_t>* outVolRGBA,
                                                std::vector<uint8_t>* outAfterDOFRGBA) {
        std::cout << "[S17_GPU] Starting " << tag << "\n";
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

        const std::filesystem::path tempRoot =
            std::filesystem::temp_directory_path() / (std::string("kite_s17_translucency_") + tag);
        std::error_code ec;
        std::filesystem::remove_all(tempRoot, ec);
        std::filesystem::create_directories(tempRoot, ec);
        ScopedAssetDir scopedDir(tempRoot);

        auto saveDoc = [&](const char* fileName, const MaterialGraphDocument& doc) -> bool {
            MaterialGraphDiagnostic diag{};
            if (!MaterialGraph::Save(tempRoot / fileName, doc, &diag)) {
                std::cerr << "[FAIL] Save " << fileName << ": " << diag.Message << "\n";
                return false;
            }
            return true;
        };

        ok &= saveDoc("M_SurfFwdLayer.kiteasset", MakeTranslucentLitDoc(
            531710ull, "M_SurfFwdLayer", "SurfaceForward", false,
            { 0.40f, 0.40f, 0.40f }, { 0.0f, 0.0f, 0.0f }, 0.10f));
        ok &= saveDoc("M_VolNonDirLayer.kiteasset", MakeTranslucentLitDoc(
            531711ull, "M_VolNonDirLayer", "VolumetricNonDirectional", false,
            { 0.40f, 0.40f, 0.40f }, { 0.0f, 0.0f, 0.0f }, 0.10f));
        ok &= saveDoc("M_StripeBeforeDOF.kiteasset", MakeVertexColorStripedTranslucentDoc(
            531712ull, "M_StripeBeforeDOF", false, 0.90f));
        ok &= saveDoc("M_StripeAfterDOF.kiteasset", MakeVertexColorStripedTranslucentDoc(
            531713ull, "M_StripeAfterDOF", true, 0.90f));
        if (!ok) {
            std::filesystem::remove_all(tempRoot, ec);
            svc.Shutdown();
            CleanupGpuSubsystems();
            return false;
        }

        constexpr uint32_t kW = 256u, kH = 256u;
        RHI::RHITexture colTex, depTex;
        auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S17Col");
        colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
        ok &= Check(colTex.Init(colDesc) &&
                    depTex.Init(RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S17Dep")),
                    std::string(tag) + ": RenderTarget init failed");

        auto quadFull = CreateFrontQuadMesh(10.0f, 10.0f);
        auto quadStripe = CreateStripedQuadMesh(1.5f, 1.8f, 12u);
        auto quadOccluder = CreateFrontQuadMesh(0.16f, 0.16f);
        ok &= Check(quadFull && quadStripe && quadOccluder, std::string(tag) + ": Mesh init failed");

        PerspectiveCamera cam;
        cam.SetPerspective(45.0f, 1.0f, 0.1f, 50.0f);
        cam.SetPosition({ 0.0f, 0.0f, 4.0f });

        auto addMesh = [&](RenderWorld& w,
                           uint32_t entityId,
                           const std::shared_ptr<RHI::RHIMesh>& mesh,
                           const glm::vec3& pos,
                           const std::optional<RHI::RHIMaterialDesc>& builtinDesc,
                           const char* graphPath) {
            const uint32_t meshIdx = static_cast<uint32_t>(w.MeshTable.size());
            RenderMeshRecord meshRec{};
            meshRec.NativeMesh = mesh;
            meshRec.NativeView = mesh->CaptureView();
            w.MeshTable.push_back(std::move(meshRec));
            const uint32_t matIdx = static_cast<uint32_t>(w.MaterialTable.size());
            RenderMaterialRecord matRec{};
            if (graphPath) {
                matRec.MaterialPath = graphPath;
                matRec.UseMaterialGraph = true;
                MaterialGraphDocument loaded{};
                if (MaterialGraph::Load(tempRoot / graphPath, loaded)) {
                    RHI::RHIMaterialDesc rdesc{};
                    rdesc.SurfaceType = StringToSurfaceType(!loaded.BlendMode.empty() ? loaded.BlendMode : loaded.SurfaceType);
                    rdesc.CullMode = StringToCullMode(loaded.CullMode);
                    rdesc.DepthWrite = loaded.DepthWrite;
                    rdesc.TranslucencyLighting = StringToTranslucencyLightingMode(loaded.TranslucencyLighting);
                    rdesc.SortPriority = loaded.SortPriority;
                    rdesc.RenderAfterDOF = loaded.RenderAfterDOF;
                    matRec.TranslucencyLighting = rdesc.TranslucencyLighting;
                    matRec.SortPriority = rdesc.SortPriority;
                    matRec.RenderAfterDOF = rdesc.RenderAfterDOF;
                    matRec.RHIMaterialAsset = std::make_shared<RHI::RHIMaterial>(rdesc);
                }
            } else if (builtinDesc) {
                matRec.RHIMaterialAsset = std::make_shared<RHI::RHIMaterial>(*builtinDesc);
                matRec.SortPriority = builtinDesc->SortPriority;
                matRec.TranslucencyLighting = builtinDesc->TranslucencyLighting;
                matRec.RenderAfterDOF = builtinDesc->RenderAfterDOF;
            }
            w.MaterialTable.push_back(std::move(matRec));
            RenderMeshInstance inst{};
            inst.EntityID = entityId;
            inst.WorldTransform = glm::translate(glm::mat4(1.0f), pos);
            inst.MeshIndex = meshIdx;
            inst.MaterialIndex = matIdx;
            inst.CastsShadows = false;
            w.Meshes.push_back(inst);
        };

        auto baseSettings = [&]() {
            SceneRenderSettings s = TestSupport::MakeMinimalRenderSettings();
            s.EnableShadows = false;
            s.EnableVirtualShadowMaps = false;
            s.EnableTAA = false;
            s.EnableSkybox = false;
            s.EnableVolumetricFog = false;
            s.EnableToneMapping = true;
            s.ToneMappingMode = 3; // Linear bypass
            s.Gamma = 1.0f;
            s.UseExactSRGBOETF = false;
            s.Exposure = 1.0f;
            s.GeometryRouteMode = GeometryVisibilityMode::VisibilityIndexed;
            s.EnableBindlessMaterials = true;
            return s;
        };

        uint64_t frameNum = 10ull;

        // ---------------------------------------------------------------------
        // GPU Test 1: [VOLUMETRIC_NON_DIRECTIONAL_LIGHTING_AND_COST]
        // ---------------------------------------------------------------------
        {
            auto buildParticleFieldWorld = [&](const char* layerMatPath,
                                               float ambientIntensity,
                                               float sunIntensity,
                                               float pointLightIntensity,
                                               float fogIntensity) {
                RenderWorld w;
                RenderDirectionalLight sun{};
                sun.Direction = glm::normalize(glm::vec3(0.3f, 0.8f, 0.5f));
                sun.Color = glm::vec3(1.0f, 0.95f, 0.9f);
                sun.Intensity = sunIntensity;
                sun.AmbientIntensity = ambientIntensity;
                sun.CastsShadows = false;
                w.DirectionalLight = sun;

                if (pointLightIntensity > 0.0f) {
                    for (uint32_t li = 0u; li < 6u; ++li) {
                        RenderPointLight pl{};
                        pl.EntityID = 500u + li;
                        const float angle = static_cast<float>(li) * 1.0471975f;
                        pl.Position = glm::vec3(std::cos(angle) * 3.0f, std::sin(angle) * 2.0f, -2.0f);
                        pl.Color = glm::vec3(1.0f, 0.85f, 0.7f);
                        pl.Intensity = pointLightIntensity;
                        pl.Radius = 14.0f;
                        w.PointLights.push_back(pl);
                    }
                }

                if (fogIntensity > 0.0f) {
                    RenderVolumetricFog fog{};
                    fog.Enabled = true;
                    fog.Density = 0.03f;
                    fog.HeightFalloff = 0.01f;
                    fog.Color = glm::vec3(0.85f, 0.90f, 1.0f);
                    fog.MaxDistance = 60.0f;
                    fog.Intensity = fogIntensity;
                    w.VolumetricFog = fog;
                }

                RHI::RHIMaterialDesc bg{};
                bg.SurfaceType = SurfaceType::Opaque;
                bg.ShadingModel = RHI::RHIShadingModel::SolidColor;
                bg.MaterialShadingModel = MaterialShadingModel::Unlit;
                bg.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
                bg.EmissiveColor = glm::vec3(0.01f, 0.01f, 0.01f);
                bg.EmissiveIntensity = 1.0f;
                bg.Specular = 0.0f;
                bg.Roughness = 1.0f;
                addMesh(w, 10u, quadFull, { 0.0f, 0.0f, -8.0f }, bg, nullptr);

                constexpr uint32_t kLayerCount = 24u;
                for (uint32_t i = 0u; i < kLayerCount; ++i) {
                    const float z = -6.5f + static_cast<float>(i) * 0.22f;
                    addMesh(w, 100u + i, quadFull, { 0.0f, 0.0f, z }, std::nullopt, layerMatPath);
                }
                return w;
            };

            auto runFieldPass = [&](const char* matPath,
                                    float ambient,
                                    float sun,
                                    float pointLight,
                                    float fogInt,
                                    uint64_t viewKey,
                                    uint32_t timedFrames,
                                    double& outAvgMs,
                                    std::vector<uint8_t>& outPixels) -> bool {
                RenderWorld w = buildParticleFieldWorld(matPath, ambient, sun, pointLight, fogInt);
                SceneRenderSettings s = baseSettings();
                s.EnableVolumetricFog = (fogInt > 0.0f);
                if (!enableValidation && backend == RHI::RHIType::Direct3D12) {
                    // Avoid pre-existing WDDM D3D12 FroxelFogPass AsyncCompute TDR during unvalidated timing runs;
                    // validated CTest runs keep default EnableAsyncCompute = true.
                    s.EnableAsyncCompute = false;
                }
                s.Exposure = 0.35f;

                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = kW;
                req.Height = kH;
                req.Camera = cam;
                req.Settings = s;
                req.ColorTarget = &colTex;
                req.DepthTarget = &depTex;
                req.ViewInstanceKey = viewKey;

                constexpr uint32_t kWarmup = 4u;
                for (uint32_t i = 0u; i < kWarmup; ++i) {
                    req.CameraCut = (i == 0u);
                    req.ProfilerFrameIndex = frameNum++;
                    if (!svc.RenderView(w, req).Success) return false;
                }
                if (!device.WaitIdle(15000u)) return false;

                const auto t0 = std::chrono::steady_clock::now();
                for (uint32_t i = 0u; i < timedFrames; ++i) {
                    req.CameraCut = false;
                    req.ProfilerFrameIndex = frameNum++;
                    if (!svc.RenderView(w, req).Success) return false;
                }
                if (!device.WaitIdle(15000u)) return false;
                const auto t1 = std::chrono::steady_clock::now();
                outAvgMs = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(timedFrames);
                if (!ReadbackRGBA8Image(device, colTex, outPixels)) return false;
                svc.GetSceneRendererForTest()->RetireView(viewKey);
                return true;
            };

            double surfMs = 0.0, volMs = 0.0, volFroxelMs = 0.0, volLowMs = 0.0;
            std::vector<uint8_t> surfRGBA, volRGBA, volFroxelRGBA, volLowRGBA;
            ok &= Check(runFieldPass("M_SurfFwdLayer.kiteasset", 0.35f, 0.8f, 4.0f, 0.25f, 0x531701ull, 12u, surfMs, surfRGBA),
                        std::string(tag) + ": SurfaceForward particle field failed");
            ok &= Check(runFieldPass("M_VolNonDirLayer.kiteasset", 0.35f, 0.8f, 4.0f, 0.25f, 0x531702ull, 12u, volMs, volRGBA),
                        std::string(tag) + ": VolumetricNonDirectional particle field failed");
            ok &= Check(runFieldPass("M_VolNonDirLayer.kiteasset", 0.02f, 0.0f, 4.0f, 0.25f, 0x531704ull, 2u, volFroxelMs, volFroxelRGBA),
                        std::string(tag) + ": VolumetricNonDirectional froxel-lit field failed");
            ok &= Check(runFieldPass("M_VolNonDirLayer.kiteasset", 0.02f, 0.0f, 0.0f, 0.0f, 0x531703ull, 2u, volLowMs, volLowRGBA),
                        std::string(tag) + ": VolumetricNonDirectional low-light field failed");

            const auto surfMean = SampleRegionMeanRGB01(surfRGBA, kW, kH, 64u, 192u, 64u, 192u);
            const auto volMean = SampleRegionMeanRGB01(volRGBA, kW, kH, 64u, 192u, 64u, 192u);
            const auto volFroxelMean = SampleRegionMeanRGB01(volFroxelRGBA, kW, kH, 64u, 192u, 64u, 192u);
            const auto volLowMean = SampleRegionMeanRGB01(volLowRGBA, kW, kH, 64u, 192u, 64u, 192u);
            const double volLum = 0.2126 * volMean[0] + 0.7152 * volMean[1] + 0.0722 * volMean[2];
            const double volFroxelLum = 0.2126 * volFroxelMean[0] + 0.7152 * volFroxelMean[1] + 0.0722 * volFroxelMean[2];
            const double volLowLum = 0.2126 * volLowMean[0] + 0.7152 * volLowMean[1] + 0.0722 * volLowMean[2];
            const double surfLum = 0.2126 * surfMean[0] + 0.7152 * surfMean[1] + 0.0722 * surfMean[2];

            std::cout << "[VOLUMETRIC_NON_DIRECTIONAL] " << tag
                      << " volLum=" << std::fixed << std::setprecision(4) << volLum
                      << " volFroxelLum=" << volFroxelLum
                      << " volLowLum=" << volLowLum
                      << " surfLum=" << surfLum
                      << " volMs=" << std::setprecision(2) << volMs
                      << " surfMs=" << surfMs << "\n";

            ok &= Check(volLum > volLowLum + 0.05 && volFroxelLum > volLowLum + 0.02,
                        std::string(tag) + ": VolumetricNonDirectional did not respond cleanly to ambient + froxel lighting");
            ok &= Check(volMs <= surfMs * 1.05,
                        std::string(tag) + ": VolumetricNonDirectional frame cost unexpectedly exceeded SurfaceForward");

            if (outVolRGBA) {
                *outVolRGBA = std::move(volRGBA);
            }
        }

        // ---------------------------------------------------------------------
        // GPU Test 2: [RENDER_AFTER_DOF_SHARPNESS_AND_OCCLUSION]
        // ---------------------------------------------------------------------
        {
            RenderWorld w;
            RenderDirectionalLight sun{};
            sun.Direction = glm::normalize(glm::vec3(0.0f, 0.5f, 1.0f));
            sun.Intensity = 0.0f;
            sun.AmbientIntensity = 0.2f;
            sun.CastsShadows = false;
            w.DirectionalLight = sun;

            RHI::RHIMaterialDesc bg{};
            bg.SurfaceType = SurfaceType::Opaque;
            bg.ShadingModel = RHI::RHIShadingModel::SolidColor;
            bg.MaterialShadingModel = MaterialShadingModel::Unlit;
            bg.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
            bg.EmissiveColor = glm::vec3(0.08f, 0.08f, 0.08f);
            bg.EmissiveIntensity = 1.0f;
            bg.Specular = 0.0f;
            bg.Roughness = 1.0f;
            addMesh(w, 200u, quadFull, { 0.0f, 0.0f, -12.0f }, bg, nullptr);

            // Out-of-focus plane at z = -10.0 (14m from camera): Left = Before DOF, Right = After DOF
            addMesh(w, 201u, quadStripe, { -2.0f, 0.0f, -10.0f }, std::nullopt, "M_StripeBeforeDOF.kiteasset");
            addMesh(w, 202u, quadStripe, {  2.0f, 0.0f, -10.0f }, std::nullopt, "M_StripeAfterDOF.kiteasset");

            // Small foreground opaque green occluder at z = +1.0 (3m from camera) aligned with right quad center
            RHI::RHIMaterialDesc greenOcc = bg;
            greenOcc.EmissiveColor = glm::vec3(0.0f, 0.85f, 0.0f);
            addMesh(w, 203u, quadOccluder, { 2.0f * (3.0f / 14.0f), 0.0f, 1.0f }, greenOcc, nullptr);

            SceneRenderSettings s = baseSettings();
            s.EnableDepthOfField = true;
            s.DOFFocusDistance = 2.0f;
            s.DOFFocalLengthMm = 85.0f;
            s.DOFAperture = 1.4f;
            s.DOFMaxBlurRadiusPx = 16.0f;
            s.DOFSampleCount = 24u;

            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = s;
            req.ColorTarget = &colTex;
            req.DepthTarget = &depTex;
            req.ViewInstanceKey = 0x531710ull;

            bool rendered = true;
            for (uint32_t i = 0u; i < 2u; ++i) {
                req.CameraCut = (i == 0u);
                req.ProfilerFrameIndex = frameNum++;
                rendered &= svc.RenderView(w, req).Success;
                rendered &= device.WaitIdle(15000u);
            }
            std::vector<uint8_t> rgba;
            rendered &= ReadbackRGBA8Image(device, colTex, rgba);
            svc.GetSceneRendererForTest()->RetireView(0x531710ull);

            // Upper stripe ROI (avoids foreground center occluder at y=128):
            // Left before-DOF quad covers approx x=[60..110], Right after-DOF quad covers approx x=[146..196]
            const double leftContrast = ComputeHorizontalEdgeContrast(rgba, kW, kH, 60u, 110u, 94u, 114u);
            const double rightContrast = ComputeHorizontalEdgeContrast(rgba, kW, kH, 146u, 196u, 94u, 114u);
            // Center of foreground occluder projects to x ~ 172, y ~ 128
            const auto occCenter = SampleRegionMeanRGB01(rgba, kW, kH, 170u, 175u, 126u, 130u);

            std::cout << "[RENDER_AFTER_DOF] " << tag
                      << " beforeDOF_contrast=" << std::fixed << std::setprecision(4) << leftContrast
                      << " afterDOF_contrast=" << rightContrast
                      << " occRGB=(" << std::setprecision(3) << occCenter[0] << "," << occCenter[1] << "," << occCenter[2] << ")\n";

            ok &= Check(rendered && rightContrast >= leftContrast * 2.0 && rightContrast >= 0.05,
                        std::string(tag) + ": RenderAfterDOF quad did not stay significantly sharper than Before-DOF quad");
            ok &= Check(occCenter[1] > occCenter[0] + 0.35 && occCenter[1] > occCenter[2] + 0.35,
                        std::string(tag) + ": Foreground opaque geometry failed to depth-occlude RenderAfterDOF");

            if (outAfterDOFRGBA) {
                *outAfterDOFRGBA = std::move(rgba);
            }
        }

        colTex.Shutdown();
        depTex.Shutdown();
        std::filesystem::remove_all(tempRoot, ec);
        ok &= Check(device.WaitIdle(15000u), std::string(tag) + ": Final WaitIdle failed");
        ok &= Check(RHI::GetRHIValidationErrorCount() == valBefore,
                    std::string(tag) + ": NRI validation errors detected");
        svc.Shutdown();
        CleanupGpuSubsystems();
        std::cout << (ok ? "[PASS] TestGpuTranslucencyLightingAndAfterDOF(" : "[FAIL] TestGpuTranslucencyLightingAndAfterDOF(") << tag << ")\n";
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    bool runCpu = true;
    bool runGpu = true;
    bool enableValidation = true;
    bool runD3D12 = true;
    bool runVulkan = true;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--cpu-only") runGpu = false;
        else if (arg == "--gpu") runCpu = false;
        else if (arg == "--no-validation") enableValidation = false;
        else if (arg == "--backend" && (i + 1) < argc) {
            const std::string_view be(argv[++i]);
            runD3D12 = (be == "d3d12");
            runVulkan = (be == "vulkan");
        }
    }

    bool ok = true;
    if (runCpu) {
        ok &= Check(TestCpuTranslucencyLightingAndAfterDOF(), "TestCpuTranslucencyLightingAndAfterDOF");
    }
    if (runGpu) {
        std::vector<uint8_t> d3dVol, vkVol, d3dDOF, vkDOF;
        if (runD3D12) {
            ok &= Check(TestGpuTranslucencyLightingAndAfterDOF(
                            RHI::RHIType::Direct3D12, "D3D12", enableValidation, &d3dVol, &d3dDOF),
                        "TestGpuTranslucencyLightingAndAfterDOF(D3D12)");
        }
        if (runVulkan) {
            ok &= Check(TestGpuTranslucencyLightingAndAfterDOF(
                            RHI::RHIType::Vulkan, "Vulkan", enableValidation, &vkVol, &vkDOF),
                        "TestGpuTranslucencyLightingAndAfterDOF(Vulkan)");
        }
        if (runD3D12 && runVulkan && !d3dVol.empty() && !vkVol.empty()) {
            const double volPsnr = ComputePSNR(d3dVol, vkVol);
            std::cout << "[S17_VOL_CROSS_BACKEND] PSNR=" << std::fixed << std::setprecision(2) << volPsnr << " dB\n";
            ok &= Check(volPsnr >= 45.0, "D3D12 vs Vulkan VolumetricNonDirectional PSNR below 45 dB");
        }
        if (runD3D12 && runVulkan && !d3dDOF.empty() && !vkDOF.empty()) {
            const double dofPsnr = ComputePSNR(d3dDOF, vkDOF);
            std::cout << "[S17_DOF_CROSS_BACKEND] PSNR=" << std::fixed << std::setprecision(2) << dofPsnr << " dB\n";
            ok &= Check(dofPsnr >= 45.0, "D3D12 vs Vulkan RenderAfterDOF PSNR below 45 dB");
        }
    }
    return ok ? 0 : 1;
}
