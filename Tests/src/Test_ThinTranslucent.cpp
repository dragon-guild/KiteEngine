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

#include <Kite/BuiltinMasterMaterials.hpp>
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
#include <fstream>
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

    MaterialGraphDocument MakeGlassDoc(
        uint64_t id,
        std::string name,
        std::string shadingModel,
        std::string cullMode,
        bool renderAfterDOF,
        std::array<float, 3> baseColor,
        float roughness,
        float opacity,
        float ior,
        std::array<float, 3> transmittanceColor) {
        MaterialGraphDocument doc = MaterialGraph::Create(std::move(name));
        doc.Identity = id;
        doc.SchemaVersion = 2u;
        doc.Domain = "Surface";
        doc.ShadingModel = shadingModel;
        doc.SurfaceType = "Transparent";
        doc.BlendMode = "Translucent";
        doc.CullMode = std::move(cullMode);
        doc.DepthWrite = false;
        doc.TranslucencyLighting = "SurfaceForward";
        doc.RenderAfterDOF = renderAfterDOF;

        MaterialGraphNode outNode;
        outNode.ID = 1u;
        outNode.Type = "PBRMasterOutput";
        outNode.Inputs = {
            MakePin("BaseColor", MaterialValueType::Float3, { baseColor[0], baseColor[1], baseColor[2] }),
            MakePin("Metallic", MaterialValueType::Float, { 0.0f }),
            MakePin("Roughness", MaterialValueType::Float, { roughness }),
            MakePin("Normal", MaterialValueType::Float3, { 0.0f, 0.0f, 1.0f }),
            MakePin("Emission", MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f }),
            MakePin("AO", MaterialValueType::Float, { 1.0f }),
            MakePin("Opacity", MaterialValueType::Float, { opacity }),
            MakePin("Displacement", MaterialValueType::Float, { 0.0f }),
            MakePin("DisplacementMagnitude", MaterialValueType::Float, { 0.0f }),
            MakePin("DisplacementCenter", MaterialValueType::Float, { 0.5f }),
            MakePin("PixelDepthOffset", MaterialValueType::Float, { 0.0f }),
            MakePin("Specular", MaterialValueType::Float, { 0.5f }),
            MakePin("MicroShadowStrength", MaterialValueType::Float, { 0.0f }),
            MakePin("SpecularAAStrength", MaterialValueType::Float, { 0.25f })
        };
        if (shadingModel == "ThinTranslucent") {
            outNode.Inputs.push_back(MakePin("IOR", MaterialValueType::Float, { ior }));
            outNode.Inputs.push_back(MakePin("TransmittanceColor", MaterialValueType::Float3, {
                transmittanceColor[0], transmittanceColor[1], transmittanceColor[2]
            }));
        }
        doc.Nodes = { std::move(outNode) };
        return doc;
    }

    // Analytic CPU reference matching ThinTranslucentCommon.hlsli
    std::array<double, 3> EvaluateThinTransmittanceCPU(
        std::array<double, 3> transmittanceColor,
        double opacity,
        double metallic,
        double ior,
        double NdotV,
        double* outFresnel = nullptr) {
        const double clampedIOR = (ior > 1.0001) ? std::clamp(ior, 1.0001, 3.0) : 1.5;
        const double cosI = std::clamp(NdotV, 0.001, 1.0);
        const double sin2I = std::max(0.0, 1.0 - cosI * cosI);
        const double invEta = 1.0 / clampedIOR;
        const double cosT = std::sqrt(std::max(1.0 - invEta * invEta * sin2I, 0.05));
        const double pathLength = 1.0 / cosT;
        const double f0Root = (clampedIOR - 1.0) / (clampedIOR + 1.0);
        const double F0 = f0Root * f0Root;
        const double fresnel = F0 + (1.0 - F0) * std::pow(1.0 - cosI, 5.0);
        if (outFresnel) *outFresnel = fresnel;

        std::array<double, 3> out{};
        for (size_t c = 0; c < 3; ++c) {
            const double safeTint = std::clamp(transmittanceColor[c], 0.0, 1.0);
            const double tinted = (safeTint >= 1e-4) ? std::pow(safeTint, pathLength) : 0.0;
            out[c] = tinted * (1.0 - std::clamp(opacity, 0.0, 1.0)) *
                     (1.0 - std::clamp(metallic, 0.0, 1.0)) * std::clamp(1.0 - fresnel, 0.0, 1.0);
        }
        return out;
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
        rbDesc.DebugName = "S18ReadbackRGBA8";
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

    bool WritePPM(const std::filesystem::path& path, const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h) {
        std::ofstream out(path, std::ios::binary);
        if (!out) return false;
        out << "P6\n" << w << " " << h << "\n255\n";
        for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
            out.write(reinterpret_cast<const char*>(&rgba[i * 4u]), 3);
        }
        return static_cast<bool>(out);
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

    std::array<double, 3> SampleRegionMeanRGB01(
        const std::vector<uint8_t>& rgba,
        uint32_t w, uint32_t h,
        uint32_t x0, uint32_t x1, uint32_t y0, uint32_t y1) {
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

    std::array<double, 3> SampleRegionMaxRGB01(
        const std::vector<uint8_t>& rgba,
        uint32_t w, uint32_t h,
        uint32_t x0, uint32_t x1, uint32_t y0, uint32_t y1) {
        x0 = std::min(x0, w - 1u);
        x1 = std::min(x1, w);
        y0 = std::min(y0, h - 1u);
        y1 = std::min(y1, h);
        std::array<double, 3> best{ 0.0, 0.0, 0.0 };
        for (uint32_t y = y0; y < y1; ++y) {
            for (uint32_t x = x0; x < x1; ++x) {
                const size_t idx = (static_cast<size_t>(y) * w + x) * 4u;
                best[0] = std::max(best[0], static_cast<double>(rgba[idx + 0u]) / 255.0);
                best[1] = std::max(best[1], static_cast<double>(rgba[idx + 1u]) / 255.0);
                best[2] = std::max(best[2], static_cast<double>(rgba[idx + 2u]) / 255.0);
            }
        }
        return best;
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
        if (!mesh->Init(verts, indices, "S18FrontQuad")) return nullptr;
        return mesh;
    }

    // Gently arched cylinder-strip quad so normals sweep horizontally for specular + off-specular in one draw.
    std::shared_ptr<RHI::RHIMesh> CreateCurvedPaneMesh(float halfW, float halfH, float archDepth, uint32_t cols = 32u) {
        std::vector<RHI::RHIVertex3D> verts;
        std::vector<uint32_t> indices;
        verts.reserve((cols + 1u) * 2u);
        indices.reserve(cols * 6u);
        for (uint32_t i = 0u; i <= cols; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(cols);
            const float s = (u * 2.0f) - 1.0f; // [-1, 1]
            const float x = s * halfW;
            const float z = archDepth * (1.0f - s * s);
            const float dzdx = -2.0f * archDepth * s / std::max(halfW, 1e-4f);
            const glm::vec3 n = glm::normalize(glm::vec3(-dzdx, 0.0f, 1.0f));
            const glm::vec3 tg = glm::normalize(glm::vec3(1.0f, 0.0f, dzdx));
            verts.push_back({ {x, -halfH, z}, n, glm::vec4(tg, 1.0f), {u, 1.0f}, glm::vec4(1.0f) });
            verts.push_back({ {x,  halfH, z}, n, glm::vec4(tg, 1.0f), {u, 0.0f}, glm::vec4(1.0f) });
        }
        for (uint32_t i = 0u; i < cols; ++i) {
            const uint32_t a = i * 2u;
            const uint32_t b = a + 2u;
            indices.push_back(a + 0u);
            indices.push_back(b + 0u);
            indices.push_back(b + 1u);
            indices.push_back(a + 0u);
            indices.push_back(b + 1u);
            indices.push_back(a + 1u);
        }
        auto mesh = std::make_shared<RHI::RHIMesh>();
        if (!mesh->Init(verts, indices, "S18CurvedPane")) return nullptr;
        return mesh;
    }

    // Procedural lathe glass bottle with body, shoulder, neck, and lip.
    std::shared_ptr<RHI::RHIMesh> CreateThinGlassBottleMesh(uint32_t radialSegs = 40u) {
        struct ProfilePt { float y; float r; };
        const std::vector<ProfilePt> profile = {
            { -0.95f, 0.00f },
            { -0.95f, 0.44f },
            { -0.88f, 0.50f },
            { -0.20f, 0.50f },
            {  0.22f, 0.49f },
            {  0.40f, 0.40f },
            {  0.54f, 0.23f },
            {  0.64f, 0.17f },
            {  0.94f, 0.17f },
            {  0.98f, 0.20f },
            {  1.02f, 0.18f }
        };
        const size_t rings = profile.size();
        std::vector<RHI::RHIVertex3D> verts;
        std::vector<uint32_t> indices;
        verts.reserve(rings * (radialSegs + 1u));
        indices.reserve((rings - 1u) * radialSegs * 6u);

        constexpr float kTwoPi = 6.28318530718f;
        for (size_t ri = 0; ri < rings; ++ri) {
            const float y = profile[ri].y;
            const float r = profile[ri].r;
            const size_t pPrev = (ri > 0u) ? (ri - 1u) : ri;
            const size_t pNext = (ri + 1u < rings) ? (ri + 1u) : ri;
            const float dy = profile[pNext].y - profile[pPrev].y;
            const float dr = profile[pNext].r - profile[pPrev].r;
            glm::vec2 slopeN = (ri == 0u) ? glm::vec2(0.0f, -1.0f) : glm::normalize(glm::vec2(dy, -dr));

            for (uint32_t si = 0u; si <= radialSegs; ++si) {
                const float u = static_cast<float>(si) / static_cast<float>(radialSegs);
                const float theta = u * kTwoPi;
                const float cs = std::cos(theta);
                const float sn = std::sin(theta);
                const glm::vec3 pos(r * cs, y, r * sn);
                const glm::vec3 n = glm::normalize(glm::vec3(slopeN.x * cs, slopeN.y, slopeN.x * sn));
                const glm::vec3 tg = glm::normalize(glm::vec3(-sn, 0.0f, cs));
                const float v = static_cast<float>(ri) / static_cast<float>(rings - 1u);
                verts.push_back({ pos, n, glm::vec4(tg, 1.0f), {u, v}, glm::vec4(1.0f) });
            }
        }
        const uint32_t stride = radialSegs + 1u;
        for (size_t ri = 0; ri + 1u < rings; ++ri) {
            for (uint32_t si = 0u; si < radialSegs; ++si) {
                const uint32_t i0 = static_cast<uint32_t>(ri) * stride + si;
                const uint32_t i1 = i0 + 1u;
                const uint32_t i2 = i0 + stride;
                const uint32_t i3 = i2 + 1u;
                indices.push_back(i0);
                indices.push_back(i2);
                indices.push_back(i1);
                indices.push_back(i1);
                indices.push_back(i2);
                indices.push_back(i3);
            }
        }
        auto mesh = std::make_shared<RHI::RHIMesh>();
        if (!mesh->Init(verts, indices, "S18ThinGlassBottle")) return nullptr;
        return mesh;
    }

    bool TestCpuThinTranslucent() {
        bool ok = true;

        // 1. Enum & String roundtrip + RHI dual-source blend descriptor
        ok &= Check(std::string(MaterialShadingModelToString(MaterialShadingModel::ThinTranslucent)) == "ThinTranslucent",
                    "MaterialShadingModelToString(ThinTranslucent) mismatch");
        ok &= Check(StringToMaterialShadingModel("ThinTranslucent") == MaterialShadingModel::ThinTranslucent,
                    "StringToMaterialShadingModel(ThinTranslucent) mismatch");
        ok &= Check(StringToMaterialShadingModel("thintranslucent") == MaterialShadingModel::ThinTranslucent,
                    "Case-insensitive ThinTranslucent parse mismatch");

        const auto dualBlend = RHI::RHIBlendAttachmentDesc::ThinTranslucentDualSource();
        ok &= Check(dualBlend.BlendEnabled &&
                    dualBlend.SrcColor == nri::BlendFactor::ONE &&
                    dualBlend.DstColor == nri::BlendFactor::SRC1_COLOR &&
                    dualBlend.ColorOp == nri::BlendOp::ADD &&
                    dualBlend.SrcAlpha == nri::BlendFactor::ZERO &&
                    dualBlend.DstAlpha == nri::BlendFactor::SRC1_ALPHA &&
                    dualBlend.AlphaOp == nri::BlendOp::ADD,
                    "ThinTranslucentDualSource blend state mismatch");

        // 2. RHIMaterial & ResolvedSurface constant packing
        {
            RHI::RHIMaterialDesc desc{};
            desc.SurfaceType = SurfaceType::Transparent;
            desc.CullMode = CullMode::None;
            desc.DepthWrite = false;
            desc.MaterialShadingModel = MaterialShadingModel::ThinTranslucent;
            desc.RefractionIOR = 1.5f;
            desc.TransmittanceColor = glm::vec3(0.18f, 0.78f, 0.34f);

            RHI::RHIMaterial mat(desc);
            const auto rhiConsts = mat.BuildConstants();
            ok &= Check(((rhiConsts.Flags.y >> 16u) & 0x1Fu) == 10u,
                        "RHIMaterial::BuildConstants must pack ShadingModelID=10 for ThinTranslucent");
            ok &= Check(std::abs(rhiConsts.Absorption.x - 0.18f) < 1e-4f &&
                        std::abs(rhiConsts.Absorption.y - 0.78f) < 1e-4f &&
                        std::abs(rhiConsts.Absorption.z - 0.34f) < 1e-4f,
                        "RHIMaterial::BuildConstants must pack TransmittanceColor into Absorption.rgb");

            const ResolvedSurface resolved = MaterialResolver::Resolve(mat);
            ok &= Check(resolved.Valid && resolved.ShadingModelUE == MaterialShadingModel::ThinTranslucent,
                        "ResolvedSurface failed to preserve ThinTranslucent shading model");
            const auto resolvedConsts = resolved.ToMaterialConstants();
            ok &= Check(((resolvedConsts.Flags.y >> 16u) & 0x1Fu) == 10u &&
                        std::abs(resolvedConsts.Absorption.y - 0.78f) < 1e-4f,
                        "ResolvedSurface::ToMaterialConstants must pack ShadingModelID=10 and TransmittanceColor");
        }

        // 3. Builtin M_ThinGlass master material + legacy list invariance
        {
            const auto legacyPaths = BuiltinMasterMaterials::ListBuiltinPaths();
            ok &= Check(legacyPaths.size() == 6u,
                        "BuiltinMasterMaterials::ListBuiltinPaths() must remain 6");
            const auto* thinGlass = BuiltinMasterMaterials::FindBuiltin(BuiltinMasterMaterials::kThinGlass);
            ok &= Check(thinGlass != nullptr &&
                        thinGlass->Identity == 360313ull &&
                        thinGlass->SchemaVersion == 2u &&
                        thinGlass->ShadingModel == "ThinTranslucent" &&
                        thinGlass->SurfaceType == "Transparent" &&
                        thinGlass->CullMode == "None" &&
                        !thinGlass->DepthWrite,
                        "M_ThinGlass metadata contract failed");

            if (thinGlass) {
                MaterialHLSLSource hlsl{};
                MaterialGraphDiagnostic diag{};
                ok &= Check(MaterialGraphHLSL::Lower(*thinGlass, hlsl, &diag),
                            "MaterialGraphHLSL::Lower(M_ThinGlass) failed: " + diag.Message);
                ok &= Check(hlsl.SurfaceFunction.find("KITE_THIN_TRANSLUCENT_DUAL_SRC") != std::string::npos,
                            "M_ThinGlass must emit KITE_THIN_TRANSLUCENT_DUAL_SRC");
                ok &= Check(!hlsl.UsesRefraction && !hlsl.UsesAbsorptionOrDispersion,
                            "M_ThinGlass must not force screen RefractionCopy when RefractionStrength == 0");
                MaterialGraphBindlessEligibility computeEligibility{};
                ok &= Check(!MaterialGraphHLSL::EvaluateBindlessComputeEligibility(*thinGlass, computeEligibility, &diag) &&
                            !computeEligibility.Eligible &&
                            computeEligibility.Reason.find("MG_BINDLESS_THIN_TRANSLUCENT") != std::string::npos,
                            "ThinTranslucent must report MG_BINDLESS_THIN_TRANSLUCENT for VisBuffer compute");

                MaterialGraphDocument afterDofGlass = *thinGlass;
                afterDofGlass.RenderAfterDOF = true;
                MaterialHLSLSource hlslAfterDof{};
                ok &= Check(MaterialGraphHLSL::Lower(afterDofGlass, hlslAfterDof, &diag),
                            "MaterialGraphHLSL::Lower(M_ThinGlass RenderAfterDOF) failed: " + diag.Message);
                ok &= Check(hlslAfterDof.SurfaceFunction.find("KITE_THIN_TRANSLUCENT_DUAL_SRC") == std::string::npos,
                            "RenderAfterDOF ThinTranslucent must omit KITE_THIN_TRANSLUCENT_DUAL_SRC for SeparateTranslucency");
                ok &= Check(hlslAfterDof.CompilerKey != hlsl.CompilerKey,
                            "RenderAfterDOF toggle must produce distinct CompilerKey");
            }
        }

        // 4. DXIL + SPIR-V compilation of M_ThinGlass (verifies [[vk::index(1)]] dual-src SPIR-V support)
        {
            JobSystem::Init();
            const std::filesystem::path shaderDir = std::filesystem::path(KITE_SOURCE_DIR) / "Engine" / "Resources" / "Shaders";
            RHI::RHIShaderLibrary::Get().SetShaderRootDirectory(shaderDir.string());
            if (Check(RHI::RHIShaderCompiler::Get().Init(), "RHIShaderCompiler::Init failed")) {
                const auto* thinGlass = BuiltinMasterMaterials::FindBuiltin(BuiltinMasterMaterials::kThinGlass);
                if (thinGlass) {
                    CompiledMaterialGraphProgram dxilProg{};
                    CompiledMaterialGraphProgram spirvProg{};
                    MaterialGraphDiagnostic dxDiag{}, vkDiag{};
                    ok &= Check(MaterialGraphProgram::Compile(*thinGlass, RHI::RHIShaderFormat::DXIL, dxilProg, &dxDiag),
                                "M_ThinGlass DXIL compile failed: " + dxDiag.Message);
                    ok &= Check(MaterialGraphProgram::Compile(*thinGlass, RHI::RHIShaderFormat::SPIRV, spirvProg, &vkDiag),
                                "M_ThinGlass SPIR-V compile failed: " + vkDiag.Message);
                    ok &= Check(dxilProg.Fragment.IsValid() && spirvProg.Fragment.IsValid(),
                                "M_ThinGlass compiled fragment bytecodes invalid");
                }
                RHI::RHIShaderCompiler::Get().Shutdown();
            }
            if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) {
                JobSystem::Shutdown();
            }
        }

        // 5. Analytic Snell + Beer-Lambert transmittance checks
        {
            double fNorm = 0.0;
            const auto tNorm = EvaluateThinTransmittanceCPU({ 0.18, 0.78, 0.34 }, 0.0, 0.0, 1.5, 1.0, &fNorm);
            ok &= Check(std::abs(fNorm - 0.04) < 1e-6, "IOR=1.5 normal F0 must equal 0.04");
            ok &= Check(std::abs(tNorm[1] - 0.96 * 0.78) < 1e-6, "Normal-incidence transmittance must equal (1 - F0) * C_T");

            double fGrazing = 0.0;
            const auto tGrazing = EvaluateThinTransmittanceCPU({ 0.18, 0.78, 0.34 }, 0.0, 0.0, 1.5, 0.15, &fGrazing);
            ok &= Check(fGrazing > fNorm && tGrazing[1] < tNorm[1],
                        "Grazing incidence must increase Fresnel and deepen Beer-Lambert absorption");

            double fWhite = 0.0;
            const auto tWhite = EvaluateThinTransmittanceCPU({ 1.0, 1.0, 1.0 }, 0.0, 0.0, 1.5, 0.6, &fWhite);
            ok &= Check(std::abs(tWhite[0] + fWhite - 1.0) < 1e-6,
                        "Non-absorbing ThinTranslucent must conserve energy (F + T == 1)");

            const auto tOpaque = EvaluateThinTransmittanceCPU({ 0.18, 0.78, 0.34 }, 1.0, 0.0, 1.5, 1.0);
            ok &= Check(tOpaque[0] == 0.0 && tOpaque[1] == 0.0 && tOpaque[2] == 0.0,
                        "Full opacity must leave zero transmittance");
        }

        std::cout << (ok ? "[PASS] TestCpuThinTranslucent\n" : "[FAIL] TestCpuThinTranslucent\n");
        return ok;
    }

    void CleanupGpuSubsystems() {
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool TestGpuThinTranslucent(
        RHI::RHIType backend,
        const char* tag,
        bool enableValidation,
        bool saveCapture,
        std::vector<uint8_t>* outBottleRGBA) {
        std::cout << "[S18_GPU] Starting " << tag << "\n";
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
            std::filesystem::temp_directory_path() / (std::string("kite_s18_thin_translucent_") + tag);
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

        ok &= saveDoc("M_ThinGlassPane.kiteasset", MakeGlassDoc(
            531801ull, "M_ThinGlassPane", "ThinTranslucent", "Back", false,
            { 0.90f, 0.90f, 0.90f }, 0.06f, 0.0f, 1.5f, { 0.10f, 0.85f, 0.20f }));
        ok &= saveDoc("M_StdTranslucentLayer.kiteasset", MakeGlassDoc(
            531802ull, "M_StdTranslucentLayer", "DefaultLit", "None", false,
            { 0.25f, 0.65f, 0.35f }, 0.06f, 0.14f, 1.5f, { 1.0f, 1.0f, 1.0f }));
        ok &= saveDoc("M_ThinGlassPerfLayer.kiteasset", MakeGlassDoc(
            531803ull, "M_ThinGlassPerfLayer", "ThinTranslucent", "None", false,
            { 0.25f, 0.65f, 0.35f }, 0.06f, 0.14f, 1.5f, { 0.20f, 0.82f, 0.35f }));
        if (!ok) {
            std::filesystem::remove_all(tempRoot, ec);
            svc.Shutdown();
            CleanupGpuSubsystems();
            return false;
        }

        constexpr uint32_t kW = 256u, kH = 256u;
        RHI::RHITexture colTex, depTex;
        auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S18Col");
        colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
        ok &= Check(colTex.Init(colDesc) &&
                    depTex.Init(RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S18Dep")),
                    std::string(tag) + ": RenderTarget init failed");

        auto quadBg = CreateFrontQuadMesh(12.0f, 12.0f);
        auto curvedPane = CreateCurvedPaneMesh(1.35f, 1.35f, 0.35f, 36u);
        auto quadLayer = CreateFrontQuadMesh(10.0f, 10.0f);
        auto bottleMesh = CreateThinGlassBottleMesh(40u);
        ok &= Check(quadBg && curvedPane && quadLayer && bottleMesh, std::string(tag) + ": Mesh init failed");

        PerspectiveCamera cam;
        cam.SetPerspective(45.0f, 1.0f, 0.1f, 50.0f);
        cam.SetPosition({ 0.0f, 0.0f, 4.0f });

        auto addMesh = [&](RenderWorld& w,
                           uint32_t entityId,
                           const std::shared_ptr<RHI::RHIMesh>& mesh,
                           const glm::vec3& pos,
                           const std::optional<RHI::RHIMaterialDesc>& builtinDesc,
                           const char* materialPath) {
            const uint32_t meshIdx = static_cast<uint32_t>(w.MeshTable.size());
            RenderMeshRecord meshRec{};
            meshRec.NativeMesh = mesh;
            meshRec.NativeView = mesh->CaptureView();
            w.MeshTable.push_back(std::move(meshRec));
            const uint32_t matIdx = static_cast<uint32_t>(w.MaterialTable.size());
            RenderMaterialRecord matRec{};
            if (materialPath) {
                matRec.MaterialPath = materialPath;
                matRec.UseMaterialGraph = true;
                MaterialGraphDocument loaded{};
                if (const auto* builtinDoc = BuiltinMasterMaterials::FindBuiltin(materialPath)) {
                    loaded = *builtinDoc;
                } else {
                    (void)MaterialGraph::Load(tempRoot / materialPath, loaded);
                }
                RHI::RHIMaterialDesc rdesc{};
                rdesc.SurfaceType = StringToSurfaceType(!loaded.BlendMode.empty() ? loaded.BlendMode : loaded.SurfaceType);
                rdesc.CullMode = StringToCullMode(loaded.CullMode);
                rdesc.DepthWrite = loaded.DepthWrite;
                rdesc.MaterialShadingModel = StringToMaterialShadingModel(loaded.ShadingModel);
                rdesc.TranslucencyLighting = StringToTranslucencyLightingMode(loaded.TranslucencyLighting);
                rdesc.SortPriority = loaded.SortPriority;
                rdesc.RenderAfterDOF = loaded.RenderAfterDOF;
                matRec.ShadingModelUE = rdesc.MaterialShadingModel;
                matRec.TranslucencyLighting = rdesc.TranslucencyLighting;
                matRec.SortPriority = rdesc.SortPriority;
                matRec.RenderAfterDOF = rdesc.RenderAfterDOF;
                matRec.RHIMaterialAsset = std::make_shared<RHI::RHIMaterial>(rdesc);
            } else if (builtinDesc) {
                matRec.RHIMaterialAsset = std::make_shared<RHI::RHIMaterial>(*builtinDesc);
                matRec.ShadingModelUE = builtinDesc->MaterialShadingModel;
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

        uint64_t frameNum = 20ull;

        // ---------------------------------------------------------------------
        // GPU Test 1: [THIN_TRANSMITTANCE_AND_SPECULAR]
        // Verify single-pass colored transmittance AND white un-tinted top specular
        // for BOTH MaterialGraph (left) AND built-in ForwardPBR (right).
        // ---------------------------------------------------------------------
        {
            RenderWorld w;
            RenderDirectionalLight sun{};
            sun.Direction = glm::normalize(glm::vec3(0.42f, 0.0f, 0.90f));
            sun.Color = glm::vec3(1.0f, 1.0f, 1.0f);
            sun.Intensity = 40000.0f;
            sun.AmbientIntensity = 0.0f;
            sun.CastsShadows = false;
            w.DirectionalLight = sun;

            RHI::RHIMaterialDesc bg{};
            bg.SurfaceType = SurfaceType::Opaque;
            bg.ShadingModel = RHI::RHIShadingModel::SolidColor;
            bg.MaterialShadingModel = MaterialShadingModel::Unlit;
            bg.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
            bg.EmissiveColor = glm::vec3(0.75f, 0.75f, 0.75f);
            bg.EmissiveIntensity = 1.0f;
            bg.Specular = 0.0f;
            bg.Roughness = 1.0f;
            addMesh(w, 10u, quadBg, { 0.0f, 0.0f, -6.0f }, bg, nullptr);

            // Left curved pane: MaterialGraph ThinTranslucent
            addMesh(w, 11u, curvedPane, { -1.5f, 0.0f, -1.5f }, std::nullopt, "M_ThinGlassPane.kiteasset");

            // Right curved pane: Builtin ForwardPBR ThinTranslucent
            RHI::RHIMaterialDesc builtinThin{};
            builtinThin.SurfaceType = SurfaceType::Transparent;
            builtinThin.CullMode = CullMode::Back;
            builtinThin.DepthWrite = false;
            builtinThin.MaterialShadingModel = MaterialShadingModel::ThinTranslucent;
            builtinThin.BaseColor = glm::vec4(0.90f, 0.90f, 0.90f, 0.0f);
            builtinThin.Roughness = 0.06f;
            builtinThin.Metallic = 0.0f;
            builtinThin.RefractionIOR = 1.5f;
            builtinThin.TransmittanceColor = glm::vec3(0.10f, 0.85f, 0.20f);
            addMesh(w, 12u, curvedPane, { 1.5f, 0.0f, -1.5f }, builtinThin, nullptr);

            SceneRenderSettings s = baseSettings();
            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = s;
            req.ColorTarget = &colTex;
            req.DepthTarget = &depTex;
            req.ViewInstanceKey = 0x531801ull;

            bool rendered = true;
            for (uint32_t i = 0u; i < 2u; ++i) {
                req.CameraCut = (i == 0u);
                req.ProfilerFrameIndex = frameNum++;
                rendered &= svc.RenderView(w, req).Success;
            }
            rendered &= device.WaitIdle(15000u);
            std::vector<uint8_t> rgba;
            rendered &= ReadbackRGBA8Image(device, colTex, rgba);
            svc.GetSceneRendererForTest()->RetireView(0x531801ull);

            // Off-highlight shaded regions (left-half of each curved pane, where N points slightly left)
            const auto graphOff = SampleRegionMeanRGB01(rgba, kW, kH, 46u, 56u, 118u, 138u);
            const auto builtinOff = SampleRegionMeanRGB01(rgba, kW, kH, 162u, 172u, 118u, 138u);
            // Specular highlight scan across right half of each curved pane (where N points toward H=(0.2, 0, 0.98))
            const auto graphPeak = SampleRegionMaxRGB01(rgba, kW, kH, 46u, 102u, 118u, 138u);
            const auto builtinPeak = SampleRegionMaxRGB01(rgba, kW, kH, 162u, 218u, 118u, 138u);

            std::cout << "[THIN_TRANSMITTANCE_AND_SPECULAR] " << tag
                      << " graphOff=(" << std::fixed << std::setprecision(3) << graphOff[0] << "," << graphOff[1] << "," << graphOff[2] << ")"
                      << " graphPeak=(" << graphPeak[0] << "," << graphPeak[1] << "," << graphPeak[2] << ")"
                      << " builtinOff=(" << builtinOff[0] << "," << builtinOff[1] << "," << builtinOff[2] << ")"
                      << " builtinPeak=(" << builtinPeak[0] << "," << builtinPeak[1] << "," << builtinPeak[2] << ")\n";

            ok &= Check(rendered, std::string(tag) + ": ThinTranslucent transmittance+specular render failed");
            ok &= Check(graphOff[1] > graphOff[0] + 0.35 && graphOff[1] > graphOff[2] + 0.30 &&
                        std::abs(graphOff[1] - 0.96 * 0.85 * 0.75) < 0.12,
                        std::string(tag) + ": Graph ThinTranslucent green transmittance mismatch");
            ok &= Check(graphPeak[0] - graphOff[0] > 0.15 && graphPeak[2] - graphOff[2] > 0.15,
                        std::string(tag) + ": Graph ThinTranslucent white top specular missing");
            ok &= Check(builtinOff[1] > builtinOff[0] + 0.35 && builtinOff[1] > builtinOff[2] + 0.30 &&
                        std::abs(builtinOff[1] - graphOff[1]) < 0.05,
                        std::string(tag) + ": Builtin ForwardPBR ThinTranslucent green transmittance mismatch");
            ok &= Check(builtinPeak[0] - builtinOff[0] > 0.15 && builtinPeak[2] - builtinOff[2] > 0.15,
                        std::string(tag) + ": Builtin ForwardPBR ThinTranslucent white top specular missing");
        }

        // ---------------------------------------------------------------------
        // GPU Test 2: [THIN_GLASS_BOTTLE_HERO]
        // Two-sided M_ThinGlass bottle hero over calibrated backdrop.
        // ---------------------------------------------------------------------
        {
            RenderWorld w;
            RenderDirectionalLight sun{};
            sun.Direction = glm::normalize(glm::vec3(0.45f, 0.55f, 0.75f));
            sun.Color = glm::vec3(1.0f, 1.0f, 1.0f);
            sun.Intensity = 2.0f;
            sun.AmbientIntensity = 0.0f;
            sun.CastsShadows = false;
            w.DirectionalLight = sun;

            RHI::RHIMaterialDesc bg{};
            bg.SurfaceType = SurfaceType::Opaque;
            bg.ShadingModel = RHI::RHIShadingModel::SolidColor;
            bg.MaterialShadingModel = MaterialShadingModel::Unlit;
            bg.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
            bg.EmissiveColor = glm::vec3(0.72f, 0.72f, 0.72f);
            bg.EmissiveIntensity = 1.0f;
            bg.Specular = 0.0f;
            bg.Roughness = 1.0f;
            addMesh(w, 20u, quadBg, { 0.0f, 0.0f, -6.0f }, bg, nullptr);
            addMesh(w, 21u, bottleMesh, { 0.0f, 0.0f, 0.5f }, std::nullopt, BuiltinMasterMaterials::kThinGlass);

            PerspectiveCamera bottleCam;
            bottleCam.SetPerspective(42.0f, 1.0f, 0.1f, 50.0f);
            bottleCam.SetPosition({ 0.0f, 0.18f, 3.8f });
            bottleCam.SetRotation({ -3.0f, 0.0f, 0.0f });

            SceneRenderSettings s = baseSettings();
            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = bottleCam;
            req.Settings = s;
            req.ColorTarget = &colTex;
            req.DepthTarget = &depTex;
            req.ViewInstanceKey = 0x531810ull;

            bool rendered = true;
            for (uint32_t i = 0u; i < 2u; ++i) {
                req.CameraCut = (i == 0u);
                req.ProfilerFrameIndex = frameNum++;
                rendered &= svc.RenderView(w, req).Success;
            }
            rendered &= device.WaitIdle(15000u);
            std::vector<uint8_t> rgba;
            rendered &= ReadbackRGBA8Image(device, colTex, rgba);
            svc.GetSceneRendererForTest()->RetireView(0x531810ull);

            if (saveCapture) {
                const auto capDir = std::filesystem::path(KITE_SOURCE_DIR) / "build" / "captures";
                std::filesystem::create_directories(capDir, ec);
                (void)WritePPM(capDir / (std::string("s18_bottle_") + tag + ".ppm"), rgba, kW, kH);
            }

            // Bottle center body projects near (128, 150); shoulder specular projects upper-right (125..158, 95..140)
            const auto centerRGB = SampleRegionMeanRGB01(rgba, kW, kH, 122u, 134u, 145u, 162u);
            const auto specPeak = SampleRegionMaxRGB01(rgba, kW, kH, 118u, 164u, 90u, 165u);
            const auto bgRGB = SampleRegionMeanRGB01(rgba, kW, kH, 16u, 36u, 16u, 36u);

            std::cout << "[THIN_GLASS_BOTTLE_HERO] " << tag
                      << " bg=(" << std::fixed << std::setprecision(3) << bgRGB[0] << "," << bgRGB[1] << "," << bgRGB[2] << ")"
                      << " center=(" << centerRGB[0] << "," << centerRGB[1] << "," << centerRGB[2] << ")"
                      << " shoulderSpecPeak=(" << specPeak[0] << "," << specPeak[1] << "," << specPeak[2] << ")\n";

            ok &= Check(rendered, std::string(tag) + ": ThinGlass bottle hero render failed");
            ok &= Check(centerRGB[1] > centerRGB[0] + 0.15 && centerRGB[1] > centerRGB[2] + 0.10 &&
                        centerRGB[1] < bgRGB[1],
                        std::string(tag) + ": Double-walled bottle center did not exhibit Beer-Lambert emerald transmittance");
            ok &= Check(specPeak[0] - centerRGB[0] > 0.15 && specPeak[2] - centerRGB[2] > 0.15,
                        std::string(tag) + ": Bottle shoulder did not exhibit crisp top specular highlight");

            if (outBottleRGBA) {
                *outBottleRGBA = std::move(rgba);
            }
        }

        // ---------------------------------------------------------------------
        // GPU Test 3: [THIN_TRANSLUCENT_COST_BUDGET]
        // Compare 16-layer ThinTranslucent vs equivalent Translucent within 10%.
        // ---------------------------------------------------------------------
        {
            auto buildLayerWorld = [&](const char* matPath) {
                RenderWorld w;
                RenderDirectionalLight sun{};
                sun.Direction = glm::normalize(glm::vec3(0.3f, 0.7f, 0.6f));
                sun.Color = glm::vec3(1.0f, 1.0f, 1.0f);
                sun.Intensity = 1.0f;
                sun.AmbientIntensity = 0.25f;
                sun.CastsShadows = false;
                w.DirectionalLight = sun;

                RHI::RHIMaterialDesc bg{};
                bg.SurfaceType = SurfaceType::Opaque;
                bg.ShadingModel = RHI::RHIShadingModel::SolidColor;
                bg.MaterialShadingModel = MaterialShadingModel::Unlit;
                bg.EmissiveColor = glm::vec3(0.4f, 0.4f, 0.4f);
                bg.EmissiveIntensity = 1.0f;
                addMesh(w, 30u, quadLayer, { 0.0f, 0.0f, -8.0f }, bg, nullptr);

                constexpr uint32_t kLayers = 16u;
                for (uint32_t li = 0u; li < kLayers; ++li) {
                    const float z = -6.0f + static_cast<float>(li) * 0.25f;
                    addMesh(w, 100u + li, quadLayer, { 0.0f, 0.0f, z }, std::nullopt, matPath);
                }
                return w;
            };

            auto runBurst = [&](const RenderWorld& w, uint64_t viewKey, uint32_t burstFrames, bool doWarmup, double& outAvgMs) -> bool {
                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = kW;
                req.Height = kH;
                req.Camera = cam;
                req.Settings = baseSettings();
                req.ColorTarget = &colTex;
                req.DepthTarget = &depTex;
                req.ViewInstanceKey = viewKey;

                if (doWarmup) {
                    constexpr uint32_t kWarmup = 6u;
                    for (uint32_t f = 0u; f < kWarmup; ++f) {
                        req.CameraCut = (f == 0u);
                        req.ProfilerFrameIndex = frameNum++;
                        if (!svc.RenderView(w, req).Success) return false;
                    }
                    if (!device.WaitIdle(15000u)) return false;
                }

                const auto t0 = std::chrono::steady_clock::now();
                for (uint32_t f = 0u; f < burstFrames; ++f) {
                    req.CameraCut = false;
                    req.ProfilerFrameIndex = frameNum++;
                    if (!svc.RenderView(w, req).Success) return false;
                }
                if (!device.WaitIdle(15000u)) return false;
                const auto t1 = std::chrono::steady_clock::now();
                outAvgMs = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(burstFrames);
                return true;
            };

            const RenderWorld wTransl = buildLayerWorld("M_StdTranslucentLayer.kiteasset");
            const RenderWorld wThin = buildLayerWorld("M_ThinGlassPerfLayer.kiteasset");
            const uint32_t framesPerRound = enableValidation ? 6u : 16u;
            std::array<double, 3> translSamples{}, thinSamples{};
            bool perfOk = true;
            for (size_t ri = 0u; ri < 3u; ++ri) {
                perfOk &= Check(runBurst(wTransl, 0x531820ull, framesPerRound, ri == 0u, translSamples[ri]),
                                std::string(tag) + ": Standard Translucent cost pass failed");
                perfOk &= Check(runBurst(wThin, 0x531821ull, framesPerRound, ri == 0u, thinSamples[ri]),
                                std::string(tag) + ": ThinTranslucent cost pass failed");
            }
            svc.GetSceneRendererForTest()->RetireView(0x531820ull);
            svc.GetSceneRendererForTest()->RetireView(0x531821ull);
            ok &= perfOk;

            std::sort(translSamples.begin(), translSamples.end());
            std::sort(thinSamples.begin(), thinSamples.end());
            const double translMs = translSamples[1];
            const double thinMs = thinSamples[1];

            const double ratio = (translMs > 1e-4) ? (thinMs / translMs) : 99.0;
            const double limitRatio = enableValidation ? 1.25 : 1.10;
            std::cout << "[THIN_TRANSLUCENT_COST_BUDGET] " << tag
                      << " validation=" << (enableValidation ? "on" : "off")
                      << " translMs=" << std::fixed << std::setprecision(2) << translMs
                      << " thinMs=" << thinMs
                      << " ratio=" << std::setprecision(3) << ratio
                      << " (limit<=" << limitRatio << ")\n";

            ok &= Check(ratio <= limitRatio,
                        std::string(tag) + ": ThinTranslucent exceeded equivalent Translucent cost budget");
        }

        colTex.Shutdown();
        depTex.Shutdown();
        std::filesystem::remove_all(tempRoot, ec);
        ok &= Check(device.WaitIdle(15000u), std::string(tag) + ": Final WaitIdle failed");
        ok &= Check(RHI::GetRHIValidationErrorCount() == valBefore,
                    std::string(tag) + ": NRI validation errors detected");
        svc.Shutdown();
        CleanupGpuSubsystems();
        std::cout << (ok ? "[PASS] TestGpuThinTranslucent(" : "[FAIL] TestGpuThinTranslucent(") << tag << ")\n";
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    bool runCpu = true;
    bool runGpu = true;
    bool enableValidation = true;
    bool runD3D12 = true;
    bool runVulkan = true;
    bool saveCapture = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--cpu-only") runGpu = false;
        else if (arg == "--gpu") runCpu = false;
        else if (arg == "--no-validation") enableValidation = false;
        else if (arg == "--save-capture") saveCapture = true;
        else if (arg == "--backend" && (i + 1) < argc) {
            const std::string_view be(argv[++i]);
            runD3D12 = (be == "d3d12");
            runVulkan = (be == "vulkan");
        }
    }

    bool ok = true;
    if (runCpu) {
        ok &= Check(TestCpuThinTranslucent(), "TestCpuThinTranslucent");
    }
    if (runGpu) {
        std::vector<uint8_t> d3dBottle, vkBottle;
        if (runD3D12) {
            ok &= Check(TestGpuThinTranslucent(
                            RHI::RHIType::Direct3D12, "D3D12", enableValidation, saveCapture, &d3dBottle),
                        "TestGpuThinTranslucent(D3D12)");
        }
        if (runVulkan) {
            ok &= Check(TestGpuThinTranslucent(
                            RHI::RHIType::Vulkan, "Vulkan", enableValidation, saveCapture, &vkBottle),
                        "TestGpuThinTranslucent(Vulkan)");
        }
        if (runD3D12 && runVulkan && !d3dBottle.empty() && !vkBottle.empty()) {
            const double bottlePsnr = ComputePSNR(d3dBottle, vkBottle);
            std::cout << "[S18_BOTTLE_CROSS_BACKEND] PSNR=" << std::fixed << std::setprecision(2) << bottlePsnr << " dB\n";
            ok &= Check(bottlePsnr >= 45.0, "D3D12 vs Vulkan ThinGlass bottle hero PSNR below 45 dB");
        }
    }
    return ok ? 0 : 1;
}
