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
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <glm/gtc/matrix_transform.hpp>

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
        rbDesc.DebugName = "S15ReadbackRGBA8";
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

    std::array<float, 3> SampleBoxRGB01(const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h, uint32_t cx, uint32_t cy, int radius) {
        std::array<double, 3> acc{ 0.0, 0.0, 0.0 };
        uint32_t count = 0u;
        for (int dy = -radius; dy <= radius; ++dy) {
            for (int dx = -radius; dx <= radius; ++dx) {
                const int px = std::clamp(static_cast<int>(cx) + dx, 0, static_cast<int>(w) - 1);
                const int py = std::clamp(static_cast<int>(cy) + dy, 0, static_cast<int>(h) - 1);
                const auto s = SampleRGB01(rgba, w, h, static_cast<uint32_t>(px), static_cast<uint32_t>(py));
                acc[0] += s[0];
                acc[1] += s[1];
                acc[2] += s[2];
                ++count;
            }
        }
        const float inv = 1.0f / static_cast<float>((std::max)(count, 1u));
        return {
            static_cast<float>(acc[0]) * inv,
            static_cast<float>(acc[1]) * inv,
            static_cast<float>(acc[2]) * inv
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
        if (!mesh->Init(verts, indices, "S15FrontQuad")) return nullptr;
        return mesh;
    }

    std::shared_ptr<RHI::RHIMesh> CreateSlopedRampMesh(float halfW, float halfH, float zBottom, float zTop) {
        std::vector<RHI::RHIVertex3D> verts(4u);
        const glm::vec3 n = glm::normalize(glm::vec3(0.0f, -(zTop - zBottom), 2.0f * halfH));
        const glm::vec4 t(1.0f, 0.0f, 0.0f, 1.0f);
        const glm::vec4 c(1.0f, 1.0f, 1.0f, 1.0f);
        verts[0] = { {-halfW, -halfH, zBottom}, n, t, {0.0f, 1.0f}, c };
        verts[1] = { { halfW, -halfH, zBottom}, n, t, {1.0f, 1.0f}, c };
        verts[2] = { { halfW,  halfH, zTop},    n, t, {1.0f, 0.0f}, c };
        verts[3] = { {-halfW,  halfH, zTop},    n, t, {0.0f, 0.0f}, c };
        std::vector<uint32_t> indices = { 0u, 1u, 2u, 0u, 2u, 3u };
        auto mesh = std::make_shared<RHI::RHIMesh>();
        if (!mesh->Init(verts, indices, "S15SlopedRamp")) return nullptr;
        return mesh;
    }

    std::shared_ptr<RHI::RHIMesh> CreateXZQuadMesh(float halfW, float halfD) {
        std::vector<RHI::RHIVertex3D> verts(4u);
        const glm::vec3 n(0.0f, 1.0f, 0.0f);
        const glm::vec4 t(1.0f, 0.0f, 0.0f, 1.0f);
        const glm::vec4 c(1.0f, 1.0f, 1.0f, 1.0f);
        verts[0] = { {-halfW, 0.0f,  halfD}, n, t, {0.0f, 1.0f}, c };
        verts[1] = { { halfW, 0.0f,  halfD}, n, t, {1.0f, 1.0f}, c };
        verts[2] = { { halfW, 0.0f, -halfD}, n, t, {1.0f, 0.0f}, c };
        verts[3] = { {-halfW, 0.0f, -halfD}, n, t, {0.0f, 0.0f}, c };
        std::vector<uint32_t> indices = { 0u, 1u, 2u, 0u, 2u, 3u };
        auto mesh = std::make_shared<RHI::RHIMesh>();
        if (!mesh->Init(verts, indices, "S15XZQuad")) return nullptr;
        return mesh;
    }

    bool TestCpuSingleLayerWater() {
        bool ok = true;

        // 1. Enum/string parity & Schema v2 roundtrip
        {
            ok &= Check(static_cast<uint32_t>(MaterialShadingModel::SingleLayerWater) == 10u,
                        "MaterialShadingModel::SingleLayerWater must equal 10");
            ok &= Check(std::string(MaterialShadingModelToString(MaterialShadingModel::SingleLayerWater)) == "SingleLayerWater",
                        "MaterialShadingModelToString(SingleLayerWater) mismatch");
            ok &= Check(StringToMaterialShadingModel("SingleLayerWater") == MaterialShadingModel::SingleLayerWater,
                        "StringToMaterialShadingModel('SingleLayerWater') failed");

            MaterialGraphDocument doc = MaterialGraph::Create("SLWV2");
            doc.Identity = 531501ull;
            doc.SchemaVersion = 2u;
            doc.ShadingModel = "SingleLayerWater";
            doc.SurfaceType = "Opaque";
            doc.DepthWrite = true;

            std::string serialized;
            MaterialGraphDiagnostic diag{};
            ok &= Check(MaterialGraph::Serialize(doc, serialized, &diag), "Serialize SingleLayerWater doc failed: " + diag.Message);
            MaterialGraphDocument parsed{};
            ok &= Check(MaterialGraph::Parse(serialized, parsed, &diag), "Parse SingleLayerWater doc failed: " + diag.Message);
            ok &= Check(parsed.ShadingModel == "SingleLayerWater" && parsed.SchemaVersion == 2u && parsed.DepthWrite,
                        "Roundtrip SingleLayerWater metadata mismatch");
        }

        // 2. M_SingleLayerWater catalog registration, lowering, VisBuffer opt-out & SemanticKey
        {
            ok &= Check(BuiltinMasterMaterials::ListBuiltinPaths().size() == 6u,
                        "ListBuiltinPaths() catalog size must remain 6");
            const auto allPaths = BuiltinMasterMaterials::ListAllBuiltinPaths();
            ok &= Check(std::find(allPaths.begin(), allPaths.end(), BuiltinMasterMaterials::kSingleLayerWater) != allPaths.end(),
                        "ListAllBuiltinPaths() missing M_SingleLayerWater");

            const auto* slwDoc = BuiltinMasterMaterials::FindBuiltin(BuiltinMasterMaterials::kSingleLayerWater);
            ok &= Check(slwDoc != nullptr, "FindBuiltin(kSingleLayerWater) returned null");
            if (slwDoc) {
                ok &= Check(slwDoc->Identity == 360312ull, "M_SingleLayerWater Identity must equal 360312");
                ok &= Check(slwDoc->SchemaVersion == 2u && slwDoc->ShadingModel == "SingleLayerWater" &&
                            slwDoc->SurfaceType == "Opaque" && slwDoc->DepthWrite,
                            "M_SingleLayerWater header properties mismatch");

                MaterialHLSLSource hlsl{};
                MaterialGraphDiagnostic hlslDiag{};
                ok &= Check(MaterialGraphHLSL::Lower(*slwDoc, hlsl, &hlslDiag),
                            "M_SingleLayerWater HLSL lowering failed: " + hlslDiag.Message);
                ok &= Check(hlsl.Warnings.empty(), "M_SingleLayerWater must emit zero opaque-refraction warnings");
                ok &= Check(hlsl.UsesRefraction && hlsl.UsesSceneDepth && hlsl.UsesAbsorptionOrDispersion,
                            "M_SingleLayerWater must mark UsesRefraction/UsesSceneDepth/UsesAbsorptionOrDispersion");
                ok &= Check(hlsl.SurfaceFunction.find("surface.ShadingModelID = 9u;") != std::string::npos &&
                            hlsl.SurfaceFunction.find("surface.WaterScattering =") != std::string::npos &&
                            hlsl.SurfaceFunction.find("surface.WaterPhaseG =") != std::string::npos &&
                            hlsl.SurfaceFunction.find("#define KITE_GRAPH_ALLOW_REFRACTION 1") != std::string::npos &&
                            hlsl.Declarations.find("#define KITE_GRAPH_USES_SCENE_DEPTH 1") != std::string::npos,
                            "M_SingleLayerWater generated HLSL missing expected SingleLayerWater emissions");

                MaterialGraphBindlessEligibility visElig{};
                const bool visOk = MaterialGraphHLSL::EvaluateBindlessComputeEligibility(*slwDoc, visElig, &hlslDiag);
                ok &= Check(!visOk && !visElig.Eligible &&
                            visElig.Reason.find("MG_BINDLESS_SINGLE_LAYER_WATER") != std::string::npos,
                            "SingleLayerWater must opt out of compute VisBuffer with MG_BINDLESS_SINGLE_LAYER_WATER");

                // SemanticKey sensitivity
                auto modified = *slwDoc;
                modified.ShadingModel = "DefaultLit";
                MaterialHLSLSource litHlsl{};
                if (MaterialGraphHLSL::Lower(modified, litHlsl, &hlslDiag)) {
                    ok &= Check(litHlsl.SemanticKey != hlsl.SemanticKey,
                                "SemanticKey did not change when switching ShadingModel from SingleLayerWater");
                }
            }
        }

        // 3. Shared WaterOpticalCommon.hlsli & zero Plugins/Water dependency
        {
            const std::string optical = ReadRepoFile("Engine/Resources/Shaders/WaterOpticalCommon.hlsli");
            const std::string waterCommon = ReadRepoFile("Engine/Resources/Shaders/WaterCommon.hlsli");
            const std::string shadingModels = ReadRepoFile("Engine/Resources/Shaders/ShadingModels.hlsli");
            const std::string surfaceLighting = ReadRepoFile("Engine/Resources/Shaders/SurfaceLightingCommon.hlsli");
            const std::string materialSurface = ReadRepoFile("Engine/Resources/Shaders/MaterialSurface.hlsl");
            const std::string builtinMats = ReadRepoFile("Engine/Asset/src/BuiltinMasterMaterials.cpp");

            ok &= Check(!optical.empty() &&
                        optical.find("KiteWaterBeerLambertTransmittance") != std::string::npos &&
                        optical.find("KiteWaterHenyeyGreensteinPhase") != std::string::npos &&
                        optical.find("KiteEvaluateSingleLayerWaterVolume") != std::string::npos &&
                        optical.find("KiteWaterEvaluateVolumeLighting") != std::string::npos,
                        "WaterOpticalCommon.hlsli missing expected shared optical functions");
            ok &= Check(optical.find("register(") == std::string::npos &&
                        optical.find("cbuffer ") == std::string::npos &&
                        optical.find("Texture2D") == std::string::npos,
                        "WaterOpticalCommon.hlsli must be pure zero-binding math");
            ok &= Check(waterCommon.find("#include \"WaterOpticalCommon.hlsli\"") != std::string::npos &&
                        shadingModels.find("#include \"WaterOpticalCommon.hlsli\"") != std::string::npos,
                        "Both WaterCommon.hlsli and ShadingModels.hlsli must include WaterOpticalCommon.hlsli");

            auto hasWaterPluginRef = [](const std::string& src) {
                return src.find("Plugins/Water") != std::string::npos ||
                       src.find("KiteWater::") != std::string::npos ||
                       src.find("WaterWaveSolver") != std::string::npos;
            };
            ok &= Check(!hasWaterPluginRef(optical) &&
                        !hasWaterPluginRef(shadingModels) &&
                        !hasWaterPluginRef(surfaceLighting) &&
                        !hasWaterPluginRef(materialSurface) &&
                        !hasWaterPluginRef(builtinMats),
                        "SingleLayerWater implementation must have zero dependency on Plugins/Water");
        }

        std::cout << (ok ? "[PASS] TestCpuSingleLayerWater\n" : "[FAIL] TestCpuSingleLayerWater\n");
        return ok;
    }

    void CleanupGpuSubsystems() {
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool TestGpuSingleLayerWater(RHI::RHIType backend,
                                   const char* tag,
                                   bool enableValidation,
                                   uint32_t perfFrames,
                                   std::vector<uint8_t>* outHeroRGBA) {
        std::cout << "[SLW_GPU] Starting " << tag << "\n";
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

        // 0. Compile WaterSurface.hlsl on active backend format to prove shared WaterOpticalCommon extraction
        {
            const RHI::RHIShaderFormat fmt =
                (backend == RHI::RHIType::Vulkan) ? RHI::RHIShaderFormat::SPIRV : RHI::RHIShaderFormat::DXIL;
            const std::string waterHLSL = ReadRepoFile("Engine/Resources/Shaders/WaterSurface.hlsl");
            RHI::RHIShaderCompileDesc vsd{};
            vsd.Source = waterHLSL;
            vsd.SourcePath = (shaderDir / "WaterSurface.hlsl").string();
            vsd.IncludeDirs = { shaderDir.string() };
            vsd.EntryPoint = "VSWaterMain";
            vsd.Stage = RHI::RHIShaderStage::Vertex;
            vsd.Format = fmt;
            vsd.ShaderModel = "6_6";
            vsd.HLSLVersion = "2021";
            auto vsRes = RHI::RHIShaderCompiler::Get().Compile(vsd);
            ok &= Check(vsRes.Success, std::string(tag) + ": WaterSurface.hlsl VS compile failed: " + vsRes.ErrorMessage);

            RHI::RHIShaderCompileDesc psd = vsd;
            psd.EntryPoint = "PSWaterMain";
            psd.Stage = RHI::RHIShaderStage::Fragment;
            auto psRes = RHI::RHIShaderCompiler::Get().Compile(psd);
            ok &= Check(psRes.Success, std::string(tag) + ": WaterSurface.hlsl PS compile failed: " + psRes.ErrorMessage);
        }

        auto& svc = RenderService::Get();
        if (!Check(svc.Init(), std::string(tag) + ": RenderService::Init failed")) {
            CleanupGpuSubsystems();
            return false;
        }

        const std::filesystem::path tempRoot =
            std::filesystem::temp_directory_path() / (std::string("kite_s15_slw_gpu_") + tag);
        std::error_code ec;
        std::filesystem::remove_all(tempRoot, ec);
        std::filesystem::create_directories(tempRoot, ec);
        ScopedAssetDir scopedDir(tempRoot);

        constexpr uint32_t kW = 256u, kH = 256u;
        RHI::RHITexture colTex, depTex;
        auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S15SLWCol");
        colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
        ok &= Check(colTex.Init(colDesc) &&
                    depTex.Init(RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S15SLWDep")),
                    std::string(tag) + ": RenderTarget init failed");

        auto frontQuad = CreateFrontQuadMesh(4.0f, 4.0f);
        auto fullScreenQuad = CreateFrontQuadMesh(12.0f, 12.0f);
        auto xzFloor = CreateXZQuadMesh(8.0f, 8.0f);
        auto xzWater = CreateXZQuadMesh(8.0f, 8.0f);
        auto unitBox = RHI::RHIMesh::CreateCube(1.0f);
        constexpr float kRampHalfW = 4.5f;
        constexpr float kRampHalfH = 3.2f;
        constexpr float kRampZBottom = -0.45f;
        constexpr float kRampZTop = -2.95f;
        auto slopedRamp = CreateSlopedRampMesh(kRampHalfW, kRampHalfH, kRampZBottom, kRampZTop);
        ok &= Check(frontQuad && fullScreenQuad && xzFloor && xzWater && unitBox && slopedRamp,
                    std::string(tag) + ": Mesh init failed");

        uint64_t frameNum = 10ull;
        auto makeSettings = [&](GeometryVisibilityMode route, bool enableSkybox = false) {
            SceneRenderSettings s = TestSupport::MakeMinimalRenderSettings();
            s.EnableShadows = false;
            s.EnableVirtualShadowMaps = false;
            s.EnableTAA = false;
            s.EnableSkybox = enableSkybox;
            s.EnableVolumetricFog = false;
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
                              std::vector<uint8_t>* outPx, uint32_t* outCharTiles = nullptr,
                              bool enableSkybox = false) -> bool {
            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = vw;
            req.Height = vh;
            req.Camera = cam;
            req.Settings = makeSettings(route, enableSkybox);
            req.ColorTarget = &cTex;
            req.DepthTarget = &dTex;
            req.ViewInstanceKey = viewKey;
            for (uint32_t wi = 0u; wi < 3u; ++wi) {
                req.CameraCut = (wi == 0u);
                req.ProfilerFrameIndex = frameNum++;
                if (!svc.RenderView(w, req).Success) return false;
                if (!device.WaitIdle(15000u)) return false;
            }
            if (outCharTiles) {
                *outCharTiles = svc.GetLastFrameDiagnostics().DeferredTileBinningTelemetry.CharacterTiles;
            }
            return outPx ? ReadbackRGBA8Image(device, cTex, *outPx) : true;
        };

        // ---------------------------------------------------------------------
        // GPU Test 1: [SLW_BEER_LAMBERT] Sloped floor ramp vs analytic exp(-sigma * depth) within 2%
        // ---------------------------------------------------------------------
        {
            PerspectiveCamera cam;
            cam.SetPerspective(45.0f, 1.0f, 0.1f, 50.0f);
            cam.SetPosition({ 0.0f, 0.0f, 8.0f });

            RenderWorld w;
            w.Skybox.Authored = true;
            w.Skybox.Enabled = false;
            w.Skybox.EnvironmentLighting = false;
            w.DirectionalLight.reset();

            // Opaque sloped floor ramp: constant linear emissive (0.95, 0.95, 0.95)
            RenderMeshRecord floorMr{};
            floorMr.NativeMesh = slopedRamp;
            floorMr.NativeView = slopedRamp->CaptureView();
            RenderMeshInstance floorInst{};
            floorInst.EntityID = 1501u;
            floorInst.StableUUID = 1501ull;
            floorInst.WorldTransform = glm::mat4(1.0f);
            floorInst.PrevWorldTransform = floorInst.WorldTransform;
            RenderMaterialRecord floorMat{};
            floorMat.MaterialPath = BuiltinMasterMaterials::kStandardPBR;
            floorMat.UseMaterialGraph = true;
            floorMat.ShadingModelUE = MaterialShadingModel::DefaultLit;
            floorMat.GraphOverrides = {
                { "BaseColor", RenderGraphOverrideType::Float3, { 0.0f, 0.0f, 0.0f, 0.0f } },
                { "EmissiveColor", RenderGraphOverrideType::Float3, { 0.95f, 0.95f, 0.95f, 0.0f } },
                { "EmissiveIntensity", RenderGraphOverrideType::Float, { 1.0f, 0.0f, 0.0f, 0.0f } }
            };
            floorMat.ContentRevision = 1ull;
            w.EmplaceMeshInstance(floorInst, floorMr, floorMat);

            // Water plane at z = 0 with IOR = 1.0001 (Fresnel -> 0), Scattering = 0, RefractionStrength = 0
            constexpr float kSigR = 0.60f, kSigG = 0.25f, kSigB = 0.08f;
            RenderMeshRecord waterMr{};
            waterMr.NativeMesh = frontQuad;
            waterMr.NativeView = frontQuad->CaptureView();
            RenderMeshInstance waterInst{};
            waterInst.EntityID = 1502u;
            waterInst.StableUUID = 1502ull;
            waterInst.WorldTransform = glm::mat4(1.0f);
            waterInst.PrevWorldTransform = waterInst.WorldTransform;
            RenderMaterialRecord waterMat{};
            waterMat.MaterialPath = BuiltinMasterMaterials::kSingleLayerWater;
            waterMat.UseMaterialGraph = true;
            waterMat.ShadingModelUE = MaterialShadingModel::SingleLayerWater;
            waterMat.GraphOverrides = {
                { "BaseColor", RenderGraphOverrideType::Float3, { 0.0f, 0.0f, 0.0f, 0.0f } },
                { "IOR", RenderGraphOverrideType::Float, { 1.0001f, 0.0f, 0.0f, 0.0f } },
                { "RefractionStrength", RenderGraphOverrideType::Float, { 0.0f, 0.0f, 0.0f, 0.0f } },
                { "AbsorptionCoefficients", RenderGraphOverrideType::Float3, { kSigR, kSigG, kSigB, 0.0f } },
                { "ScatteringCoefficients", RenderGraphOverrideType::Float3, { 0.0f, 0.0f, 0.0f, 0.0f } },
                { "PhaseG", RenderGraphOverrideType::Float, { 0.0f, 0.0f, 0.0f, 0.0f } }
            };
            waterMat.ContentRevision = 1ull;
            w.EmplaceMeshInstance(waterInst, waterMr, waterMat);

            std::vector<uint8_t> img;
            uint32_t charTiles = 999u;
            ok &= Check(renderView(w, cam, colTex, depTex, kW, kH, GeometryVisibilityMode::VisibilityIndexed, 0x531501ull, &img, &charTiles),
                        std::string(tag) + ": Beer-Lambert ramp render failed");
            ok &= Check(charTiles == 0u, std::string(tag) + ": SingleLayerWater must NEVER populate GBuffer/CharacterTiles");

            const float tanHalfFov = std::tan(glm::radians(45.0f * 0.5f));
            const float slope = (kRampZTop - kRampZBottom) / (2.0f * kRampHalfH);
            const float zAtZeroY = 0.5f * (kRampZBottom + kRampZTop);
            auto exactDepthForRow = [&](uint32_t py) -> float {
                const float v = (static_cast<float>(py) + 0.5f) / static_cast<float>(kH);
                const float ndcY = 1.0f - 2.0f * v;
                const glm::vec3 rayDir = glm::normalize(glm::vec3(0.0f, ndcY * tanHalfFov, -1.0f));
                const float tWater = (0.0f - 8.0f) / rayDir.z;
                const float tFloor = (zAtZeroY - 8.0f) / (rayDir.z - slope * rayDir.y);
                return (std::max)(0.0f, tFloor - tWater);
            };

            const std::array<uint32_t, 4> rows = { 172u, 144u, 112u, 80u }; // shallow -> deep
            const float dRef = exactDepthForRow(rows[0]);
            const auto cRef = SampleBoxRGB01(img, kW, kH, kW / 2u, rows[0], 1);
            double maxRelErr = 0.0;
            for (size_t ri = 1u; ri < rows.size(); ++ri) {
                const float dCur = exactDepthForRow(rows[ri]);
                const float deltaD = dCur - dRef;
                const auto cCur = SampleBoxRGB01(img, kW, kH, kW / 2u, rows[ri], 1);
                const std::array<double, 3> expAnalytic = {
                    std::exp(-static_cast<double>(kSigR) * deltaD),
                    std::exp(-static_cast<double>(kSigG) * deltaD),
                    std::exp(-static_cast<double>(kSigB) * deltaD)
                };
                for (size_t ch = 0u; ch < 3u; ++ch) {
                    const double measRatio = static_cast<double>(cCur[ch]) / (std::max)(static_cast<double>(cRef[ch]), 1e-4);
                    const double relErr = std::abs(measRatio - expAnalytic[ch]) / expAnalytic[ch];
                    maxRelErr = (std::max)(maxRelErr, relErr);
                }
            }
            const auto cDeep = SampleBoxRGB01(img, kW, kH, kW / 2u, rows[3], 1);
            std::cout << "[SLW_BEER_LAMBERT] " << tag
                      << " dShallow=" << std::fixed << std::setprecision(3) << dRef
                      << "m dDeep=" << exactDepthForRow(rows[3])
                      << "m deepRGB=(" << cDeep[0] << "," << cDeep[1] << "," << cDeep[2] << ")"
                      << " maxRelErrPct=" << (maxRelErr * 100.0) << "%\n";
            ok &= Check(cDeep[0] + 0.05f < cDeep[1] && cDeep[1] + 0.05f < cDeep[2],
                        std::string(tag) + ": Expected strong red->green->blue spectral absorption ordering");
            ok &= Check(maxRelErr <= 0.02,
                        std::string(tag) + ": Beer-Lambert ramp deviated from analytic exp(-sigma*d) by > 2% (" +
                        std::to_string(maxRelErr * 100.0) + "%)");
        }

        // ---------------------------------------------------------------------
        // GPU Test 2: [SLW_GRAZING_REFRACTION] Grazing angle stability + foreground blocker rejection + Fresnel
        // ---------------------------------------------------------------------
        {
            PerspectiveCamera cam;
            cam.SetPerspective(45.0f, 1.0f, 0.1f, 50.0f);
            cam.SetPosition({ 0.0f, 0.85f, 5.2f });
            cam.SetRotation({ -11.0f, 0.0f, 0.0f });

            RenderWorld w;
            w.Skybox.Authored = true;
            w.Skybox.Enabled = true;
            w.Skybox.EnvironmentLighting = true;
            RenderDirectionalLight sun{};
            sun.Direction = glm::normalize(glm::vec3(0.0f, 0.25f, -0.97f));
            sun.Color = { 1.0f, 0.96f, 0.90f };
            sun.Intensity = 0.45f;
            w.DirectionalLight = sun;

            // Underwater cyan-blue floor at y = -1.2 (subtle emissive fill so Fresnel sky ramp dominates at grazing)
            RenderMeshRecord floorMr{};
            floorMr.NativeMesh = xzFloor;
            floorMr.NativeView = xzFloor->CaptureView();
            RenderMeshInstance floorInst{};
            floorInst.EntityID = 1510u;
            floorInst.StableUUID = 1510ull;
            floorInst.WorldTransform = glm::translate(glm::mat4(1.0f), { 0.0f, -1.2f, 0.0f });
            floorInst.PrevWorldTransform = floorInst.WorldTransform;
            RenderMaterialRecord floorMat{};
            floorMat.MaterialPath = BuiltinMasterMaterials::kStandardPBR;
            floorMat.UseMaterialGraph = true;
            floorMat.ShadingModelUE = MaterialShadingModel::DefaultLit;
            floorMat.GraphOverrides = {
                { "BaseColor", RenderGraphOverrideType::Float3, { 0.02f, 0.14f, 0.20f, 0.0f } },
                { "EmissiveColor", RenderGraphOverrideType::Float3, { 0.015f, 0.10f, 0.15f, 0.0f } },
                { "EmissiveIntensity", RenderGraphOverrideType::Float, { 1.0f, 0.0f, 0.0f, 0.0f } }
            };
            floorMat.ContentRevision = 1ull;
            w.EmplaceMeshInstance(floorInst, floorMr, floorMat);

            // Bright red opaque foreground blocker poking above water at (0, 0, 2.0)
            RenderMeshRecord boxMr{};
            boxMr.NativeMesh = unitBox;
            boxMr.NativeView = unitBox->CaptureView();
            RenderMeshInstance boxInst{};
            boxInst.EntityID = 1511u;
            boxInst.StableUUID = 1511ull;
            boxInst.WorldTransform = glm::scale(glm::translate(glm::mat4(1.0f), { 0.0f, 0.0f, 2.0f }), { 0.65f, 1.5f, 0.45f });
            boxInst.PrevWorldTransform = boxInst.WorldTransform;
            RenderMaterialRecord boxMat{};
            boxMat.MaterialPath = BuiltinMasterMaterials::kStandardPBR;
            boxMat.UseMaterialGraph = true;
            boxMat.ShadingModelUE = MaterialShadingModel::DefaultLit;
            boxMat.GraphOverrides = {
                { "BaseColor", RenderGraphOverrideType::Float3, { 0.0f, 0.0f, 0.0f, 0.0f } },
                { "EmissiveColor", RenderGraphOverrideType::Float3, { 0.95f, 0.02f, 0.02f, 0.0f } },
                { "EmissiveIntensity", RenderGraphOverrideType::Float, { 1.0f, 0.0f, 0.0f, 0.0f } }
            };
            boxMat.ContentRevision = 1ull;
            w.EmplaceMeshInstance(boxInst, boxMr, boxMat);

            // Horizontal SingleLayerWater surface at y = 0 with perturbed wave normal & strong refraction
            RenderMeshRecord waterMr{};
            waterMr.NativeMesh = xzWater;
            waterMr.NativeView = xzWater->CaptureView();
            RenderMeshInstance waterInst{};
            waterInst.EntityID = 1512u;
            waterInst.StableUUID = 1512ull;
            waterInst.WorldTransform = glm::mat4(1.0f);
            waterInst.PrevWorldTransform = waterInst.WorldTransform;
            RenderMaterialRecord waterMat{};
            waterMat.MaterialPath = BuiltinMasterMaterials::kSingleLayerWater;
            waterMat.UseMaterialGraph = true;
            waterMat.ShadingModelUE = MaterialShadingModel::SingleLayerWater;
            waterMat.GraphOverrides = {
                { "BaseColor", RenderGraphOverrideType::Float3, { 0.0f, 0.0f, 0.0f, 0.0f } },
                { "Roughness", RenderGraphOverrideType::Float, { 0.08f, 0.0f, 0.0f, 0.0f } },
                { "Normal", RenderGraphOverrideType::Float3, { 0.22f, 0.14f, 0.965f, 0.0f } },
                { "IOR", RenderGraphOverrideType::Float, { 1.333f, 0.0f, 0.0f, 0.0f } },
                { "RefractionStrength", RenderGraphOverrideType::Float, { 0.85f, 0.0f, 0.0f, 0.0f } },
                { "AbsorptionCoefficients", RenderGraphOverrideType::Float3, { 0.25f, 0.10f, 0.04f, 0.0f } },
                { "ScatteringCoefficients", RenderGraphOverrideType::Float3, { 0.02f, 0.06f, 0.10f, 0.0f } },
                { "PhaseG", RenderGraphOverrideType::Float, { 0.35f, 0.0f, 0.0f, 0.0f } }
            };
            waterMat.ContentRevision = 1ull;
            w.EmplaceMeshInstance(waterInst, waterMr, waterMat);

            std::vector<uint8_t> img;
            ok &= Check(renderView(w, cam, colTex, depTex, kW, kH, GeometryVisibilityMode::CPUForward, 0x531502ull, &img, nullptr, true),
                        std::string(tag) + ": Grazing refraction render failed");

            const auto blockerRgb = SampleBoxRGB01(img, kW, kH, kW / 2u, 148u, 2);
            // Blocker half-width projects to ~34px; sample water rings cleanly outside at +-48px
            const auto adjLeft = SampleBoxRGB01(img, kW, kH, kW / 2u - 48u, 148u, 2);
            const auto adjRight = SampleBoxRGB01(img, kW, kH, kW / 2u + 48u, 148u, 2);
            const auto steepWater = SampleBoxRGB01(img, kW, kH, 48u, 224u, 2);
            const auto grazingWater = SampleBoxRGB01(img, kW, kH, 48u, 102u, 2);

            const float steepLuma = steepWater[0] + steepWater[1] + steepWater[2];
            const float grazingLuma = grazingWater[0] + grazingWater[1] + grazingWater[2];
            std::cout << "[SLW_GRAZING_REFRACTION] " << tag
                      << " blocker=(" << blockerRgb[0] << "," << blockerRgb[1] << "," << blockerRgb[2] << ")"
                      << " adjL=(" << adjLeft[0] << "," << adjLeft[1] << "," << adjLeft[2] << ")"
                      << " adjR=(" << adjRight[0] << "," << adjRight[1] << "," << adjRight[2] << ")"
                      << " steepLuma=" << steepLuma << " grazingLuma=" << grazingLuma << "\n";

            ok &= Check(blockerRgb[0] > 0.65f && blockerRgb[1] < 0.15f,
                        std::string(tag) + ": Foreground red blocker missing");
            ok &= Check(adjLeft[0] < adjLeft[2] + 0.15f && adjRight[0] < adjRight[2] + 0.15f &&
                        adjLeft[0] < 0.45f && adjRight[0] < 0.45f,
                        std::string(tag) + ": Foreground blocker color bled into adjacent refracted water");
            ok &= Check(steepLuma > 0.05f && grazingLuma >= steepLuma,
                        std::string(tag) + ": Grazing Fresnel reflection did not stay finite and non-decreasing at horizon");
        }

        // ---------------------------------------------------------------------
        // GPU Test 3: [SLW_PHASE_SCATTERING] & [SLW_CROSS_BACKEND]
        // ---------------------------------------------------------------------
        {
            auto renderScatter = [&](float phaseG, std::vector<uint8_t>& outPx) -> bool {
                PerspectiveCamera cam;
                cam.SetPerspective(45.0f, 1.0f, 0.1f, 50.0f);
                cam.SetPosition({ 0.0f, 0.0f, 8.0f });

                RenderWorld w;
                w.Skybox.Authored = true;
                w.Skybox.Enabled = false;
                w.Skybox.EnvironmentLighting = false;
                RenderDirectionalLight sun{};
                sun.Direction = glm::normalize(glm::vec3(0.0f, 0.25f, -0.97f));
                sun.Color = { 1.0f, 1.0f, 1.0f };
                sun.Intensity = 0.65f;
                w.DirectionalLight = sun;

                // Dark floor at z = -3.0 so underwater signal is purely in-scattered sun radiance
                RenderMeshRecord floorMr{};
                floorMr.NativeMesh = fullScreenQuad;
                floorMr.NativeView = fullScreenQuad->CaptureView();
                RenderMeshInstance floorInst{};
                floorInst.EntityID = 1520u;
                floorInst.StableUUID = 1520ull;
                floorInst.WorldTransform = glm::translate(glm::mat4(1.0f), { 0.0f, 0.0f, -3.0f });
                floorInst.PrevWorldTransform = floorInst.WorldTransform;
                RenderMaterialRecord floorMat{};
                floorMat.MaterialPath = BuiltinMasterMaterials::kStandardPBR;
                floorMat.UseMaterialGraph = true;
                floorMat.ShadingModelUE = MaterialShadingModel::DefaultLit;
                floorMat.GraphOverrides = {
                    { "BaseColor", RenderGraphOverrideType::Float3, { 0.0f, 0.0f, 0.0f, 0.0f } },
                    { "EmissiveColor", RenderGraphOverrideType::Float3, { 0.0f, 0.0f, 0.0f, 0.0f } }
                };
                floorMat.ContentRevision = 1ull;
                w.EmplaceMeshInstance(floorInst, floorMr, floorMat);

                RenderMeshRecord waterMr{};
                waterMr.NativeMesh = frontQuad;
                waterMr.NativeView = frontQuad->CaptureView();
                RenderMeshInstance waterInst{};
                waterInst.EntityID = 1521u;
                waterInst.StableUUID = 1521ull;
                waterInst.WorldTransform = glm::mat4(1.0f);
                waterInst.PrevWorldTransform = waterInst.WorldTransform;
                RenderMaterialRecord waterMat{};
                waterMat.MaterialPath = BuiltinMasterMaterials::kSingleLayerWater;
                waterMat.UseMaterialGraph = true;
                waterMat.ShadingModelUE = MaterialShadingModel::SingleLayerWater;
                waterMat.GraphOverrides = {
                    { "BaseColor", RenderGraphOverrideType::Float3, { 0.0f, 0.0f, 0.0f, 0.0f } },
                    { "Roughness", RenderGraphOverrideType::Float, { 0.12f, 0.0f, 0.0f, 0.0f } },
                    { "IOR", RenderGraphOverrideType::Float, { 1.333f, 0.0f, 0.0f, 0.0f } },
                    { "RefractionStrength", RenderGraphOverrideType::Float, { 0.25f, 0.0f, 0.0f, 0.0f } },
                    { "AbsorptionCoefficients", RenderGraphOverrideType::Float3, { 0.20f, 0.12f, 0.08f, 0.0f } },
                    { "ScatteringCoefficients", RenderGraphOverrideType::Float3, { 0.10f, 0.32f, 0.48f, 0.0f } },
                    { "PhaseG", RenderGraphOverrideType::Float, { phaseG, 0.0f, 0.0f, 0.0f } }
                };
                waterMat.ContentRevision = 1ull;
                w.EmplaceMeshInstance(waterInst, waterMr, waterMat);

                return renderView(w, cam, colTex, depTex, kW, kH, GeometryVisibilityMode::VisibilityIndexed, 0x531503ull, &outPx);
            };

            std::vector<uint8_t> imgFwd, imgBack;
            ok &= Check(renderScatter(+0.75f, imgFwd) && renderScatter(-0.50f, imgBack),
                        std::string(tag) + ": Phase scattering renders failed");
            const auto cFwd = SampleBoxRGB01(imgFwd, kW, kH, kW / 2u, kH / 2u, 4);
            const auto cBack = SampleBoxRGB01(imgBack, kW, kH, kW / 2u, kH / 2u, 4);
            const float sumFwd = cFwd[0] + cFwd[1] + cFwd[2];
            const float sumBack = cBack[0] + cBack[1] + cBack[2];
            std::cout << "[SLW_PHASE_SCATTERING] " << tag
                      << " fwd(g=+0.75)=(" << cFwd[0] << "," << cFwd[1] << "," << cFwd[2] << ")"
                      << " back(g=-0.50)=(" << cBack[0] << "," << cBack[1] << "," << cBack[2] << ")\n";
            ok &= Check(sumFwd > sumBack + 0.15f && cFwd[2] > cFwd[0],
                        std::string(tag) + ": Forward HG phase (g=+0.75) must exceed backward HG phase (g=-0.50)");
            if (outHeroRGBA) {
                *outHeroRGBA = std::move(imgFwd);
            }
        }

        colTex.Shutdown();
        depTex.Shutdown();

        // ---------------------------------------------------------------------
        // GPU Test 4: [SLW_PERF_1080P] Full-screen 1080p SingleLayerWater pass delta <= 0.700 ms
        // ---------------------------------------------------------------------
        {
            constexpr uint32_t k1080W = 1920u, k1080H = 1080u;
            RHI::RHITexture col1080, dep1080;
            auto desc1080 = RHI::RHITextureDesc::RenderTarget2D(k1080W, k1080H, RHI::RHITextureFormat::RGBA8_UNORM, "S15SLW1080Col");
            desc1080.Usage = desc1080.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
            ok &= Check(col1080.Init(desc1080) &&
                        dep1080.Init(RHI::RHITextureDesc::DepthStencil2D(k1080W, k1080H, RHI::RHITextureFormat::D32_FLOAT, "S15SLW1080Dep")),
                        std::string(tag) + ": 1080p RT init failed");

            auto measureTransparentMs = [&](bool includeWater, double& outMs, double& outCopyMs, double& outDrawMs) -> bool {
                PerspectiveCamera cam;
                cam.SetPerspective(45.0f, 16.0f / 9.0f, 0.1f, 50.0f);
                cam.SetPosition({ 0.0f, 0.0f, 8.0f });

                RenderWorld w;
                w.Skybox.Authored = true;
                w.Skybox.Enabled = false;
                w.Skybox.EnvironmentLighting = true;
                RenderDirectionalLight sun{};
                sun.Direction = glm::normalize(glm::vec3(0.35f, 0.75f, 0.55f));
                sun.Color = { 1.0f, 0.98f, 0.95f };
                sun.Intensity = 0.40f;
                w.DirectionalLight = sun;

                RenderMeshRecord floorMr{};
                floorMr.NativeMesh = fullScreenQuad;
                floorMr.NativeView = fullScreenQuad->CaptureView();
                RenderMeshInstance floorInst{};
                floorInst.EntityID = 1530u;
                floorInst.StableUUID = 1530ull;
                floorInst.WorldTransform = glm::translate(glm::mat4(1.0f), { 0.0f, 0.0f, -2.0f });
                floorInst.PrevWorldTransform = floorInst.WorldTransform;
                RenderMaterialRecord floorMat{};
                floorMat.MaterialPath = BuiltinMasterMaterials::kStandardPBR;
                floorMat.UseMaterialGraph = true;
                floorMat.ShadingModelUE = MaterialShadingModel::DefaultLit;
                floorMat.ContentRevision = 1ull;
                w.EmplaceMeshInstance(floorInst, floorMr, floorMat);

                if (includeWater) {
                    RenderMeshRecord waterMr{};
                    waterMr.NativeMesh = fullScreenQuad;
                    waterMr.NativeView = fullScreenQuad->CaptureView();
                    RenderMeshInstance waterInst{};
                    waterInst.EntityID = 1531u;
                    waterInst.StableUUID = 1531ull;
                    waterInst.WorldTransform = glm::mat4(1.0f);
                    waterInst.PrevWorldTransform = waterInst.WorldTransform;
                    RenderMaterialRecord waterMat{};
                    waterMat.MaterialPath = BuiltinMasterMaterials::kSingleLayerWater;
                    waterMat.UseMaterialGraph = true;
                    waterMat.ShadingModelUE = MaterialShadingModel::SingleLayerWater;
                    waterMat.ContentRevision = 1ull;
                    w.EmplaceMeshInstance(waterInst, waterMr, waterMat);
                }

                ViewRequest req{};
                req.Kind = RenderViewKind::Main;
                req.Width = k1080W;
                req.Height = k1080H;
                req.Camera = cam;
                req.Settings = makeSettings(GeometryVisibilityMode::VisibilityIndexed);
                req.ColorTarget = &col1080;
                req.DepthTarget = &dep1080;
                req.ViewInstanceKey = 0x531504ull;

                const uint32_t warmupFrames = enableValidation ? 4u : 6u;
                const uint32_t measureFrames = (perfFrames > 0u) ? perfFrames : (enableValidation ? 2u : 8u);
                std::vector<double> samples, copySamples, drawSamples;
                samples.reserve(measureFrames);
                copySamples.reserve(measureFrames);
                drawSamples.reserve(measureFrames);
                for (uint32_t fi = 0u; fi < warmupFrames + measureFrames; ++fi) {
                    req.CameraCut = (fi == 0u);
                    req.ProfilerFrameIndex = frameNum++;
                    if (!svc.RenderView(w, req).Success) return false;
                    if (!device.WaitIdle(15000u)) return false;
                    if (fi >= warmupFrames && svc.GetSceneRendererForTest() &&
                        svc.GetSceneRendererForTest()->IsLastGPUTimestampValid()) {
                        double copyMs = 0.0, drawMs = 0.0;
                        for (const auto& p : svc.GetSceneRendererForTest()->GetLastGPUTimingFrame().Passes) {
                            if (p.Name == "RefractionCopy") copyMs += p.Milliseconds;
                            else if (p.Name == "Transparent") drawMs += p.Milliseconds;
                        }
                        samples.push_back(copyMs + drawMs);
                        copySamples.push_back(copyMs);
                        drawSamples.push_back(drawMs);
                    }
                }
                if (svc.GetSceneRendererForTest()) {
                    svc.GetSceneRendererForTest()->RetireView(0x531504ull);
                }
                if (samples.empty()) return false;
                std::sort(samples.begin(), samples.end());
                std::sort(copySamples.begin(), copySamples.end());
                std::sort(drawSamples.begin(), drawSamples.end());
                outMs = samples[samples.size() / 2u];
                outCopyMs = copySamples[copySamples.size() / 2u];
                outDrawMs = drawSamples[drawSamples.size() / 2u];
                return true;
            };

            double baseMs = 0.0, baseCopyMs = 0.0, baseDrawMs = 0.0;
            double slwMs = 0.0, slwCopyMs = 0.0, slwDrawMs = 0.0;
            ok &= Check(measureTransparentMs(false, baseMs, baseCopyMs, baseDrawMs) &&
                        measureTransparentMs(true, slwMs, slwCopyMs, slwDrawMs),
                        std::string(tag) + ": 1080p SingleLayerWater perf measurement failed");
            const double drawDeltaMs = slwDrawMs - baseDrawMs;
            const double totalDeltaMs = slwMs - baseMs;
            std::cout << "[SLW_PERF_1080P] " << tag
                      << " validation=" << (enableValidation ? 1 : 0)
                      << " Base_Ms=" << std::fixed << std::setprecision(4) << baseMs
                      << " SLW_Ms=" << slwMs
                      << " (Copy=" << slwCopyMs << ", Draw=" << slwDrawMs << ")"
                      << " DrawDelta_Ms=" << drawDeltaMs
                      << " TotalDelta_Ms=" << totalDeltaMs << "\n";
#if defined(NDEBUG)
            if (!enableValidation) {
                ok &= Check(drawDeltaMs <= 0.700,
                            std::string(tag) + ": Release 1080p SingleLayerWater pass delta exceeded 0.700 ms budget (" +
                            std::to_string(drawDeltaMs) + " ms)");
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
        std::cout << (ok ? "[PASS] TestGpuSingleLayerWater(" : "[FAIL] TestGpuSingleLayerWater(") << tag << ")\n";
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
        ok &= Check(TestCpuSingleLayerWater(), "TestCpuSingleLayerWater");
    }
    if (runGpu) {
        std::vector<uint8_t> d3dHero, vkHero;
        if (runD3D12) {
            ok &= Check(TestGpuSingleLayerWater(RHI::RHIType::Direct3D12, "D3D12", enableValidation, perfFrames, &d3dHero),
                        "TestGpuSingleLayerWater(D3D12)");
        }
        if (runVulkan) {
            ok &= Check(TestGpuSingleLayerWater(RHI::RHIType::Vulkan, "Vulkan", enableValidation, perfFrames, &vkHero),
                        "TestGpuSingleLayerWater(Vulkan)");
        }
        if (runD3D12 && runVulkan && !d3dHero.empty() && !vkHero.empty()) {
            const double crossPsnr = ComputePSNR(d3dHero, vkHero);
            std::cout << "[SLW_CROSS_BACKEND] PSNR=" << std::fixed << std::setprecision(2) << crossPsnr << " dB\n";
            ok &= Check(crossPsnr >= 45.0, "D3D12 vs Vulkan SingleLayerWater PSNR below 45 dB");
        }
    }
    return ok ? 0 : 1;
}
