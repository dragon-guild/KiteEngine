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
#include <Kite/MaterialFunction.hpp>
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

    std::string ReadRepoFile(const char* relPath) {
        const std::filesystem::path p = std::filesystem::path(KITE_SOURCE_DIR) / relPath;
        std::ifstream f(p, std::ios::binary);
        if (!f.is_open()) return {};
        return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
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
        rbDesc.DebugName = "S13ReadbackRGBA8";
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

    MaterialGraphPin MakePin(std::string name, MaterialValueType type, std::vector<float> def = {}) {
        MaterialGraphPin p;
        p.Name = std::move(name);
        p.Type = type;
        if (!def.empty()) {
            p.Default = MaterialValue{ type, std::move(def) };
        }
        return p;
    }

    MaterialGraphDocument BuildIrisNormalTestGraph(std::string name, uint64_t identity) {
        MaterialGraphDocument doc = MaterialGraph::Create(std::move(name));
        doc.Identity = identity;
        doc.SchemaVersion = 2u;
        doc.ShadingModel = "Eye";
        doc.Parameters = {
            { "BaseColor", MaterialValue{ MaterialValueType::Float3, { 0.75f, 0.75f, 0.75f } } },
            { "Roughness", MaterialValue{ MaterialValueType::Float, { 0.08f } } },
            { "Specular", MaterialValue{ MaterialValueType::Float, { 0.85f } } },
            { "IrisNormal", MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 1.0f } } },
            { "IrisMask", MaterialValue{ MaterialValueType::Float, { 1.0f } } },
            { "IrisDistance", MaterialValue{ MaterialValueType::Float, { 0.0f } } }
        };
        doc.Nodes.clear();
        doc.Connections.clear();

        MaterialGraphNode root{};
        root.ID = 1ull;
        root.Type = "PBRMasterOutput";
        const auto* def = MaterialNodeRegistry::Builtins().Find("PBRMasterOutput");
        if (def && !def->Signatures.empty()) {
            const auto* selectedSig = &def->Signatures.back();
            for (const auto& candidate : def->Signatures) {
                const bool hasIrisNormal = std::any_of(candidate.Inputs.begin(), candidate.Inputs.end(),
                    [](const auto& p) { return p.Name == "IrisNormal"; });
                if (hasIrisNormal) {
                    selectedSig = &candidate;
                    break;
                }
            }
            for (const auto& pin : selectedSig->Inputs) {
                root.Inputs.push_back({ pin.Name, *pin.Type, pin.Default, {} });
            }
        }

        auto addParam = [&](uint64_t id, std::string pname, MaterialValueType t) {
            MaterialGraphNode n{};
            n.ID = id;
            n.Type = "ParameterRef";
            n.Attributes.push_back({ "parameter", std::move(pname), {} });
            n.Outputs.push_back({ "value", t, {} });
            doc.Nodes.push_back(std::move(n));
        };

        doc.Nodes.push_back(std::move(root));
        addParam(2ull, "BaseColor", MaterialValueType::Float3);
        addParam(3ull, "Roughness", MaterialValueType::Float);
        addParam(4ull, "Specular", MaterialValueType::Float);
        addParam(5ull, "IrisNormal", MaterialValueType::Float3);
        addParam(6ull, "IrisMask", MaterialValueType::Float);
        addParam(7ull, "IrisDistance", MaterialValueType::Float);

        doc.Connections = {
            { { 2ull, "value" }, { 1ull, "BaseColor" } },
            { { 3ull, "value" }, { 1ull, "Roughness" } },
            { { 4ull, "value" }, { 1ull, "Specular" } },
            { { 5ull, "value" }, { 1ull, "IrisNormal" } },
            { { 6ull, "value" }, { 1ull, "IrisMask" } },
            { { 7ull, "value" }, { 1ull, "IrisDistance" } }
        };
        return doc;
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
        if (!mesh->Init(verts, indices, "S13EyeQuad")) return nullptr;
        return mesh;
    }

    bool TestCpuEyeShading() {
        bool ok = true;

        // 1. MaterialShadingModel::Eye enum/string + Schema v2 roundtrip + SemanticKey stability
        {
            ok &= Check(StringToMaterialShadingModel("Eye") == MaterialShadingModel::Eye,
                        "StringToMaterialShadingModel('Eye') failed");
            ok &= Check(std::string(MaterialShadingModelToString(MaterialShadingModel::Eye)) == "Eye",
                        "MaterialShadingModelToString(Eye) failed");

            MaterialGraphDocument eyeDoc = MaterialGraph::Create("EyeV2");
            eyeDoc.Identity = 531301ull;
            eyeDoc.SchemaVersion = 2u;
            eyeDoc.ShadingModel = "Eye";
            std::string serialized;
            MaterialGraphDiagnostic gDiag{};
            ok &= Check(MaterialGraph::Serialize(eyeDoc, serialized, &gDiag),
                        "Serialize Eye MaterialGraph failed: " + gDiag.Message);
            ok &= Check(serialized.find("schemaVersion: 2") != std::string::npos &&
                        serialized.find("shadingModel: \"Eye\"") != std::string::npos,
                        "Eye MaterialGraph serialization missing v2 shadingModel=Eye");

            MaterialGraphDocument reparsed{};
            ok &= Check(MaterialGraph::Parse(serialized, reparsed, &gDiag),
                        "Reparse Eye MaterialGraph failed: " + gDiag.Message);
            ok &= Check(reparsed.ShadingModel == "Eye" && reparsed.SchemaVersion == 2u,
                        "Reparsed Eye MaterialGraph lost shadingModel or schemaVersion");

            MaterialHLSLSource srcA{}, srcB{};
            ok &= Check(MaterialGraphHLSL::Lower(eyeDoc, srcA, &gDiag) &&
                        MaterialGraphHLSL::Lower(reparsed, srcB, &gDiag),
                        "Lower Eye MaterialGraph failed: " + gDiag.Message);
            ok &= Check(!srcA.SemanticKey.empty() && srcA.SemanticKey == srcB.SemanticKey,
                        "Eye MaterialGraph SemanticKey mismatch across serialize/reparse");
        }

        // 2. MaterialFunctionRegistry::kEyeRefraction (legacy ListBuiltinPaths stays at 8)
        {
            const auto legacyList = MaterialFunctionRegistry::ListBuiltinPaths();
            const auto allList = MaterialFunctionRegistry::ListAllBuiltinPaths();
            ok &= Check(legacyList.size() == 8u && allList.size() == 9u,
                        "MaterialFunctionRegistry ListBuiltinPaths must stay at 8 while ListAllBuiltinPaths has 9");
            const auto* eyeFnFull = MaterialFunctionRegistry::FindBuiltin(MaterialFunctionRegistry::kEyeRefraction);
            const auto* eyeFnAlias = MaterialFunctionRegistry::FindBuiltin("builtin://MF_EyeRefraction");
            ok &= Check(eyeFnFull != nullptr && eyeFnAlias != nullptr &&
                        eyeFnFull->Identity == 360209ull &&
                        eyeFnFull->Outputs.size() == 5u,
                        "MF_EyeRefraction builtin lookup or output count mismatch");
        }

        // 3. BuiltinMasterMaterials::kEye (legacy ListBuiltinPaths stays at 6) + HLSL + VisBuffer eligibility
        {
            const auto coreList = BuiltinMasterMaterials::ListBuiltinPaths();
            const auto allList = BuiltinMasterMaterials::ListAllBuiltinPaths();
            ok &= Check(coreList.size() == 6u && allList.size() >= 8u,
                        "BuiltinMasterMaterials ListBuiltinPaths must stay at 6 while ListAllBuiltinPaths includes kSkin + kEye");
            const auto* eyeMaster = BuiltinMasterMaterials::FindBuiltin(BuiltinMasterMaterials::kEye);
            ok &= Check(eyeMaster != nullptr && eyeMaster->ShadingModel == "Eye" && eyeMaster->Identity == 360310ull,
                        "BuiltinMasterMaterials::kEye missing or invalid");
            if (eyeMaster) {
                MaterialHLSLSource eyeSrc{};
                MaterialGraphDiagnostic eyeDiag{};
                ok &= Check(MaterialGraphHLSL::Lower(*eyeMaster, eyeSrc, &eyeDiag),
                            "M_Eye failed HLSL lowering: " + eyeDiag.Message);
                ok &= Check(eyeSrc.SurfaceFunction.find("surface.ShadingModelID = 7u;") != std::string::npos &&
                            eyeSrc.SurfaceFunction.find("surface.IrisNormal = ") != std::string::npos &&
                            eyeSrc.SurfaceFunction.find("surface.IrisMask = ") != std::string::npos &&
                            eyeSrc.SurfaceFunction.find("surface.IrisDistance = ") != std::string::npos,
                            "M_Eye lowered HLSL missing ShadingModelID = 7u or Eye pins");
                MaterialGraphBindlessEligibility visElig{};
                ok &= Check(MaterialGraphHLSL::EvaluateBindlessComputeEligibility(*eyeMaster, visElig, &eyeDiag) && visElig.Eligible,
                            "M_Eye must be VisBuffer compute eligible: " + visElig.Reason + " " + eyeDiag.Message);
            }
        }

        // 4. FromExpression {DefaultLit, Eye} + MaterialInstance inheritance
        {
            MaterialGraphDocument feDoc = MaterialGraph::Create("EyeFromExpr");
            feDoc.Identity = 531302ull;
            feDoc.SchemaVersion = 2u;
            feDoc.ShadingModel = "FromExpression";
            feDoc.ShadingModels = { "DefaultLit", "Eye" };
            feDoc.Nodes.front().Inputs.push_back(MakePin("ShadingModel", MaterialValueType::Float, { 1.0f }));
            MaterialGraphNode idNode{};
            idNode.ID = 2ull;
            idNode.Type = "ShadingModelId";
            idNode.Properties.push_back({ "model", std::string("Eye"), {} });
            idNode.Outputs.push_back(MakePin("id", MaterialValueType::Float));
            feDoc.Nodes.push_back(std::move(idNode));
            feDoc.Connections.push_back({ { 2ull, "id" }, { 1ull, "ShadingModel" } });

            MaterialHLSLSource feSrc{};
            MaterialGraphDiagnostic feDiag{};
            MaterialGraphBindlessEligibility feVisElig{};
            ok &= Check(MaterialGraphHLSL::Lower(feDoc, feSrc, &feDiag),
                        "FromExpression {DefaultLit, Eye} failed HLSL lowering: " + feDiag.Message);
            ok &= Check(feSrc.SurfaceFunction.find("7u") != std::string::npos &&
                        MaterialGraphHLSL::EvaluateBindlessComputeEligibility(feDoc, feVisElig, &feDiag) &&
                        feVisElig.Eligible,
                        "FromExpression {DefaultLit, Eye} missing 7u branch or VisBuffer eligibility");

            MaterialInstanceDocument inst = MaterialInstanceCodec::Create("EyeInstance", BuiltinMasterMaterials::kEye);
            inst.Identity = 531303ull;
            inst.ScalarOverrides["IrisDepth"] = MaterialValue{ MaterialValueType::Float, { 0.24f } };
            inst.ScalarOverrides["IrisColor"] = MaterialValue{ MaterialValueType::Float3, { 0.12f, 0.55f, 0.35f } };
            const std::filesystem::path tempRoot = std::filesystem::temp_directory_path() / "kite_s13_eye_cpu";
            std::error_code ec;
            std::filesystem::remove_all(tempRoot, ec);
            std::filesystem::create_directories(tempRoot, ec);
            ScopedAssetDir scopedDir(tempRoot);
            ok &= Check(MaterialInstanceCodec::Save(tempRoot / "MI_Eye.kiteasset", inst), "Save MI_Eye failed");
            ResolvedMaterialInstance resolved{};
            ok &= Check(MaterialInstanceResolver::ResolveFromPath("MI_Eye.kiteasset", resolved, &feDiag),
                        "Resolve MI_Eye failed: " + feDiag.Message);
            ok &= Check(resolved.EffectiveMasterGraph.ShadingModel == "Eye" &&
                        !resolved.EffectiveMasterGraph.Nodes.empty(),
                        "Resolved MI_Eye parent invalid");
            std::filesystem::remove_all(tempRoot, ec);
        }

        // 5. Documented RayTracingCommon simplification contract
        {
            const std::string rtCommon = ReadRepoFile("Engine/Resources/Shaders/RayTracingCommon.hlsli");
            ok &= Check(rtCommon.find("Eye (S13)") != std::string::npos,
                        "RayTracingCommon.hlsli missing documented Eye (S13) RT hit simplification comment");
        }

        std::cout << (ok ? "[PASS] TestCpuEyeShading\n" : "[FAIL] TestCpuEyeShading\n");
        return ok;
    }

    void CleanupGpuSubsystems() {
        RHI::RHIBindlessRegistry::Get().Shutdown();
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool TestGpuEyeShading(RHI::RHIType backend,
                           const char* tag,
                           bool enableValidation,
                           uint32_t perfFrames,
                           std::vector<uint8_t>* outHeroRGBA) {
        std::cout << "[EYE_GPU] Starting " << tag << "\n";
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

        auto& svc = RenderService::Get();
        if (!Check(svc.Init(), std::string(tag) + ": RenderService::Init failed")) {
            CleanupGpuSubsystems();
            return false;
        }

        const std::filesystem::path tempRoot =
            std::filesystem::temp_directory_path() / (std::string("kite_s13_eye_gpu_") + tag);
        std::error_code ec;
        std::filesystem::remove_all(tempRoot, ec);
        std::filesystem::create_directories(tempRoot, ec);
        ScopedAssetDir scopedDir(tempRoot);

        bool ok = true;
        constexpr uint32_t kW = 256u, kH = 256u;
        RHI::RHITexture colTex, depTex;
        auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S13EyeCol");
        colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
        ok &= Check(colTex.Init(colDesc) &&
                    depTex.Init(RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S13EyeDep")),
                    std::string(tag) + ": RenderTarget init failed");

        auto quadMesh = CreateFrontQuadMesh(1.0f, 1.0f);
        auto sphereMesh = RHI::RHIMesh::CreateSphere(0.75f, 32u, 48u);
        ok &= Check(quadMesh && sphereMesh, std::string(tag) + ": Mesh init failed");

        const std::string irisNormalMatRel = "Materials/EyeIrisNormalTest.kiteasset";
        {
            const MaterialGraphDocument g = BuildIrisNormalTestGraph("EyeIrisNormalTest", 531320ull);
            std::string yaml;
            MaterialGraphDiagnostic d{};
            ok &= Check(MaterialGraph::Serialize(g, yaml, &d) && WriteTextFile(tempRoot / irisNormalMatRel, yaml),
                        std::string(tag) + ": Write IrisNormal test graph failed");
        }

        uint64_t frameNum = 10ull;

        auto makeSettings = [&](GeometryVisibilityMode route) {
            SceneRenderSettings s = TestSupport::MakeMinimalRenderSettings();
            s.EnableShadows = false;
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
                              std::vector<uint8_t>* outPx, uint32_t* outCharTiles = nullptr) -> bool {
            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = vw;
            req.Height = vh;
            req.Camera = cam;
            req.Settings = makeSettings(route);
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
        // GPU Test 1: [EYE_PARALLAX] Iris parallax tracks camera cleanly + Forward/Vis parity
        // ---------------------------------------------------------------------
        {
            auto measurePupilOffset = [&](float camX, GeometryVisibilityMode route, std::vector<uint8_t>* outPx, float& outRelX) -> bool {
                PerspectiveCamera cam;
                cam.SetPerspective(45.0f, 1.0f, 0.1f, 50.0f);
                cam.SetPosition({ camX, 0.0f, 2.5f });

                RenderWorld w;
                w.Skybox.Authored = true;
                w.Skybox.Enabled = false;
                w.Skybox.EnvironmentLighting = false;
                RenderDirectionalLight sun{};
                sun.Direction = glm::normalize(glm::vec3(0.0f, 0.65f, 0.76f));
                sun.Color = { 1.0f, 1.0f, 1.0f };
                sun.Intensity = 0.65f;
                w.DirectionalLight = sun;

                RenderMeshRecord mr{};
                mr.NativeMesh = quadMesh;
                mr.NativeView = quadMesh->CaptureView();
                RenderMeshInstance inst{};
                inst.EntityID = 531310u;
                inst.StableUUID = 531310ull;
                inst.WorldTransform = glm::mat4(1.0f);
                inst.PrevWorldTransform = inst.WorldTransform;
                RenderMaterialRecord matR{};
                matR.MaterialPath = BuiltinMasterMaterials::kEye;
                matR.UseMaterialGraph = true;
                matR.ShadingModelUE = MaterialShadingModel::Eye;
                matR.GraphOverrides.push_back({ "IrisRadius", RenderGraphOverrideType::Float, { 0.40f, 0.0f, 0.0f, 0.0f } });
                matR.GraphOverrides.push_back({ "IrisDepth", RenderGraphOverrideType::Float, { 0.35f, 0.0f, 0.0f, 0.0f } });
                matR.GraphOverrides.push_back({ "PupilRadius", RenderGraphOverrideType::Float, { 0.25f, 0.0f, 0.0f, 0.0f } });
                matR.GraphOverrides.push_back({ "LimbusDarkening", RenderGraphOverrideType::Float, { 0.0f, 0.0f, 0.0f, 0.0f } });
                matR.GraphOverrides.push_back({ "IrisColor", RenderGraphOverrideType::Float3, { 0.35f, 0.75f, 0.95f, 0.0f } });
                matR.GraphOverrides.push_back({ "CorneaRoughness", RenderGraphOverrideType::Float, { 0.35f, 0.0f, 0.0f, 0.0f } });
                matR.ContentRevision = 1ull;
                w.EmplaceMeshInstance(inst, mr, matR);

                std::vector<uint8_t> px;
                uint32_t charTiles = 0u;
                if (!renderView(w, cam, colTex, depTex, kW, kH, route, 0x531301ull, &px, &charTiles)) return false;
                if (route == GeometryVisibilityMode::VisibilityIndexed) {
                    ok &= Check(charTiles > 0u, std::string(tag) + ": M_Eye VisBuffer expected CharacterTiles > 0");
                }
                if (outPx) *outPx = px;

                const glm::vec4 clipCenter = cam.GetViewProjectionMatrix() * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
                const float ndcX = clipCenter.x / std::max(clipCenter.w, 1e-5f);
                const float quadCenterPxX = (ndcX * 0.5f + 0.5f) * static_cast<float>(kW);

                const uint32_t row = kH / 2u;
                double sumX = 0.0, sumW = 0.0;
                for (uint32_t x = 0u; x < kW; ++x) {
                    if (std::abs(static_cast<float>(x) - quadCenterPxX) > 40.0f) continue;
                    const auto rgb = SampleRGB01(px, kW, kH, x, row);
                    const float lum = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
                    if (lum < 0.08f) {
                        const double weight = 1.0 - lum / 0.08;
                        sumX += static_cast<double>(x) * weight;
                        sumW += weight;
                    }
                }
                if (sumW <= 1e-4) return false;
                const float pupilPxX = static_cast<float>(sumX / sumW);
                outRelX = pupilPxX - quadCenterPxX;
                return true;
            };

            float relNeg = 0.0f, relZero = 0.0f, relPos = 0.0f, relFwdPos = 0.0f;
            std::vector<uint8_t> visPosPx, fwdPosPx;
            const bool pOk = Check(measurePupilOffset(-0.55f, GeometryVisibilityMode::VisibilityIndexed, nullptr, relNeg) &&
                                   measurePupilOffset( 0.00f, GeometryVisibilityMode::VisibilityIndexed, nullptr, relZero) &&
                                   measurePupilOffset( 0.55f, GeometryVisibilityMode::VisibilityIndexed, &visPosPx, relPos) &&
                                   measurePupilOffset( 0.55f, GeometryVisibilityMode::CPUForward, &fwdPosPx, relFwdPos),
                                   std::string(tag) + ": Pupil parallax renders failed");
            ok &= pOk;
            const double fvPsnr = ComputePSNR(fwdPosPx, visPosPx);
            std::cout << "[EYE_PARALLAX] " << tag
                      << " relX(-0.55)=" << relNeg << " relX(0)=" << relZero << " relX(+0.55)=" << relPos
                      << " fwdVsVisPSNR=" << std::fixed << std::setprecision(2) << fvPsnr << " dB\n";
            ok &= Check((relPos > relZero + 1.0f) && (relZero > relNeg + 1.0f) && fvPsnr >= 45.0,
                        std::string(tag) + ": Pupil parallax must shift monotonically without swimming and match Forward/Vis");
        }

        // ---------------------------------------------------------------------
        // GPU Test 2: [EYE_IRIS_NORMAL] Separate iris normal changes diffuse ONLY
        // ---------------------------------------------------------------------
        {
            auto renderIrisNormCase = [&](glm::vec3 baseCol, glm::vec3 sunDir, glm::vec3 irisN, std::vector<uint8_t>& outPx) -> bool {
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
                sun.Intensity = 0.65f;
                w.DirectionalLight = sun;

                RenderMeshRecord mr{};
                mr.NativeMesh = quadMesh;
                mr.NativeView = quadMesh->CaptureView();
                RenderMeshInstance inst{};
                inst.EntityID = 531320u;
                inst.StableUUID = 531320ull;
                inst.WorldTransform = glm::mat4(1.0f);
                inst.PrevWorldTransform = inst.WorldTransform;
                RenderMaterialRecord matR{};
                matR.MaterialPath = irisNormalMatRel;
                matR.UseMaterialGraph = true;
                matR.ShadingModelUE = MaterialShadingModel::Eye;
                matR.GraphOverrides.push_back({ "BaseColor", RenderGraphOverrideType::Float3, { baseCol.r, baseCol.g, baseCol.b, 0.0f } });
                matR.GraphOverrides.push_back({ "Roughness", RenderGraphOverrideType::Float, { 0.08f, 0.0f, 0.0f, 0.0f } });
                matR.GraphOverrides.push_back({ "Specular", RenderGraphOverrideType::Float, { 0.85f, 0.0f, 0.0f, 0.0f } });
                matR.GraphOverrides.push_back({ "IrisNormal", RenderGraphOverrideType::Float3, { irisN.x, irisN.y, irisN.z, 0.0f } });
                matR.GraphOverrides.push_back({ "IrisMask", RenderGraphOverrideType::Float, { 1.0f, 0.0f, 0.0f, 0.0f } });
                matR.GraphOverrides.push_back({ "IrisDistance", RenderGraphOverrideType::Float, { 0.0f, 0.0f, 0.0f, 0.0f } });
                matR.ContentRevision = 1ull;
                w.EmplaceMeshInstance(inst, mr, matR);
                return renderView(w, cam, colTex, depTex, kW, kH, GeometryVisibilityMode::VisibilityIndexed, 0x531301ull, &outPx);
            };

            const glm::vec3 nFlat(0.0f, 0.0f, 1.0f);
            const glm::vec3 nTilted = glm::normalize(glm::vec3(-0.75f, 0.0f, 0.66f));

            std::vector<uint8_t> diffA, diffB, specA, specB;
            ok &= Check(renderIrisNormCase({ 0.75f, 0.75f, 0.75f }, { 0.60f, 0.0f, 0.80f }, nFlat, diffA) &&
                        renderIrisNormCase({ 0.75f, 0.75f, 0.75f }, { 0.60f, 0.0f, 0.80f }, nTilted, diffB) &&
                        renderIrisNormCase({ 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, nFlat, specA) &&
                        renderIrisNormCase({ 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, nTilted, specB),
                        std::string(tag) + ": IrisNormal diffuse/specular renders failed");

            const float diffuseLumA = SampleRGB01(diffA, kW, kH, kW / 2u, kH / 2u)[0];
            const float diffuseLumB = SampleRGB01(diffB, kW, kH, kW / 2u, kH / 2u)[0];
            const float diffuseDelta = std::abs(diffuseLumA - diffuseLumB);

            const float specCenter = SampleRGB01(specA, kW, kH, kW / 2u, kH / 2u)[0];
            float maxSpecDiff = 0.0f;
            if (specA.size() == specB.size()) {
                const size_t n = specA.size() / 4u;
                for (size_t i = 0u; i < n; ++i) {
                    const float d = std::abs(static_cast<float>(specA[i * 4u]) - static_cast<float>(specB[i * 4u])) / 255.0f;
                    maxSpecDiff = (std::max)(maxSpecDiff, d);
                }
            }
            std::cout << "[EYE_IRIS_NORMAL] " << tag
                      << " diffuseFlat=" << diffuseLumA << " diffuseTilted=" << diffuseLumB
                      << " diffuseDelta=" << diffuseDelta
                      << " specPeak=" << specCenter << " maxSpecDiff=" << maxSpecDiff << "\n";
            ok &= Check(diffuseDelta > 0.08f && specCenter > 0.25f && maxSpecDiff <= 0.004f,
                        std::string(tag) + ": IrisNormal must change diffuse only while leaving corneal specular unchanged");
        }

        // ---------------------------------------------------------------------
        // GPU Test 3: [EYE_CAUSTIC_LIMBUS] Cornea caustic depth + limbus darkening
        // ---------------------------------------------------------------------
        {
            auto renderMEye = [&](float irisDepth, float limbusDark, std::vector<uint8_t>& outPx) -> bool {
                PerspectiveCamera cam;
                cam.SetPerspective(45.0f, 1.0f, 0.1f, 50.0f);
                cam.SetPosition({ 0.0f, 0.0f, 2.3f });

                RenderWorld w;
                w.Skybox.Authored = true;
                w.Skybox.Enabled = false;
                w.Skybox.EnvironmentLighting = false;
                RenderDirectionalLight sun{};
                sun.Direction = glm::normalize(glm::vec3(0.0f, 0.35f, 0.94f));
                sun.Color = { 1.0f, 1.0f, 1.0f };
                sun.Intensity = 0.60f;
                w.DirectionalLight = sun;

                RenderMeshRecord mr{};
                mr.NativeMesh = quadMesh;
                mr.NativeView = quadMesh->CaptureView();
                RenderMeshInstance inst{};
                inst.EntityID = 531330u;
                inst.StableUUID = 531330ull;
                inst.WorldTransform = glm::mat4(1.0f);
                inst.PrevWorldTransform = inst.WorldTransform;
                RenderMaterialRecord matR{};
                matR.MaterialPath = BuiltinMasterMaterials::kEye;
                matR.UseMaterialGraph = true;
                matR.ShadingModelUE = MaterialShadingModel::Eye;
                matR.GraphOverrides.push_back({ "IrisRadius", RenderGraphOverrideType::Float, { 0.40f, 0.0f, 0.0f, 0.0f } });
                matR.GraphOverrides.push_back({ "IrisDepth", RenderGraphOverrideType::Float, { irisDepth, 0.0f, 0.0f, 0.0f } });
                matR.GraphOverrides.push_back({ "LimbusDarkening", RenderGraphOverrideType::Float, { limbusDark, 0.0f, 0.0f, 0.0f } });
                matR.GraphOverrides.push_back({ "PupilRadius", RenderGraphOverrideType::Float, { 0.20f, 0.0f, 0.0f, 0.0f } });
                matR.GraphOverrides.push_back({ "IrisColor", RenderGraphOverrideType::Float3, { 0.30f, 0.65f, 0.85f, 0.0f } });
                matR.ContentRevision = 1ull;
                w.EmplaceMeshInstance(inst, mr, matR);
                return renderView(w, cam, colTex, depTex, kW, kH, GeometryVisibilityMode::VisibilityIndexed, 0x531301ull, &outPx);
            };

            std::vector<uint8_t> noCausticPx, causticPx, limbusDarkPx;
            ok &= Check(renderMEye(0.0f, 0.0f, noCausticPx) &&
                        renderMEye(0.45f, 0.0f, causticPx) &&
                        renderMEye(0.45f, 0.85f, limbusDarkPx),
                        std::string(tag) + ": Caustic/Limbus renders failed");

            // Sample mid-iris and outer limbus rim (normalized radius ~0.24 and ~0.86 inside IrisRadius=0.40)
            const uint32_t midIrisX = kW / 2u + 26u;
            const uint32_t rimIrisX = kW / 2u + 92u;
            const uint32_t midY = kH / 2u;
            const float midNoCaustic = SampleRGB01(noCausticPx, kW, kH, midIrisX, midY)[2];
            const float midWithCaustic = SampleRGB01(causticPx, kW, kH, midIrisX, midY)[2];
            const float rimNoDark = SampleRGB01(causticPx, kW, kH, rimIrisX, midY)[2];
            const float rimWithDark = SampleRGB01(limbusDarkPx, kW, kH, rimIrisX, midY)[2];
            std::cout << "[EYE_CAUSTIC_LIMBUS] " << tag
                      << " midB(d=0)=" << midNoCaustic << " midB(d=0.45)=" << midWithCaustic
                      << " rimB(limb=0)=" << rimNoDark << " rimB(limb=0.85)=" << rimWithDark << "\n";
            ok &= Check(midWithCaustic > midNoCaustic + 0.015f && rimNoDark > rimWithDark + 0.08f,
                        std::string(tag) + ": Eye caustic depth boost or limbus darkening insufficient");
        }

        // ---------------------------------------------------------------------
        // GPU Test 4: [EYE_HERO_PARITY] Hero sphere render on D3D12 & Vulkan
        // ---------------------------------------------------------------------
        {
            PerspectiveCamera cam;
            cam.SetPerspective(45.0f, 1.0f, 0.1f, 50.0f);
            cam.SetPosition({ 0.25f, 0.10f, 2.2f });

            RenderWorld w;
            w.Skybox.Authored = true;
            w.Skybox.Enabled = false;
            w.Skybox.EnvironmentLighting = false;
            RenderDirectionalLight sun{};
            sun.Direction = glm::normalize(glm::vec3(0.35f, 0.45f, 0.82f));
            sun.Color = { 1.0f, 0.98f, 0.94f };
            sun.Intensity = 0.85f;
            w.DirectionalLight = sun;

            RenderMeshRecord mr{};
            mr.NativeMesh = sphereMesh;
            mr.NativeView = sphereMesh->CaptureView();
            RenderMeshInstance inst{};
            inst.EntityID = 531340u;
            inst.StableUUID = 531340ull;
            inst.WorldTransform = glm::mat4(1.0f);
            inst.PrevWorldTransform = inst.WorldTransform;
            RenderMaterialRecord matR{};
            matR.MaterialPath = BuiltinMasterMaterials::kEye;
            matR.UseMaterialGraph = true;
            matR.ShadingModelUE = MaterialShadingModel::Eye;
            matR.ContentRevision = 1ull;
            w.EmplaceMeshInstance(inst, mr, matR);

            std::vector<uint8_t> heroPx;
            uint32_t heroCharTiles = 0u;
            ok &= Check(renderView(w, cam, colTex, depTex, kW, kH, GeometryVisibilityMode::VisibilityIndexed, 0x531301ull, &heroPx, &heroCharTiles),
                        std::string(tag) + ": Hero eye sphere render failed");
            ok &= Check(heroCharTiles > 0u, std::string(tag) + ": Hero eye sphere expected CharacterTiles > 0");
            if (outHeroRGBA) *outHeroRGBA = std::move(heroPx);
        }

        if (svc.GetSceneRendererForTest()) {
            svc.GetSceneRendererForTest()->RetireView(0x531301ull);
        }
        colTex.Shutdown();
        depTex.Shutdown();
        ok &= Check(device.WaitIdle(15000u), std::string(tag) + ": WaitIdle before 1080p perf test failed");

        // ---------------------------------------------------------------------
        // GPU Test 5: [EYE_PERF_1080P] Eye overhead vs DefaultLit at 1080p hero framing
        // ---------------------------------------------------------------------
        {
            constexpr uint32_t k1080W = 1920u, k1080H = 1080u;
            RHI::RHITexture col1080, dep1080;
            auto cd1080 = RHI::RHITextureDesc::RenderTarget2D(k1080W, k1080H, RHI::RHITextureFormat::RGBA8_UNORM, "S13PerfCol1080");
            cd1080.Usage = cd1080.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
            ok &= Check(col1080.Init(cd1080) &&
                        dep1080.Init(RHI::RHITextureDesc::DepthStencil2D(k1080W, k1080H, RHI::RHITextureFormat::D32_FLOAT, "S13PerfDep1080")),
                        std::string(tag) + ": 1080p target init failed");

            PerspectiveCamera cam;
            cam.SetPerspective(45.0f, static_cast<float>(k1080W) / static_cast<float>(k1080H), 0.1f, 50.0f);
            cam.SetPosition({ 0.0f, 0.0f, 6.2f }); // Hero eye framing (~315px diameter eye close-up at 1080p)

            auto measureVisLightMs = [&](const std::string& matPath, MaterialShadingModel sm, uint32_t entityId,
                                         double& outMs, uint32_t& outCharTiles) -> bool {
                RenderWorld w;
                w.Skybox.Authored = true;
                w.Skybox.Enabled = false;
                w.Skybox.EnvironmentLighting = false;
                RenderDirectionalLight sun{};
                sun.Direction = glm::normalize(glm::vec3(0.25f, 0.45f, 0.85f));
                sun.Color = { 1.0f, 0.98f, 0.94f };
                sun.Intensity = 1.0f;
                w.DirectionalLight = sun;

                RenderMeshRecord mr{};
                mr.NativeMesh = sphereMesh;
                mr.NativeView = sphereMesh->CaptureView();
                RenderMeshInstance inst{};
                inst.EntityID = entityId;
                inst.StableUUID = entityId;
                inst.WorldTransform = glm::mat4(1.0f);
                inst.PrevWorldTransform = inst.WorldTransform;
                RenderMaterialRecord matR{};
                matR.MaterialPath = matPath;
                matR.UseMaterialGraph = true;
                matR.ShadingModelUE = sm;
                matR.ContentRevision = 1ull;
                w.EmplaceMeshInstance(inst, mr, matR);

                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = k1080W;
                req.Height = k1080H;
                req.Camera = cam;
                req.Settings = makeSettings(GeometryVisibilityMode::VisibilityIndexed);
                req.ColorTarget = &col1080;
                req.DepthTarget = &dep1080;
                req.ViewInstanceKey = 0x531302ull;
                const uint32_t warmupFrames = enableValidation ? 4u : 6u;
                const uint32_t measureFrames = (perfFrames > 0u) ? perfFrames : (enableValidation ? 2u : 8u);
                std::vector<double> samples;
                samples.reserve(measureFrames);
                outCharTiles = 0u;
                for (uint32_t fi = 0u; fi < warmupFrames + measureFrames; ++fi) {
                    req.CameraCut = (fi == 0u);
                    req.ProfilerFrameIndex = frameNum++;
                    if (!svc.RenderView(w, req).Success) return false;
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
                    if (!device.WaitIdle(15000u)) return false;
                }
                if (!device.WaitIdle(15000u)) return false;
                if (svc.GetSceneRendererForTest()) {
                    svc.GetSceneRendererForTest()->RetireView(0x531302ull);
                }
                if (samples.empty()) return false;
                std::sort(samples.begin(), samples.end());
                outMs = samples[samples.size() / 2u];
                return true;
            };

            double pbrMs = 0.0, eyeMs = 0.0;
            uint32_t pbrChar = 0u, eyeChar = 0u;
            ok &= Check(measureVisLightMs(BuiltinMasterMaterials::kStandardPBR, MaterialShadingModel::DefaultLit, 531350u, pbrMs, pbrChar) &&
                        measureVisLightMs(BuiltinMasterMaterials::kEye, MaterialShadingModel::Eye, 531351u, eyeMs, eyeChar),
                        std::string(tag) + ": 1080p Eye vs DefaultLit perf measurement failed");
            const double deltaMs = eyeMs - pbrMs;
            std::cout << "[EYE_PERF_1080P] " << tag
                      << " validation=" << (enableValidation ? 1 : 0)
                      << " CharacterTiles=" << eyeChar
                      << " DefaultLit_Ms=" << std::fixed << std::setprecision(4) << pbrMs
                      << " Eye_Ms=" << eyeMs
                      << " Delta_Ms=" << deltaMs << "\n";
            ok &= Check(pbrChar == 0u && eyeChar > 0u,
                        std::string(tag) + ": Expected DefaultLit CharacterTiles=0 and Eye CharacterTiles>0");
#if defined(NDEBUG)
            if (!enableValidation) {
                ok &= Check(deltaMs <= 0.100,
                            std::string(tag) + ": Release 1080p Eye extra shading cost exceeded 0.100 ms budget (" +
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
        std::cout << (ok ? "[PASS] TestGpuEyeShading(" : "[FAIL] TestGpuEyeShading(") << tag << ")\n";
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

    RegisterCoreEngineSubsystems();
    auto& subsystems = EngineSubsystemRegistry::Get();
    std::string subErr;
    if (!Check(subsystems.InitAll(&subErr), "EngineSubsystemRegistry::InitAll failed: " + subErr)) {
        return 1;
    }

    bool ok = true;
    if (runCpu) {
        ok &= Check(TestCpuEyeShading(), "TestCpuEyeShading");
    }
    if (runGpu) {
        std::vector<uint8_t> d3dHero, vkHero;
        if (runD3D12) {
            ok &= Check(TestGpuEyeShading(RHI::RHIType::Direct3D12, "D3D12", enableValidation, perfFrames, &d3dHero),
                        "TestGpuEyeShading(D3D12)");
        }
        if (runVulkan) {
            ok &= Check(TestGpuEyeShading(RHI::RHIType::Vulkan, "Vulkan", enableValidation, perfFrames, &vkHero),
                        "TestGpuEyeShading(Vulkan)");
        }
        if (runD3D12 && runVulkan && !d3dHero.empty() && d3dHero.size() == vkHero.size()) {
            const double crossPsnr = ComputePSNR(d3dHero, vkHero);
            std::cout << "[EYE_HERO_CROSS_BACKEND] PSNR=" << std::fixed << std::setprecision(2) << crossPsnr << " dB\n";
            ok &= Check(crossPsnr >= 45.0, "Eye hero capture cross-backend PSNR < 45 dB");
        }
    }
    subsystems.ShutdownAll();
    return ok ? 0 : 1;
}
