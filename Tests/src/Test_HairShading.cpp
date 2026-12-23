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
#include <Kite/EngineSubsystem.hpp>
#include <Kite/EngineSubsystems.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>
#include <Kite/MaterialInstance.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RenderDiagnostics.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/Types.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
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

    constexpr float kPi = 3.14159265358979323846f;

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

    std::string ReadRepoFile(const char* relPath) {
        const std::filesystem::path p = std::filesystem::path(KITE_SOURCE_DIR) / relPath;
        std::ifstream f(p, std::ios::binary);
        if (!f.is_open()) return {};
        return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }

    MaterialGraphPin MakePin(std::string name, MaterialValueType type, std::vector<float> def = {}) {
        MaterialGraphPin p;
        p.Name = std::move(name);
        p.Type = type;
        if (!def.empty()) {
            p.Default = MaterialValue{ type, std::move(def) };
        }
        return p;
    }

    // -------------------------------------------------------------------------
    // Exact CPU Marschner Reference (matching HairShadingCommon.hlsli)
    // -------------------------------------------------------------------------
    struct CpuHairLobeResult {
        glm::vec3 R{ 0.0f };
        glm::vec3 TT{ 0.0f };
        glm::vec3 TRT{ 0.0f };
        glm::vec3 DualScatter{ 0.0f };
    };

    float CpuHairGaussianM(float beta, float theta) {
        const float b = (std::max)(beta, 1e-3f);
        return std::exp(-0.5f * theta * theta / (b * b)) / (std::sqrt(2.0f * kPi) * b);
    }

    CpuHairLobeResult CpuEvaluateHairLobes(
        glm::vec3 baseColor,
        float specular,
        float roughness,
        float scatter,
        float backlit,
        glm::vec3 hairT,
        glm::vec3 V,
        glm::vec3 L,
        float shadowTerm) {
        const glm::vec3 safeBase = glm::max(baseColor, glm::vec3(1e-3f));
        const glm::vec3 T = glm::normalize(hairT);

        const float sinThetaL = std::clamp(glm::dot(T, L), -0.9999f, 0.9999f);
        const float sinThetaV = std::clamp(glm::dot(T, V), -0.9999f, 0.9999f);
        const float thetaL = std::asin(sinThetaL);
        const float thetaV = std::asin(sinThetaV);
        const float thetaH = 0.5f * (thetaL + thetaV);
        const float thetaD = 0.5f * (thetaL - thetaV);
        const float cosThetaD = (std::max)(std::cos(thetaD), 0.15f);
        const float invCosThetaD2 = 1.0f / (std::max)(cosThetaD * cosThetaD, 0.12f);

        const glm::vec3 Lperp = L - T * sinThetaL;
        const glm::vec3 Vperp = V - T * sinThetaV;
        const float lenL = glm::length(Lperp);
        const float lenV = glm::length(Vperp);
        const float cosPhi = (lenL > 1e-4f && lenV > 1e-4f)
            ? std::clamp(glm::dot(Lperp, Vperp) / (lenL * lenV), -1.0f, 1.0f)
            : 0.0f;

        const float betaR = std::clamp(roughness * roughness, 0.04f, 1.0f);
        const float betaTT = 0.5f * betaR;
        const float betaTRT = 2.0f * betaR;

        const float alpha = 2.0f * kPi / 180.0f;
        const float shiftR = -2.0f * alpha;
        const float shiftTT = alpha;
        const float shiftTRT = 4.0f * alpha;

        const float M_R = CpuHairGaussianM(betaR, thetaH - shiftR);
        const float M_TT = CpuHairGaussianM(betaTT, thetaH - shiftTT);
        const float M_TRT = CpuHairGaussianM(betaTRT, thetaH - shiftTRT);

        const float N_R = 0.25f * std::sqrt(std::clamp(0.5f * (1.0f + cosPhi), 0.0f, 1.0f));
        const float N_TT = 0.38f * std::exp(-3.65f * cosPhi - 3.98f);
        const float N_TRT = 0.50f * std::exp(17.0f * cosPhi - 16.78f) + 0.08f / kPi;

        const float f0 = std::clamp(0.0465f * (std::clamp(specular, 0.0f, 1.0f) / 0.5f), 0.0f, 0.16f);
        const float cosGamma = cosThetaD * std::sqrt(std::clamp(0.5f + 0.5f * cosPhi, 0.0f, 1.0f));
        const float F_R = f0 + (1.0f - f0) * std::pow(std::clamp(1.0f - cosGamma, 0.0f, 1.0f), 5.0f);
        const float F_D = f0 + (1.0f - f0) * std::pow(std::clamp(1.0f - cosThetaD, 0.0f, 1.0f), 5.0f);

        const float backlitGain = 0.15f + (1.85f - 0.15f) * std::clamp(backlit, 0.0f, 1.0f);
        const float expTT = 0.8f / (std::max)(cosThetaD, 0.25f);
        const float expTRT = 1.6f / (std::max)(cosThetaD, 0.25f);
        const glm::vec3 A_R(F_R);
        const glm::vec3 A_TT = ((1.0f - F_D) * (1.0f - F_D) * backlitGain) *
            glm::vec3(std::pow(safeBase.r, expTT), std::pow(safeBase.g, expTT), std::pow(safeBase.b, expTT));
        const glm::vec3 A_TRT = ((1.0f - F_D) * (1.0f - F_D) * F_D) *
            glm::vec3(std::pow(safeBase.r, expTRT), std::pow(safeBase.g, expTRT), std::pow(safeBase.b, expTRT));

        const float vis = std::clamp(shadowTerm, 0.0f, 1.0f);
        CpuHairLobeResult res{};
        res.R = A_R * (M_R * N_R * invCosThetaD2 * vis);
        res.TT = A_TT * (M_TT * N_TT * invCosThetaD2 * vis);
        res.TRT = A_TRT * (M_TRT * N_TRT * invCosThetaD2 * vis);

        const float wrapAzimuth = std::clamp((0.5f + 0.5f * (-cosPhi)) * 0.65f + 0.35f, 0.0f, 1.0f);
        const float dualShadow = vis + (1.0f - vis) * 0.65f;
        res.DualScatter = safeBase * (std::clamp(scatter, 0.0f, 1.0f) * (0.35f / kPi) * wrapAzimuth * dualShadow);
        return res;
    }

    const char* kHairParityComputeHLSL = R"(
#include "HairShadingCommon.hlsli"

RWStructuredBuffer<float> u_Results : register(u0, space0);

// 61 angles (-60..+60 deg in 2 deg increments) x 2 phi configs (0 and PI), 4 floats each (R.r, TT.r, TRT.r, DualScatter.r)
[numthreads(64, 1, 1)]
void CSHairSweep(uint3 dtid : SV_DispatchThreadID) {
    uint idx = dtid.x;
    if (idx >= 61u) return;

    float deg = -60.0 + float(idx) * 2.0;
    float thetaL = deg * (KITE_HAIR_PI / 180.0);
    float thetaV = 15.0 * (KITE_HAIR_PI / 180.0);
    float3 T = float3(0.0, 1.0, 0.0);
    float3 V = float3(cos(thetaV), sin(thetaV), 0.0);
    float3 baseCol = float3(0.45, 0.25, 0.14);

    for (uint phiCase = 0u; phiCase < 2u; ++phiCase) {
        float cosThetaL = cos(thetaL);
        float3 L = (phiCase == 0u)
            ? float3(cosThetaL, sin(thetaL), 0.0)   // phi = 0 (cosPhi = +1)
            : float3(-cosThetaL, sin(thetaL), 0.0); // phi = PI (cosPhi = -1)
        KiteHairLobeEval eval = KiteEvaluateHairLobes(baseCol, 0.5, 0.35, 0.4, 0.6, T, V, L, 1.0);
        uint outBase = (idx * 2u + phiCase) * 4u;
        u_Results[outBase + 0u] = eval.R.r;
        u_Results[outBase + 1u] = eval.TT.r;
        u_Results[outBase + 2u] = eval.TRT.r;
        u_Results[outBase + 3u] = eval.DualScatter.r;
    }
}
)";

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
        return outRes.Success;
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
        rbDesc.DebugName = "S14ReadbackRGBA8";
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

    std::array<float, 3> SampleRGB01(const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h, uint32_t x, uint32_t y) {
        x = std::min(x, w - 1u);
        y = std::min(y, h - 1u);
        const size_t idx = (static_cast<size_t>(y) * w + x) * 4u;
        return {
            static_cast<float>(rgba[idx + 0u]) / 255.0f,
            static_cast<float>(rgba[idx + 1u]) / 255.0f,
            static_cast<float>(rgba[idx + 2u]) / 255.0f
        };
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

    double ComputeRMS(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
        if (a.size() != b.size() || a.empty()) return 1.0;
        const size_t n = a.size() / 4u;
        double mse = 0.0;
        for (size_t i = 0u; i < n; ++i) {
            for (size_t c = 0u; c < 3u; ++c) {
                const double diff = (static_cast<double>(a[i * 4u + c]) - static_cast<double>(b[i * 4u + c])) / 255.0;
                mse += diff * diff;
            }
        }
        return std::sqrt(mse / static_cast<double>(n * 3u));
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
        if (!mesh->Init(verts, indices, "S14HairQuad")) return nullptr;
        return mesh;
    }

    bool TestCpuHairShading() {
        bool ok = true;

        // 1. MaterialShadingModel::Hair enum/string + Schema v2 serialization/parse + SemanticKey stability
        {
            ok &= Check(StringToMaterialShadingModel("Hair") == MaterialShadingModel::Hair,
                        "StringToMaterialShadingModel('Hair') failed");
            ok &= Check(std::string(MaterialShadingModelToString(MaterialShadingModel::Hair)) == "Hair",
                        "MaterialShadingModelToString(Hair) failed");

            MaterialGraphDocument hairDoc = MaterialGraph::Create("HairV2");
            hairDoc.Identity = 531401ull;
            hairDoc.SchemaVersion = 2u;
            hairDoc.ShadingModel = "Hair";
            hairDoc.SurfaceType = "Cutout";
            hairDoc.CullMode = "None";

            std::string serialized;
            MaterialGraphDiagnostic gDiag{};
            const bool serOk = MaterialGraph::Serialize(hairDoc, serialized, &gDiag);
            ok &= Check(serOk, "Serialize Hair MaterialGraph failed: " + gDiag.Message);
            ok &= Check(serialized.find("schemaVersion: 2") != std::string::npos &&
                        serialized.find("shadingModel: \"Hair\"") != std::string::npos,
                        "Hair MaterialGraph serialization missing v2 shadingModel=Hair");

            MaterialGraphDocument reparsed{};
            const bool parseOk = MaterialGraph::Parse(serialized, reparsed, &gDiag);
            ok &= Check(parseOk, "Reparse Hair MaterialGraph failed: " + gDiag.Message);
            ok &= Check(reparsed.ShadingModel == "Hair" && reparsed.SchemaVersion == 2u,
                        "Reparsed Hair MaterialGraph lost shadingModel or schemaVersion");

            MaterialHLSLSource srcA{}, srcB{};
            const bool lowerOk = MaterialGraphHLSL::Lower(hairDoc, srcA, &gDiag) &&
                                 MaterialGraphHLSL::Lower(reparsed, srcB, &gDiag);
            ok &= Check(lowerOk, "Lower Hair MaterialGraph failed: " + gDiag.Message);
            ok &= Check(!srcA.SemanticKey.empty() && srcA.SemanticKey == srcB.SemanticKey,
                        "Hair MaterialGraph SemanticKey mismatch across serialize/reparse");
        }

        // 2. BuiltinMasterMaterials::kHair (ListBuiltinPaths stays at 6) + HLSL lowering + VisBuffer eligibility
        {
            const auto coreList = BuiltinMasterMaterials::ListBuiltinPaths();
            const auto allList = BuiltinMasterMaterials::ListAllBuiltinPaths();
            ok &= Check(coreList.size() == 6u && allList.size() >= 9u,
                        "BuiltinMasterMaterials ListBuiltinPaths must stay at 6 while ListAllBuiltinPaths includes Skin+Eye+Hair");
            const auto* hairMaster = BuiltinMasterMaterials::FindBuiltin(BuiltinMasterMaterials::kHair);
            ok &= Check(hairMaster != nullptr && hairMaster->ShadingModel == "Hair" &&
                        hairMaster->SurfaceType == "Cutout" && hairMaster->CullMode == "None" &&
                        hairMaster->Identity == 360311ull,
                        "BuiltinMasterMaterials::kHair metadata invalid");
            if (hairMaster) {
                MaterialHLSLSource hairSrc{};
                MaterialGraphDiagnostic hairDiag{};
                const bool lowOk = MaterialGraphHLSL::Lower(*hairMaster, hairSrc, &hairDiag);
                ok &= Check(lowOk, "M_Hair failed HLSL lowering: " + hairDiag.Message);
                ok &= Check(hairSrc.SurfaceFunction.find("surface.ShadingModelID = 8u;") != std::string::npos &&
                            hairSrc.SurfaceFunction.find("surface.HairTangent = ") != std::string::npos &&
                            hairSrc.SurfaceFunction.find("surface.HairScatter = ") != std::string::npos &&
                            hairSrc.SurfaceFunction.find("surface.HairBacklit = ") != std::string::npos,
                            "M_Hair lowered HLSL missing ShadingModelID = 8u or Hair pins");
                MaterialGraphBindlessEligibility visElig{};
                const bool visOk = MaterialGraphHLSL::EvaluateBindlessComputeEligibility(*hairMaster, visElig, &hairDiag);
                ok &= Check(visOk && visElig.Eligible,
                            "M_Hair must be VisBuffer compute eligible: " + visElig.Reason + " " + hairDiag.Message);
            }
        }

        // 3. FromExpression {DefaultLit, Hair} + MaterialInstance override inheritance
        {
            MaterialGraphDocument feDoc = MaterialGraph::Create("HairFromExpr");
            feDoc.Identity = 531402ull;
            feDoc.SchemaVersion = 2u;
            feDoc.ShadingModel = "FromExpression";
            feDoc.ShadingModels = { "DefaultLit", "Hair" };
            feDoc.Nodes.front().Inputs.push_back(MakePin("ShadingModel", MaterialValueType::Float, { 1.0f }));
            MaterialGraphNode idNode{};
            idNode.ID = 2ull;
            idNode.Type = "ShadingModelId";
            idNode.Properties.push_back({ "model", std::string("Hair"), {} });
            idNode.Outputs.push_back(MakePin("id", MaterialValueType::Float));
            feDoc.Nodes.push_back(std::move(idNode));
            feDoc.Connections.push_back({ { 2ull, "id" }, { 1ull, "ShadingModel" } });

            MaterialHLSLSource feSrc{};
            MaterialGraphDiagnostic feDiag{};
            MaterialGraphBindlessEligibility feVisElig{};
            const bool feLowOk = MaterialGraphHLSL::Lower(feDoc, feSrc, &feDiag);
            ok &= Check(feLowOk, "FromExpression {DefaultLit, Hair} failed HLSL lowering: " + feDiag.Message);
            ok &= Check(feSrc.SurfaceFunction.find("8u") != std::string::npos &&
                        MaterialGraphHLSL::EvaluateBindlessComputeEligibility(feDoc, feVisElig, &feDiag) &&
                        feVisElig.Eligible,
                        "FromExpression {DefaultLit, Hair} missing 8u branch or VisBuffer eligibility");

            MaterialInstanceDocument inst = MaterialInstanceCodec::Create("HairInstance", BuiltinMasterMaterials::kHair);
            inst.Identity = 531403ull;
            inst.ScalarOverrides["Backlit"] = MaterialValue{ MaterialValueType::Float, { 0.85f } };
            inst.ScalarOverrides["Scatter"] = MaterialValue{ MaterialValueType::Float, { 0.75f } };
            const std::filesystem::path tempRoot = std::filesystem::temp_directory_path() / "kite_s14_hair_cpu";
            std::error_code ec;
            std::filesystem::remove_all(tempRoot, ec);
            std::filesystem::create_directories(tempRoot, ec);
            ScopedAssetDir scopedDir(tempRoot);
            ok &= Check(MaterialInstanceCodec::Save(tempRoot / "MI_Hair.kiteasset", inst), "Save MI_Hair failed");
            ResolvedMaterialInstance resolved{};
            const bool resOk = MaterialInstanceResolver::ResolveFromPath("MI_Hair.kiteasset", resolved, &feDiag);
            ok &= Check(resOk, "Resolve MI_Hair failed: " + feDiag.Message);
            ok &= Check(resolved.EffectiveMasterGraph.ShadingModel == "Hair" &&
                        !resolved.EffectiveMasterGraph.Nodes.empty(),
                        "Resolved MI_Hair parent invalid");
            std::filesystem::remove_all(tempRoot, ec);
        }

        // 4. Documented RayTracingCommon simplification + CPU Marschner peak-angle verification
        {
            const std::string rtCommon = ReadRepoFile("Engine/Resources/Shaders/RayTracingCommon.hlsli");
            ok &= Check(rtCommon.find("Hair (S14)") != std::string::npos,
                        "RayTracingCommon.hlsli missing documented Hair (S14) RT hit simplification comment");

            // At thetaV = +15 deg, expected longitudinal M peaks:
            // R: thetaH = -4 deg -> thetaL = -23 deg
            // TT: thetaH = +2 deg -> thetaL = -11 deg (at phi=PI)
            // TRT: thetaH = +8 deg -> thetaL = +1 deg (at phi=0)
            const float thetaV = 15.0f * (kPi / 180.0f);
            const glm::vec3 T(0.0f, 1.0f, 0.0f);
            const glm::vec3 V(std::cos(thetaV), std::sin(thetaV), 0.0f);
            float peakR = -999.0f, peakTT = -999.0f, peakTRT = -999.0f;
            float bestR = -1.0f, bestTT = -1.0f, bestTRT = -1.0f;
            for (int deg = -60; deg <= 60; deg += 1) {
                const float tL = static_cast<float>(deg) * (kPi / 180.0f);
                const glm::vec3 Lfront(std::cos(tL), std::sin(tL), 0.0f);
                const glm::vec3 Lback(-std::cos(tL), std::sin(tL), 0.0f);
                const auto eF = CpuEvaluateHairLobes({0.45f, 0.25f, 0.14f}, 0.5f, 0.35f, 0.4f, 0.6f, T, V, Lfront, 1.0f);
                const auto eB = CpuEvaluateHairLobes({0.45f, 0.25f, 0.14f}, 0.5f, 0.35f, 0.4f, 0.6f, T, V, Lback, 1.0f);
                if (eF.R.r > bestR) { bestR = eF.R.r; peakR = static_cast<float>(deg); }
                if (eB.TT.r > bestTT) { bestTT = eB.TT.r; peakTT = static_cast<float>(deg); }
                if (eF.TRT.r > bestTRT) { bestTRT = eF.TRT.r; peakTRT = static_cast<float>(deg); }
            }
            ok &= Check(peakR < -19.0f && peakTT > peakR && peakTRT > peakTT,
                        "CPU Marschner R < TT < TRT cuticle shift ordering violated");
        }

        std::cout << (ok ? "[PASS] TestCpuHairShading\n" : "[FAIL] TestCpuHairShading\n");
        return ok;
    }

    void CleanupGpuSubsystems() {
        RHI::RHIBindlessRegistry::Get().Shutdown();
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool TestGpuHairShading(RHI::RHIType backend,
                            const char* tag,
                            bool enableValidation,
                            uint32_t perfFrames,
                            std::vector<uint8_t>* outOrbitFinalRGBA) {
        std::cout << "[HAIR_GPU] Starting " << tag << "\n";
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

        // ---------------------------------------------------------------------
        // GPU Test 1: [HAIR_LOBE_PARITY] HairShadingCommon.hlsli vs CPU Reference
        // ---------------------------------------------------------------------
        {
            const RHI::RHIShaderFormat fmt =
                (backend == RHI::RHIType::Vulkan) ? RHI::RHIShaderFormat::SPIRV : RHI::RHIShaderFormat::DXIL;
            RHI::RHIShaderCompileResult res{};
            ok &= Check(CompileHLSLCompute(kHairParityComputeHLSL, "HairParitySweep.hlsl", "CSHairSweep", fmt, shaderDir, res),
                        std::string(tag) + ": HairParitySweep compile failed");
            if (ok) {
                const auto layoutDesc = res.Reflection.BuildPipelineLayoutDesc(0u);
                RHI::RHIPipelineLayout layout;
                RHI::RHIDescriptorPool pool;
                RHI::RHIDescriptorPoolDesc pdesc{};
                pdesc.MaxDescriptorSets = 2u;
                pdesc.MaxStorageStructuredBuffers = 2u;
                ok &= Check(layout.Init(layoutDesc) && !layoutDesc.DescriptorSets.empty() && pool.Init(pdesc),
                            std::string(tag) + ": HairParity layout/pool init failed");

                constexpr uint32_t kFloats = 61u * 2u * 4u;
                RHI::RHIBuffer outBuf, rbBuf;
                ok &= Check(outBuf.Init(RHI::RHIBufferDesc::Structured(kFloats, sizeof(float), true, RHI::RHIMemoryLocation::Device, "S14HairLobeOut")),
                            std::string(tag) + ": HairParity outBuf init failed");
                RHI::RHIBufferDesc rbDesc{};
                rbDesc.Size = kFloats * sizeof(float);
                rbDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
                rbDesc.DebugName = "S14HairLobeRB";
                ok &= Check(rbBuf.Init(rbDesc), std::string(tag) + ": HairParity rbBuf init failed");

                nri::DescriptorSet* set0 = pool.AllocateDescriptorSet(layout, 0u);
                nri::Pipeline* pso = RHI::RHIPipelineCache::Get().GetOrCreateComputePipeline({ &layout, res.Bytecode });
                const std::array<nri::Descriptor*, 1> uavs = { outBuf.GetUAV() };
                ok &= Check(set0 && pso && pool.UpdateBufferRange(set0, 0u, 0u, uavs),
                            std::string(tag) + ": HairParity descriptor update failed");

                RHI::RHICommandBuffer cmd;
                if (cmd.Init(device.GetGraphicsQueue()) && cmd.Begin()) {
                    cmd.KeepAlive(outBuf.AcquireLease());
                    cmd.KeepAlive(rbBuf.AcquireLease());
                    cmd.TransitionBuffer(outBuf.GetNative(), RHI::RHIAccess::None, RHI::RHIAccess::ShaderResourceStorage);
                    cmd.SetPipelineLayout(nri::BindPoint::COMPUTE, layout);
                    pool.Bind(cmd.GetNative());
                    RHI::RHIDescriptorPool::BindDescriptorSet(cmd.GetNative(), 0u, set0, nri::BindPoint::COMPUTE);
                    cmd.SetPipeline(pso);
                    cmd.Dispatch(1u, 1u, 1u);
                    cmd.TransitionBuffer(outBuf.GetNative(), RHI::RHIAccess::ShaderResourceStorage, RHI::RHIAccess::CopySource);
                    cmd.CopyBuffer(*rbBuf.GetNative(), 0ull, *outBuf.GetNative(), 0ull, kFloats * sizeof(float));
                    cmd.TransitionBuffer(outBuf.GetNative(), RHI::RHIAccess::CopySource, RHI::RHIAccess::ShaderResourceStorage);
                    ok &= Check(cmd.End() && cmd.Submit() && device.WaitIdle(),
                                std::string(tag) + ": HairParity compute submit failed");
                } else {
                    ok = false;
                }

                if (const float* gpuVals = static_cast<const float*>(rbBuf.Map())) {
                    const float thetaV = 15.0f * (kPi / 180.0f);
                    const glm::vec3 T(0.0f, 1.0f, 0.0f);
                    const glm::vec3 V(std::cos(thetaV), std::sin(thetaV), 0.0f);
                    const glm::vec3 baseCol(0.45f, 0.25f, 0.14f);

                    float cpuPeakR = 0.0f, cpuPeakTT = 0.0f, cpuPeakTRT = 0.0f;
                    float gpuPeakR = 0.0f, gpuPeakTT = 0.0f, gpuPeakTRT = 0.0f;
                    float cMaxR = -1.0f, cMaxTT = -1.0f, cMaxTRT = -1.0f;
                    float gMaxR = -1.0f, gMaxTT = -1.0f, gMaxTRT = -1.0f;
                    double cpuEnergy = 0.0, diffEnergy = 0.0;

                    for (uint32_t i = 0u; i < 61u; ++i) {
                        const float deg = -60.0f + static_cast<float>(i) * 2.0f;
                        const float tL = deg * (kPi / 180.0f);
                        const glm::vec3 Lf(std::cos(tL), std::sin(tL), 0.0f);
                        const glm::vec3 Lb(-std::cos(tL), std::sin(tL), 0.0f);
                        const auto cF = CpuEvaluateHairLobes(baseCol, 0.5f, 0.35f, 0.4f, 0.6f, T, V, Lf, 1.0f);
                        const auto cB = CpuEvaluateHairLobes(baseCol, 0.5f, 0.35f, 0.4f, 0.6f, T, V, Lb, 1.0f);
                        const uint32_t fOff = (i * 2u + 0u) * 4u;
                        const uint32_t bOff = (i * 2u + 1u) * 4u;

                        const float gR = gpuVals[fOff + 0u];
                        const float gTT = gpuVals[bOff + 1u];
                        const float gTRT = gpuVals[fOff + 2u];
                        if (cF.R.r > cMaxR) { cMaxR = cF.R.r; cpuPeakR = deg; }
                        if (cB.TT.r > cMaxTT) { cMaxTT = cB.TT.r; cpuPeakTT = deg; }
                        if (cF.TRT.r > cMaxTRT) { cMaxTRT = cF.TRT.r; cpuPeakTRT = deg; }
                        if (gR > gMaxR) { gMaxR = gR; gpuPeakR = deg; }
                        if (gTT > gMaxTT) { gMaxTT = gTT; gpuPeakTT = deg; }
                        if (gTRT > gMaxTRT) { gMaxTRT = gTRT; gpuPeakTRT = deg; }

                        cpuEnergy += static_cast<double>(cF.R.r + cF.TT.r + cF.TRT.r + cF.DualScatter.r) +
                                     static_cast<double>(cB.R.r + cB.TT.r + cB.TRT.r + cB.DualScatter.r);
                        diffEnergy += std::abs(static_cast<double>(gR) - cF.R.r) +
                                      std::abs(static_cast<double>(gTT) - cB.TT.r) +
                                      std::abs(static_cast<double>(gTRT) - cF.TRT.r) +
                                      std::abs(static_cast<double>(gpuVals[fOff + 3u]) - cF.DualScatter.r);
                    }
                    rbBuf.Unmap();
                    const float errR = std::abs(gpuPeakR - cpuPeakR);
                    const float errTT = std::abs(gpuPeakTT - cpuPeakTT);
                    const float errTRT = std::abs(gpuPeakTRT - cpuPeakTRT);
                    const double relEnergyErrPct = 100.0 * diffEnergy / (std::max)(cpuEnergy, 1e-6);
                    std::cout << "[HAIR_LOBE_PARITY] " << tag
                              << " peakErrDeg=(R:" << errR << ",TT:" << errTT << ",TRT:" << errTRT << ")"
                              << " energyErrPct=" << std::fixed << std::setprecision(4) << relEnergyErrPct << "%\n";
                    ok &= Check(errR <= 1.0f && errTT <= 1.0f && errTRT <= 1.0f && relEnergyErrPct <= 5.0,
                                std::string(tag) + ": Hair Marschner GPU vs CPU lobe parity exceeded thresholds (<=1 deg, <=5%)");
                } else {
                    ok = false;
                }
            }
        }

        // Initialize RenderService after standalone compute check
        auto& svc = RenderService::Get();
        if (!Check(svc.Init(), std::string(tag) + ": RenderService::Init failed")) {
            CleanupGpuSubsystems();
            return false;
        }

        const std::filesystem::path tempRoot =
            std::filesystem::temp_directory_path() / (std::string("kite_s14_hair_gpu_") + tag);
        std::error_code ec;
        std::filesystem::remove_all(tempRoot, ec);
        std::filesystem::create_directories(tempRoot, ec);
        ScopedAssetDir scopedDir(tempRoot);

        constexpr uint32_t kW = 256u, kH = 256u;
        RHI::RHITexture colTex, depTex;
        auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S14HairCol");
        colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
        ok &= Check(colTex.Init(colDesc) &&
                    depTex.Init(RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S14HairDep")),
                    std::string(tag) + ": RenderTarget init failed");

        auto quadMesh = CreateFrontQuadMesh(1.0f, 1.0f);
        ok &= Check(quadMesh != nullptr, std::string(tag) + ": Quad mesh init failed");

        uint64_t frameNum = 10ull;

        auto makeSettings = [&](GeometryVisibilityMode route, bool enableTaa, bool enableShadows) {
            SceneRenderSettings s = TestSupport::MakeMinimalRenderSettings();
            s.EnableShadows = enableShadows;
            s.EnableVirtualShadowMaps = enableShadows;
            s.ForceM23Shadows = false;
            s.EnableTAA = enableTaa;
            s.EnableSkybox = false;
            s.EnableToneMapping = true;
            s.ToneMappingMode = 3; // Linear Bypass
            s.Gamma = 1.0f;
            s.UseExactSRGBOETF = false;
            s.Exposure = 1.0f;
            s.GeometryRouteMode = route;
            s.EnableBindlessMaterials = true;
            s.EnableDeferredLightingTileBinning = (route == GeometryVisibilityMode::VisibilityIndexed);
            return s;
        };

        auto renderView = [&](RenderWorld& w, const PerspectiveCamera& cam, RHI::RHITexture& cTex, RHI::RHITexture& dTex,
                              uint32_t vw, uint32_t vh, GeometryVisibilityMode route, uint64_t viewKey,
                              bool enableTaa, bool enableShadows,
                              std::vector<uint8_t>* outPx, uint32_t* outCharTiles = nullptr) -> bool {
            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = vw;
            req.Height = vh;
            req.Camera = cam;
            req.Settings = makeSettings(route, enableTaa, enableShadows);
            req.ColorTarget = &cTex;
            req.DepthTarget = &dTex;
            req.ViewInstanceKey = viewKey;
            const uint32_t nFrames = (outCharTiles && route == GeometryVisibilityMode::VisibilityIndexed) ? 4u : 2u;
            for (uint32_t wi = 0u; wi < nFrames; ++wi) {
                req.CameraCut = (wi == 0u);
                req.ProfilerFrameIndex = frameNum++;
                if (!svc.RenderView(w, req).Success) return false;
                if (enableValidation) {
                    if (!device.WaitIdle(15000u)) return false;
                }
            }
            if (!device.WaitIdle(15000u)) return false;
            if (outCharTiles) {
                *outCharTiles = svc.GetLastFrameDiagnostics().DeferredTileBinningTelemetry.CharacterTiles;
            }
            return outPx ? ReadbackRGBA8Image(device, cTex, *outPx) : true;
        };

        // ---------------------------------------------------------------------
        // GPU Test 2: [HAIR_CARD_BACKLIT_SCATTER] M_Hair Cutout Backlit & Scatter + Fwd/Vis parity
        // ---------------------------------------------------------------------
        {
            auto renderHairCard = [&](GeometryVisibilityMode route, glm::vec3 sunDir, float backlit, float scatter,
                                      std::vector<uint8_t>& outPx, uint32_t* outChar = nullptr) -> bool {
                PerspectiveCamera cam;
                cam.SetPerspective(45.0f, 1.0f, 0.1f, 50.0f);
                cam.SetPosition({ 0.0f, 0.0f, 2.2f });

                RenderWorld w;
                w.Skybox.Authored = true;
                w.Skybox.Enabled = false;
                w.Skybox.EnvironmentLighting = false;
                RenderDirectionalLight sun{};
                sun.Direction = glm::normalize(sunDir);
                sun.Color = { 1.0f, 1.0f, 1.0f };
                sun.Intensity = 0.55f;
                w.DirectionalLight = sun;

                RenderMeshRecord mr{};
                mr.NativeMesh = quadMesh;
                mr.NativeView = quadMesh->CaptureView();
                RenderMeshInstance inst{};
                inst.EntityID = 531410u;
                inst.StableUUID = 531410ull;
                inst.WorldTransform = glm::mat4(1.0f);
                inst.PrevWorldTransform = inst.WorldTransform;
                RenderMaterialRecord matR{};
                matR.MaterialPath = BuiltinMasterMaterials::kHair;
                matR.UseMaterialGraph = true;
                matR.ShadingModelUE = MaterialShadingModel::Hair;
                matR.GraphOverrides.push_back({ "RootColor", RenderGraphOverrideType::Float3, { 0.45f, 0.25f, 0.15f, 0.0f } });
                matR.GraphOverrides.push_back({ "TipColor", RenderGraphOverrideType::Float3, { 0.55f, 0.35f, 0.22f, 0.0f } });
                matR.GraphOverrides.push_back({ "Backlit", RenderGraphOverrideType::Float, { backlit, 0.0f, 0.0f, 0.0f } });
                matR.GraphOverrides.push_back({ "Scatter", RenderGraphOverrideType::Float, { scatter, 0.0f, 0.0f, 0.0f } });
                matR.GraphOverrides.push_back({ "AlphaMaskCutoff", RenderGraphOverrideType::Float, { 0.30f, 0.0f, 0.0f, 0.0f } });
                matR.ContentRevision = 1ull;
                w.EmplaceMeshInstance(inst, mr, matR);

                return renderView(w, cam, colTex, depTex, kW, kH, route, 0x531401ull, false, false, &outPx, outChar);
            };

            std::vector<uint8_t> blLowPx, blHighPx, blFwdPx, scLowPx, scHighPx;
            uint32_t visChar = 0u;
            ok &= Check(renderHairCard(GeometryVisibilityMode::VisibilityIndexed, { 0.0f, 0.20f, -0.98f }, 0.0f, 0.0f, blLowPx) &&
                        renderHairCard(GeometryVisibilityMode::VisibilityIndexed, { 0.0f, 0.20f, -0.98f }, 0.90f, 0.0f, blHighPx, &visChar) &&
                        renderHairCard(GeometryVisibilityMode::CPUForward,        { 0.0f, 0.20f, -0.98f }, 0.90f, 0.0f, blFwdPx) &&
                        renderHairCard(GeometryVisibilityMode::VisibilityIndexed, { 0.0f, 0.25f,  0.97f }, 0.35f, 0.0f, scLowPx) &&
                        renderHairCard(GeometryVisibilityMode::VisibilityIndexed, { 0.0f, 0.25f,  0.97f }, 0.35f, 0.90f, scHighPx),
                        std::string(tag) + ": Hair card backlit/scatter renders failed");

            const auto cLowB = SampleRGB01(blLowPx, kW, kH, kW / 2u, kH / 2u);
            const auto cHighB = SampleRGB01(blHighPx, kW, kH, kW / 2u, kH / 2u);
            const auto cLowS = SampleRGB01(scLowPx, kW, kH, kW / 2u, kH / 2u);
            const auto cHighS = SampleRGB01(scHighPx, kW, kH, kW / 2u, kH / 2u);
            const auto cCorner = SampleRGB01(blHighPx, kW, kH, kW - 16u, kH - 16u); // Cutout outer edge margin
            const double fvPsnr = ComputePSNR(blFwdPx, blHighPx);
            std::cout << "[HAIR_CARD_BACKLIT_SCATTER] " << tag
                      << " CharacterTiles=" << visChar
                      << " backlitR=(" << cLowB[0] << "->" << cHighB[0] << ")"
                      << " scatterR=(" << cLowS[0] << "->" << cHighS[0] << ")"
                      << " cornerR=" << cCorner[0]
                      << " fwdVsVisPSNR=" << std::fixed << std::setprecision(2) << fvPsnr << " dB\n";
            ok &= Check(visChar > 0u && cHighB[0] > cLowB[0] + 0.08f && cHighS[0] > cLowS[0] + 0.04f &&
                        cCorner[0] < 0.05f && fvPsnr >= 45.0,
                        std::string(tag) + ": M_Hair backlit/scatter/cutout/FwdVsVis parity check failed");
        }

        // ---------------------------------------------------------------------
        // GPU Test 3: [HAIR_TAA_VSM_ORBIT] Multi-card orbit with TAA + VSM (no flicker)
        // ---------------------------------------------------------------------
        {
            RenderWorld w;
            w.Skybox.Authored = true;
            w.Skybox.Enabled = false;
            w.Skybox.EnvironmentLighting = false;
            RenderDirectionalLight sun{};
            sun.Direction = glm::normalize(glm::vec3(0.35f, 0.55f, 0.75f));
            sun.Color = { 1.0f, 0.97f, 0.92f };
            sun.Intensity = 1.35f;
            w.DirectionalLight = sun;

            RenderMeshRecord mr{};
            mr.NativeMesh = quadMesh;
            mr.NativeView = quadMesh->CaptureView();

            const std::array<float, 4> yawDeg = { -22.0f, -7.0f, 8.0f, 24.0f };
            const std::array<float, 4> zOff = { -0.18f, -0.06f, 0.06f, 0.18f };
            for (uint32_t ci = 0u; ci < 4u; ++ci) {
                RenderMeshInstance inst{};
                inst.EntityID = 531420u + ci;
                inst.StableUUID = 531420ull + ci;
                glm::mat4 m(1.0f);
                m = glm::translate(m, glm::vec3(0.0f, 0.0f, zOff[ci]));
                m = glm::rotate(m, glm::radians(yawDeg[ci]), glm::vec3(0.0f, 1.0f, 0.0f));
                inst.WorldTransform = m;
                inst.PrevWorldTransform = m;

                RenderMaterialRecord matR{};
                matR.MaterialPath = BuiltinMasterMaterials::kHair;
                matR.UseMaterialGraph = true;
                matR.ShadingModelUE = MaterialShadingModel::Hair;
                matR.ContentRevision = 1ull;
                w.EmplaceMeshInstance(inst, mr, matR);
            }

            std::vector<uint8_t> prevPx, curPx;
            double maxStepRMS = 0.0;
            bool orbitOk = true;
            constexpr uint32_t kOrbitFrames = 8u;
            for (uint32_t fi = 0u; fi < kOrbitFrames; ++fi) {
                const float angleDeg = -18.0f + 36.0f * (static_cast<float>(fi) / 7.0f);
                const float angleRad = glm::radians(angleDeg);
                PerspectiveCamera cam;
                cam.SetPerspective(45.0f, 1.0f, 0.1f, 50.0f);
                cam.SetPosition({ 2.4f * std::sin(angleRad), 0.0f, 2.4f * std::cos(angleRad) });
                cam.SetRotation({ 0.0f, angleDeg, 0.0f });

                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = kW;
                req.Height = kH;
                req.Camera = cam;
                req.Settings = makeSettings(GeometryVisibilityMode::VisibilityIndexed, true, true);
                req.ColorTarget = &colTex;
                req.DepthTarget = &depTex;
                req.ViewInstanceKey = 0x531402ull;
                req.CameraCut = (fi == 0u);
                req.ProfilerFrameIndex = frameNum++;
                if (!svc.RenderView(w, req).Success || !device.WaitIdle(15000u) || !ReadbackRGBA8Image(device, colTex, curPx)) {
                    orbitOk = false;
                    break;
                }
                if (fi > 0u) {
                    maxStepRMS = (std::max)(maxStepRMS, ComputeRMS(prevPx, curPx));
                }
                prevPx = curPx;
            }
            if (svc.GetSceneRendererForTest()) {
                svc.GetSceneRendererForTest()->RetireView(0x531402ull);
            }
            std::cout << "[HAIR_TAA_VSM_ORBIT] " << tag
                      << " frames=" << kOrbitFrames << " maxStepRMS=" << std::fixed << std::setprecision(4) << maxStepRMS << "\n";
            ok &= Check(orbitOk && maxStepRMS < 0.25,
                        std::string(tag) + ": Hair card TAA+VSM orbit unstable or exhibited flicker spike");
            if (outOrbitFinalRGBA) *outOrbitFinalRGBA = std::move(prevPx);
        }

        if (svc.GetSceneRendererForTest()) {
            svc.GetSceneRendererForTest()->RetireView(0x531401ull);
        }
        colTex.Shutdown();
        depTex.Shutdown();
        ok &= Check(device.WaitIdle(15000u), std::string(tag) + ": WaitIdle before 1080p perf test failed");

        // ---------------------------------------------------------------------
        // GPU Test 4: [HAIR_PERF_1080P] Hero Hair (~50% 1080p) <= 1.5 ms over DefaultLit
        // ---------------------------------------------------------------------
        {
            constexpr uint32_t k1080W = 1920u, k1080H = 1080u;
            RHI::RHITexture col1080, dep1080;
            auto cd1080 = RHI::RHITextureDesc::RenderTarget2D(k1080W, k1080H, RHI::RHITextureFormat::RGBA8_UNORM, "S14PerfCol1080");
            cd1080.Usage = cd1080.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
            ok &= Check(col1080.Init(cd1080) &&
                        dep1080.Init(RHI::RHITextureDesc::DepthStencil2D(k1080W, k1080H, RHI::RHITextureFormat::D32_FLOAT, "S14PerfDep1080")),
                        std::string(tag) + ": 1080p target init failed");

            PerspectiveCamera cam;
            cam.SetPerspective(45.0f, static_cast<float>(k1080W) / static_cast<float>(k1080H), 0.1f, 50.0f);
            cam.SetPosition({ 0.0f, 0.0f, 2.45f }); // Quad [-1,1] covers ~50% of 1080p screen tiles

            auto measureVisLightMs = [&](bool useHair, double& outMs, uint32_t& outCharTiles) -> bool {
                RenderWorld w;
                w.Skybox.Authored = true;
                w.Skybox.Enabled = false;
                w.Skybox.EnvironmentLighting = false;
                RenderDirectionalLight sun{};
                sun.Direction = glm::normalize(glm::vec3(0.25f, 0.45f, 0.85f));
                sun.Color = { 1.0f, 0.98f, 0.94f };
                sun.Intensity = 1.2f;
                w.DirectionalLight = sun;

                RenderMeshRecord mr{};
                mr.NativeMesh = quadMesh;
                mr.NativeView = quadMesh->CaptureView();
                RenderMeshInstance inst{};
                inst.EntityID = useHair ? 531451u : 531450u;
                inst.StableUUID = inst.EntityID;
                inst.WorldTransform = glm::mat4(1.0f);
                inst.PrevWorldTransform = inst.WorldTransform;
                RenderMaterialRecord matR{};
                matR.MaterialPath = useHair ? BuiltinMasterMaterials::kHair : BuiltinMasterMaterials::kStandardPBR;
                matR.UseMaterialGraph = true;
                matR.ShadingModelUE = useHair ? MaterialShadingModel::Hair : MaterialShadingModel::DefaultLit;
                if (useHair) {
                    matR.GraphOverrides.push_back({ "AlphaMaskCutoff", RenderGraphOverrideType::Float, { 0.0f, 0.0f, 0.0f, 0.0f } });
                }
                matR.ContentRevision = 1ull;
                w.EmplaceMeshInstance(inst, mr, matR);

                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = k1080W;
                req.Height = k1080H;
                req.Camera = cam;
                req.Settings = makeSettings(GeometryVisibilityMode::VisibilityIndexed, false, false);
                req.ColorTarget = &col1080;
                req.DepthTarget = &dep1080;
                req.ViewInstanceKey = 0x531403ull;
                const uint32_t warmupFrames = enableValidation ? 4u : 6u;
                const uint32_t measureFrames = (perfFrames > 0u) ? perfFrames : (enableValidation ? 2u : 8u);
                std::vector<double> samples;
                samples.reserve(measureFrames);
                outCharTiles = 0u;
                for (uint32_t fi = 0u; fi < warmupFrames + measureFrames; ++fi) {
                    req.CameraCut = (fi == 0u);
                    req.ProfilerFrameIndex = frameNum++;
                    if (!svc.RenderView(w, req).Success) return false;
                    if (!device.WaitIdle(15000u)) return false;
                    if (fi >= warmupFrames) {
                        outCharTiles = svc.GetLastFrameDiagnostics().DeferredTileBinningTelemetry.CharacterTiles;
                        if (svc.GetSceneRendererForTest() &&
                            svc.GetSceneRendererForTest()->IsLastGPUTimestampValid()) {
                            double dlMs = 0.0;
                            for (const auto& p : svc.GetSceneRendererForTest()->GetLastGPUTimingFrame().Passes) {
                                if (p.Name == "VisDeferredLighting") {
                                    dlMs = p.Milliseconds;
                                    break;
                                }
                            }
                            if (dlMs > 0.0) samples.push_back(dlMs);
                        }
                    }
                }
                if (svc.GetSceneRendererForTest()) {
                    svc.GetSceneRendererForTest()->RetireView(0x531403ull);
                }
                if (samples.empty()) return false;
                std::sort(samples.begin(), samples.end());
                outMs = samples[samples.size() / 2u];
                return true;
            };

            double pbrMs = 0.0, hairMs = 0.0;
            uint32_t pbrChar = 0u, hairChar = 0u;
            ok &= Check(measureVisLightMs(false, pbrMs, pbrChar) &&
                        measureVisLightMs(true, hairMs, hairChar),
                        std::string(tag) + ": 1080p Hair vs DefaultLit perf measurement failed");
            const double deltaMs = hairMs - pbrMs;
            std::cout << "[HAIR_PERF_1080P] " << tag
                      << " validation=" << (enableValidation ? 1 : 0)
                      << " CharacterTiles=" << hairChar
                      << " DefaultLit_Ms=" << std::fixed << std::setprecision(4) << pbrMs
                      << " Hair_Ms=" << hairMs
                      << " Delta_Ms=" << deltaMs << "\n";
            ok &= Check(pbrChar == 0u && hairChar >= 8000u,
                        std::string(tag) + ": Expected DefaultLit CharacterTiles=0 and ~50% Hair CharacterTiles>=8000");
#if defined(NDEBUG)
            if (!enableValidation) {
                ok &= Check(deltaMs <= 1.500,
                            std::string(tag) + ": Release 1080p Hair extra shading cost exceeded 1.500 ms budget (" +
                            std::to_string(deltaMs) + " ms)");
            }
#endif
            col1080.Shutdown();
            dep1080.Shutdown();
        }

        std::filesystem::remove_all(tempRoot, ec);
        ok &= Check(device.WaitIdle(15000u), std::string(tag) + ": Final WaitIdle failed");
        ok &= Check(RHI::GetRHIValidationErrorCount() == valBefore,
                    std::string(tag) + ": NRI validation errors detected");
        svc.Shutdown();
        CleanupGpuSubsystems();
        std::cout << (ok ? "[PASS] TestGpuHairShading(" : "[FAIL] TestGpuHairShading(") << tag << ")\n";
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    bool runCpu = true;
    bool runGpu = true;
    bool enableValidation = true;
    bool runD3D12 = true;
    bool runVulkan = true;
    uint32_t perfFrames = 0u;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--cpu-only") runGpu = false;
        else if (arg == "--gpu") runCpu = false;
        else if (arg == "--no-validation") enableValidation = false;
        else if (arg == "--frames" && (i + 1) < argc) {
            perfFrames = static_cast<uint32_t>(std::max(1, std::atoi(argv[++i])));
        } else if (arg == "--backend" && (i + 1) < argc) {
            const std::string_view be(argv[++i]);
            runD3D12 = (be == "d3d12");
            runVulkan = (be == "vulkan");
        }
    }

    bool ok = true;
    if (runCpu) {
        ok &= Check(TestCpuHairShading(), "TestCpuHairShading");
    }
    if (runGpu) {
        std::vector<uint8_t> d3dOrbit, vkOrbit;
        if (runD3D12) {
            ok &= Check(TestGpuHairShading(RHI::RHIType::Direct3D12, "D3D12", enableValidation, perfFrames, &d3dOrbit),
                        "TestGpuHairShading(D3D12)");
        }
        if (runVulkan) {
            ok &= Check(TestGpuHairShading(RHI::RHIType::Vulkan, "Vulkan", enableValidation, perfFrames, &vkOrbit),
                        "TestGpuHairShading(Vulkan)");
        }
        if (runD3D12 && runVulkan && !d3dOrbit.empty() && !vkOrbit.empty()) {
            const double crossPsnr = ComputePSNR(d3dOrbit, vkOrbit);
            std::cout << "[HAIR_TAA_VSM_CROSS_BACKEND] PSNR=" << std::fixed << std::setprecision(2) << crossPsnr << " dB\n";
            ok &= Check(crossPsnr >= 45.0, "D3D12 vs Vulkan Hair TAA+VSM orbit PSNR below 45 dB");
        }
    }
    return ok ? 0 : 1;
}
