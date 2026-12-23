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

#include <Kite/PerspectiveCamera.hpp>
#include <Kite/EngineSubsystem.hpp>
#include <Kite/EngineSubsystems.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/RenderDiagnostics.hpp>
#include <Kite/RenderGraph.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/VisBufferBinningData.hpp>
#include <Kite/VisibilityBufferData.hpp>
#include <Kite/VisibilityBufferPass.hpp>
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
#include <chrono>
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

    std::string ReadRepoFile(const char* relPath) {
        const std::filesystem::path fullPath = std::filesystem::path(KITE_SOURCE_DIR) / relPath;
        std::ifstream f(fullPath, std::ios::binary);
        if (!f.is_open()) return {};
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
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

    glm::vec4 UnpackRGBA8(uint32_t packed) {
        const float r = static_cast<float>(packed & 0xFFu) / 255.0f;
        const float g = static_cast<float>((packed >> 8u) & 0xFFu) / 255.0f;
        const float b = static_cast<float>((packed >> 16u) & 0xFFu) / 255.0f;
        const float a = static_cast<float>((packed >> 24u) & 0xFFu) / 255.0f;
        return { r, g, b, a };
    }

    double ComputeImagePSNR(const std::vector<uint32_t>& refRGBA, const std::vector<uint32_t>& testRGBA) {
        if (refRGBA.size() != testRGBA.size() || refRGBA.empty()) return 0.0;
        double sumSq = 0.0;
        for (size_t i = 0u; i < refRGBA.size(); ++i) {
            const glm::vec4 a = UnpackRGBA8(refRGBA[i]);
            const glm::vec4 b = UnpackRGBA8(testRGBA[i]);
            const double dr = static_cast<double>(a.r) - static_cast<double>(b.r);
            const double dg = static_cast<double>(a.g) - static_cast<double>(b.g);
            const double db = static_cast<double>(a.b) - static_cast<double>(b.b);
            sumSq += dr * dr + dg * dg + db * db;
        }
        const double mse = sumSq / (3.0 * static_cast<double>(refRGBA.size()));
        if (mse <= 1e-12) return 100.0;
        return 10.0 * std::log10(1.0 / mse);
    }

    bool ReadbackRGBA8Texture(RHI::RHIDevice& device, const RHI::RHITexture& tex, std::vector<uint32_t>& outPixels) {
        if (!tex.IsValid()) return false;
        const uint32_t w = tex.GetWidth();
        const uint32_t h = tex.GetHeight();
        const uint32_t rowAlign = (std::max)(
            1u, device.GetNRICore().GetDeviceDesc(*device.GetNRIDevice()).memoryAlignment.uploadBufferTextureRow);
        const uint32_t rowPitch = ((w * 4u) + rowAlign - 1u) & ~(rowAlign - 1u);
        const uint64_t bufSize = static_cast<uint64_t>(rowPitch) * h;

        RHI::RHIBuffer rb;
        RHI::RHIBufferDesc rbDesc{};
        rbDesc.Size = bufSize;
        rbDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
        rbDesc.DebugName = "S10ReadbackRGBA8";
        if (!rb.Init(rbDesc)) return false;

        const auto lease = device.GetResources().AcquireNative(tex.GetNative());
        const auto state = lease
            ? device.GetResources().GetTextureState(lease.GetHandle(), 0, 0, nri::PlaneBits::COLOR)
            : std::nullopt;
        const RHI::RHIResourceLayout curLayout = state.has_value()
            ? FromNRILayout(state->layout)
            : RHI::RHIResourceLayout::ShaderResource;

        RHI::RHICommandBuffer cmd;
        if (!cmd.Init(device.GetGraphicsQueue()) || !cmd.Begin()) return false;
        cmd.KeepAlive(tex.AcquireLease());
        cmd.KeepAlive(rb.AcquireLease());
        if (curLayout != RHI::RHIResourceLayout::CopySource) {
            cmd.TransitionTexture(tex.GetNative(), curLayout, RHI::RHIResourceLayout::CopySource);
        }
        nri::TextureRegionDesc region{};
        region.width = static_cast<nri::Dim_t>(w);
        region.height = static_cast<nri::Dim_t>(h);
        region.depth = 1u;
        nri::TextureDataLayoutDesc dstLayout{};
        dstLayout.rowPitch = rowPitch;
        dstLayout.slicePitch = bufSize;
        cmd.ReadbackTextureToBuffer(*rb.GetNative(), dstLayout, *tex.GetNative(), region);
        if (curLayout != RHI::RHIResourceLayout::CopySource) {
            cmd.TransitionTexture(tex.GetNative(), RHI::RHIResourceLayout::CopySource, curLayout);
        }
        if (!cmd.End() || !cmd.Submit() || !device.WaitIdle()) return false;

        const void* mapped = rb.Map();
        if (!mapped) return false;
        outPixels.resize(static_cast<size_t>(w) * h);
        const auto* srcBytes = static_cast<const uint8_t*>(mapped);
        for (uint32_t y = 0u; y < h; ++y) {
            std::memcpy(&outPixels[static_cast<size_t>(y) * w],
                        srcBytes + static_cast<size_t>(y) * rowPitch,
                        static_cast<size_t>(w) * sizeof(uint32_t));
        }
        rb.Unmap();
        return true;
    }

    bool TestCpuShadingModelsAndGBufferMeta() {
        bool ok = true;

        // 1. C++ / HLSL struct size and enum sync checks
        static_assert(sizeof(VisDeferredTileTelemetry) == 32u, "VisDeferredTileTelemetry must stay 32 bytes");
        static_assert(static_cast<uint32_t>(VisGBufferShadingModel::EmptyOrForward) == 0u);
        static_assert(static_cast<uint32_t>(VisGBufferShadingModel::StandardPBR) == 1u);
        static_assert(static_cast<uint32_t>(VisGBufferShadingModel::ClearcoatAnisotropy) == 2u);
        static_assert(static_cast<uint32_t>(VisGBufferShadingModel::Sheen) == 3u);
        static_assert(static_cast<uint32_t>(VisGBufferShadingModel::TwoSidedFoliage) == 4u);
        static_assert(static_cast<uint32_t>(VisGBufferShadingModel::ExtendedPBR) == 5u);
        static_assert(static_cast<uint32_t>(VisGBufferShadingModel::SubsurfaceProfile) == 6u);
        static_assert(static_cast<uint32_t>(VisGBufferShadingModel::Eye) == 7u);
        static_assert(static_cast<uint32_t>(VisGBufferShadingModel::Hair) == 8u);
        static_assert(kVisGBufferMaxShadingModelId == 31u);
        static_assert(kVisDeferredBinSlotCharacter == 2u);
        static_assert(kVisDeferredBinTotalSlots == 3u);
        static_assert(kVisDeferredTelemetryUIntCount == 12u);

        ok &= Check(!IsVisGBufferCharacterShadingModel(1u) && !IsVisGBufferCharacterShadingModel(5u),
                    "Legacy models must not classify as character shading models");
        ok &= Check(IsVisGBufferCharacterShadingModel(6u) &&
                    IsVisGBufferCharacterShadingModel(7u) &&
                    IsVisGBufferCharacterShadingModel(8u),
                    "Models 6/7/8 must classify as character shading models");

        // 2. Exhaustive 5-bit GBuffer meta pack/unpack across 0..31 x all 8 flag bits
        for (uint32_t id = 0u; id <= kVisGBufferMaxShadingModelId; ++id) {
            for (uint32_t flagBits = 0u; flagBits < 8u; ++flagBits) {
                const uint32_t flags = flagBits << 3u;
                const float enc = PackVisGBufferShadingMeta(id, flags);
                uint32_t outId = 0xFFFFFFFFu;
                uint32_t outFlags = 0xFFFFFFFFu;
                UnpackVisGBufferShadingMeta(enc, outId, outFlags);
                ok &= Check(outId == id && outFlags == flags,
                            "5-bit GBuffer meta round-trip mismatch id=" + std::to_string(id) +
                            " flags=" + std::to_string(flags));
                if (id <= 5u) {
                    const uint32_t legacy = (id & 7u) | (flags & 0x38u);
                    ok &= Check(enc < 64.0f && static_cast<uint32_t>(enc) == legacy,
                                "Legacy GBuffer meta encoding changed for id=" + std::to_string(id));
                }
            }
        }

        // 3. Deferred tile classifier checks including Character bin
        ok &= Check(ClassifyVisDeferredTileCPU(false, false, false, false, true) == VisDeferredTileBin::Skipped,
                    "Skipped background tile must remain Skipped");
        ok &= Check(ClassifyVisDeferredTileCPU(true, false, false, false, false) == VisDeferredTileBin::SimpleStandardPBR,
                    "SimpleStandardPBR tile classification mismatch");
        ok &= Check(ClassifyVisDeferredTileCPU(true, true, false, false, false) == VisDeferredTileBin::FullExtended,
                    "FullExtended tile classification mismatch");
        ok &= Check(ClassifyVisDeferredTileCPU(true, false, false, false, true) == VisDeferredTileBin::Character,
                    "Character tile classification mismatch");
        ok &= Check(ClassifyVisDeferredTileCPU(true, true, false, false, true) == VisDeferredTileBin::Character,
                    "Mixed Extended+Character tile must promote to Character");
        ok &= Check(ClassifyVisDeferredTileCPU(true, false, false, true, true) == VisDeferredTileBin::FullExtended,
                    "ForceExtendedGlobal must override Character tile to FullExtended");

        // 4. Shared ShadingModels.hlsli consumers check
        for (const char* rel : {
                "Engine/Resources/Shaders/ForwardPBR.hlsl",
                "Engine/Resources/Shaders/MaterialSurface.hlsl",
                "Engine/Resources/Shaders/VisDeferredLighting.hlsl",
                "Engine/Resources/Shaders/SurfaceLightingCommon.hlsli",
                "Engine/Resources/Shaders/RayTracingCommon.hlsli" }) {
            const std::string src = ReadRepoFile(rel);
            ok &= Check(src.find("ShadingModels.hlsli") != std::string::npos,
                        std::string(rel) + " must include ShadingModels.hlsli");
        }

        // 5. DXC compile verification (DXIL + SPIR-V) across all affected shaders & entries
        auto& compiler = RHI::RHIShaderCompiler::Get();
        ok &= Check(compiler.Init(), "RHIShaderCompiler::Init failed");
        auto& lib = RHI::RHIShaderLibrary::Get();
        lib.SetShaderRootDirectory((std::filesystem::path(KITE_SOURCE_DIR) / "Engine" / "Resources" / "Shaders").string());

        struct CompileCase {
            const char* File;
            const char* Entry;
            const char* SM;
            std::vector<RHI::RHIShaderMacro> Macros;
        };
        const std::vector<CompileCase> cases = {
            { "VisDeferredTileClassify.hlsl", "CSDefBinClear",      "6_0", { { "KITE_VIS_WAVE_FAST_PATH", "0" } } },
            { "VisDeferredTileClassify.hlsl", "CSDefBinClassify",   "6_0", { { "KITE_VIS_WAVE_FAST_PATH", "0" } } },
            { "VisDeferredTileClassify.hlsl", "CSDefBinClassify",   "6_0", { { "KITE_VIS_WAVE_FAST_PATH", "1" } } },
            { "VisDeferredTileClassify.hlsl", "CSDefBinFinalize",   "6_0", { { "KITE_VIS_WAVE_FAST_PATH", "0" } } },
            { "VisDeferredLighting.hlsl",     "CSMain",             "6_0", { { "KITE_BINDLESS_CUBE_CAPACITY", "64" }, { "KITE_VIS_WAVE_FAST_PATH", "0" } } },
            { "VisDeferredLighting.hlsl",     "CSMainSimplePBR",    "6_0", { { "KITE_BINDLESS_CUBE_CAPACITY", "64" }, { "KITE_VIS_WAVE_FAST_PATH", "1" }, { "KITE_VIS_SIMPLE_PBR_FAST_PATH", "1" } } },
            { "VisDeferredLighting.hlsl",     "CSMainFullExtended", "6_0", { { "KITE_BINDLESS_CUBE_CAPACITY", "64" }, { "KITE_VIS_WAVE_FAST_PATH", "1" }, { "KITE_VIS_SIMPLE_PBR_FAST_PATH", "0" } } },
            { "VisDeferredLighting.hlsl",     "CSMainCharacter",    "6_0", { { "KITE_BINDLESS_CUBE_CAPACITY", "64" }, { "KITE_VIS_WAVE_FAST_PATH", "1" }, { "KITE_VIS_SIMPLE_PBR_FAST_PATH", "0" }, { "KITE_VIS_CHARACTER_SHADING_PATH", "1" } } },
            { "ForwardPBR.hlsl",              "PSMain",             "6_0", {} },
            { "RayTracedReflections.hlsl",    "CSTrace",            "6_6", { { "KITE_RT_REFLECTION_TRACE", "1" } } },
        };

        for (const auto& c : cases) {
            RHI::LoadedShaderSource loaded{};
            std::string loadErr;
            if (!Check(lib.LoadShader(c.File, loaded, &loadErr),
                       std::string("LoadShader failed for ") + c.File + ": " + loadErr)) {
                ok = false;
                continue;
            }
            for (const auto fmt : { RHI::RHIShaderFormat::DXIL, RHI::RHIShaderFormat::SPIRV }) {
                RHI::RHIShaderCompileDesc cd{};
                cd.Source = loaded.Source;
                cd.SourcePath = loaded.VirtualPath;
                cd.IncludeDirs = loaded.IncludeDirs;
                cd.EntryPoint = c.Entry;
                cd.Stage = (std::string_view(c.Entry) == "PSMain")
                    ? RHI::RHIShaderStage::Fragment
                    : RHI::RHIShaderStage::Compute;
                cd.Format = fmt;
                cd.ShaderModel = c.SM;
                cd.HLSLVersion = "2021";
                cd.Macros = c.Macros;
                const auto res = compiler.Compile(cd);
                ok &= Check(res.Success && res.Bytecode.IsValid(),
                            std::string("DXC compile failed (") +
                            (fmt == RHI::RHIShaderFormat::DXIL ? "DXIL" : "SPIRV") + ") " +
                            c.File + ":" + c.Entry + " -> " + res.ErrorMessage);
            }
        }

        if (compiler.IsInitialized()) compiler.Shutdown();
        std::cout << (ok ? "[PASS] TestCpuShadingModelsAndGBufferMeta\n" : "[FAIL] TestCpuShadingModelsAndGBufferMeta\n");
        return ok;
    }

    constexpr const char* kMetaWriteHLSL = R"(
#include "VisGBufferCommon.hlsli"

RWTexture2D<float4> out_GBuf2 : register(u0, space1);

[numthreads(8, 8, 1)]
void CSWrite(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= 32u || dtid.y >= 8u) return;
    uint modelID = dtid.x;
    uint flags = dtid.y << 3u;
    out_GBuf2[dtid.xy] = float4(0.0, 0.0, 0.0, KitePackGBufferShadingMeta(modelID, flags));
}
)";

    constexpr const char* kMetaReadHLSL = R"(
#include "VisGBufferCommon.hlsli"

Texture2D<float4>        g_GBuf2 : register(t0, space1);
RWStructuredBuffer<uint> out_RB  : register(u0, space2);

[numthreads(8, 8, 1)]
void CSRead(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= 32u || dtid.y >= 8u) return;
    float encoded = g_GBuf2.Load(int3(dtid.xy, 0)).w;
    uint outModelID = 0u;
    uint outFlags = 0u;
    KiteUnpackGBufferShadingMeta(encoded, outModelID, outFlags);
    out_RB[dtid.y * 32u + dtid.x] = (outModelID & 0xFFu) | ((outFlags & 0xFFu) << 8u);
}
)";

    constexpr const char* kFillSyntheticGBufferHLSL = R"(
#include "VisGBufferCommon.hlsli"

RWTexture2D<float4> out_GBuf0 : register(u0, space1);
RWTexture2D<float4> out_GBuf1 : register(u1, space1);
RWTexture2D<float4> out_GBuf2 : register(u2, space1);
RWTexture2D<float4> out_GBuf3 : register(u3, space1);
RWTexture2D<float>  out_Depth : register(u4, space1);

[numthreads(8, 8, 1)]
void CSFill(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= 256u || dtid.y >= 256u) return;
    uint quadX = dtid.x >= 128u ? 1u : 0u;
    uint quadY = dtid.y >= 128u ? 1u : 0u;
    uint quad = (quadY << 1u) | quadX;

    uint modelID = KITE_VIS_SHADING_MODEL_EMPTY_OR_FORWARD;
    uint flags = 0u;
    float depthVal = 0.0;
    float3 albedo = float3(0.0, 0.0, 0.0);
    float roughness = 0.4;
    float metallic = 0.1;
    float3 emissive = float3(0.0, 0.0, 0.0);
    float4 gb3 = float4(0.0, 0.0, 0.0, 0.0);

    if (quad == 1u) {
        modelID = KITE_VIS_SHADING_MODEL_STANDARD_PBR;
        flags = KITE_VIS_GBUFFER_FLAG_HAS_REFLECTION;
        depthVal = 0.5;
        albedo = float3(0.65, 0.65, 0.65);
        emissive = float3(0.05, 0.05, 0.05);
    } else if (quad == 2u) {
        uint tileIdx = (dtid.x >> 3u) + (dtid.y >> 3u);
        uint m = tileIdx & 3u;
        modelID = (m == 0u) ? KITE_VIS_SHADING_MODEL_CLEARCOAT_ANISO :
                  (m == 1u) ? KITE_VIS_SHADING_MODEL_SHEEN :
                  (m == 2u) ? KITE_VIS_SHADING_MODEL_TWO_SIDED_FOLIAGE :
                              KITE_VIS_SHADING_MODEL_EXTENDED_PBR;
        depthVal = 0.5;
        albedo = float3(0.35, 0.55, 0.75);
        emissive = float3(0.04, 0.06, 0.08);
        gb3 = float4(0.5, 0.25, 0.25, 0.4);
    } else if (quad == 3u) {
        uint tileIdx = (dtid.x >> 3u) + (dtid.y >> 3u);
        uint c = tileIdx % 3u;
        modelID = (c == 0u) ? KITE_VIS_SHADING_MODEL_SUBSURFACE_PROFILE :
                  (c == 1u) ? KITE_VIS_SHADING_MODEL_EYE :
                              KITE_VIS_SHADING_MODEL_HAIR;
        depthVal = 0.5;
        albedo = float3(0.82, 0.62, 0.54);
        emissive = float3(0.18, 0.12, 0.10);
        gb3 = float4(2.0, 0.85, 0.5, 0.6);
    }

    float2 encN = KiteOctEncodeNormal(float3(0.0, 1.0, 0.0));
    out_GBuf0[dtid.xy] = float4(albedo, 1.0);
    out_GBuf1[dtid.xy] = float4(encN, roughness, metallic);
    out_GBuf2[dtid.xy] = float4(emissive, KitePackGBufferShadingMeta(modelID, flags));
    out_GBuf3[dtid.xy] = gb3;
    out_Depth[dtid.xy] = depthVal;
}
)";

    bool CompileInlineCompute(const char* src,
                              const char* virtualName,
                              const char* entry,
                              RHI::RHIShaderFormat fmt,
                              const std::string& shaderDir,
                              RHI::RHIShaderCompileResult& outRes) {
        RHI::RHIShaderCompileDesc cd{};
        cd.Source = src;
        cd.SourcePath = virtualName;
        cd.IncludeDirs = { shaderDir };
        cd.EntryPoint = entry;
        cd.Stage = RHI::RHIShaderStage::Compute;
        cd.Format = fmt;
        cd.ShaderModel = "6_0";
        cd.HLSLVersion = "2021";
        outRes = RHI::RHIShaderCompiler::Get().Compile(cd);
        return outRes.Success && outRes.Bytecode.IsValid();
    }

    std::shared_ptr<RHI::RHIMaterial> MakePBRMaterial(const char* name,
                                                      const glm::vec4& baseColor,
                                                      float roughness,
                                                      float metallic,
                                                      float coatStrength = 0.0f,
                                                      float coatRough = 0.04f,
                                                      bool sheenEnabled = false) {
        RHI::RHIMaterialDesc md{};
        md.Name = name;
        md.ShadingModel = RHI::RHIShadingModel::SolidColor;
        md.BaseColor = baseColor;
        md.Roughness = roughness;
        md.Metallic = metallic;
        md.ClearcoatStrength = coatStrength;
        md.ClearcoatRoughness = coatRough;
        md.SheenEnabled = sheenEnabled;
        md.SheenColor = { 0.9f, 0.4f, 0.3f };
        md.SheenRoughness = 0.35f;
        return std::make_shared<RHI::RHIMaterial>(md);
    }

    bool TestGpuShadingModelsAndGBufferMeta(RHI::RHIType backend, const char* tag) {
        bool ok = true;
        const std::string shaderDir = (std::filesystem::path(KITE_SOURCE_DIR) / "Engine" / "Resources" / "Shaders").string();
        RHI::RHIShaderLibrary::Get().SetShaderRootDirectory(shaderDir);

        auto& device = RHI::RHIDevice::Get();
        RHI::RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = backend;
        devDesc.AllowFallback = false;
        devDesc.Headless = true;
        devDesc.EnableValidation = true;
        if (!Check(device.Init(devDesc), std::string(tag) + ": RHIDevice::Init failed")) {
            return false;
        }

        struct GpuCleanup {
            bool RendererUp = false;
            RHISceneRenderer* Renderer = nullptr;
            void Cleanup() {
                if (RHI::RHIDevice::Get().IsNativeReady()) {
                    RHI::RHIDevice::Get().WaitIdle();
                }
                if (RendererUp && Renderer) {
                    Renderer->Shutdown();
                    RendererUp = false;
                }
                RHI::RHIBindlessRegistry::Get().Shutdown();
                RHI::RHIPipelineCache::Get().Clear();
                if (RHI::RHIShaderCompiler::Get().IsInitialized()) {
                    RHI::RHIShaderCompiler::Get().Shutdown();
                }
                if (RHI::RHIDevice::Get().IsNativeReady()) {
                    RHI::RHIDevice::Get().Shutdown();
                }
            }
            ~GpuCleanup() { Cleanup(); }
        } cleanup{};

        if (!Check(RHI::RHIShaderCompiler::Get().Init(), std::string(tag) + ": RHIShaderCompiler::Init failed")) {
            return false;
        }

        RHISceneRenderer renderer;
        if (!Check(renderer.Init(device, false), std::string(tag) + ": RHISceneRenderer::Init failed")) {
            return false;
        }
        cleanup.Renderer = &renderer;
        cleanup.RendererUp = true;

        const uint64_t valBefore = RHI::GetRHIValidationErrorCount();
        const RHI::RHIShaderFormat fmt = (backend == RHI::RHIType::Vulkan)
            ? RHI::RHIShaderFormat::SPIRV
            : RHI::RHIShaderFormat::DXIL;

        // -----------------------------------------------------------------
        // Test A: GBuffer2 fp16 5-bit GPU pack/unpack round-trip (32 x 8)
        // -----------------------------------------------------------------
        {
            bool okA = true;
            RHI::RHIShaderCompileResult writeRes, readRes;
            okA &= Check(CompileInlineCompute(kMetaWriteHLSL, "MetaWrite.hlsl", "CSWrite", fmt, shaderDir, writeRes) &&
                         CompileInlineCompute(kMetaReadHLSL, "MetaRead.hlsl", "CSRead", fmt, shaderDir, readRes),
                         std::string(tag) + ": Test A shader compile failed");

            if (okA) {
                const auto writeAuto = writeRes.Reflection.BuildPipelineLayoutDesc(0u);
                const auto readAuto = readRes.Reflection.BuildPipelineLayoutDesc(0u);
                RHI::RHIPipelineLayout writeLayout, readLayout;
                okA &= Check(writeLayout.Init(writeAuto) && writeAuto.DescriptorSets.size() == 1u &&
                             readLayout.Init(readAuto) && readAuto.DescriptorSets.size() == 2u,
                             std::string(tag) + ": Test A layout init failed");

                RHI::RHIDescriptorPool pool;
                RHI::RHIDescriptorPoolDesc poolDesc{};
                poolDesc.MaxDescriptorSets = 4u;
                poolDesc.MaxStorageTextures = 4u;
                poolDesc.MaxTextures = 4u;
                poolDesc.MaxStorageBuffers = 4u;
                poolDesc.MaxStorageStructuredBuffers = 4u;
                okA &= Check(pool.Init(poolDesc), std::string(tag) + ": Test A descriptor pool init failed");

                RHI::RHITexture gb2Tex;
                okA &= Check(gb2Tex.Init(RHI::RHITextureDesc::StorageTexture2D(32u, 8u, RHI::RHITextureFormat::RGBA16_FLOAT, "S10MetaGB2")),
                             std::string(tag) + ": Test A gb2Tex init failed");

                RHI::RHIBuffer outBuf, rbBuf;
                okA &= Check(outBuf.Init(RHI::RHIBufferDesc::Structured(256u, sizeof(uint32_t), true, RHI::RHIMemoryLocation::Device, "S10MetaOut")),
                             std::string(tag) + ": Test A outBuf init failed");
                RHI::RHIBufferDesc rbDesc{};
                rbDesc.Size = 256u * sizeof(uint32_t);
                rbDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
                rbDesc.DebugName = "S10MetaRB";
                okA &= Check(rbBuf.Init(rbDesc), std::string(tag) + ": Test A rbBuf init failed");

                nri::DescriptorSet* writeSet0 = pool.AllocateDescriptorSet(writeLayout, 0u);
                nri::DescriptorSet* readSet0 = pool.AllocateDescriptorSet(readLayout, 0u);
                nri::DescriptorSet* readSet1 = pool.AllocateDescriptorSet(readLayout, 1u);
                okA &= Check(writeSet0 != nullptr && readSet0 != nullptr && readSet1 != nullptr,
                             std::string(tag) + ": Test A AllocateDescriptorSet failed");

                RHI::RHIComputePipelineDesc wDesc{ &writeLayout, writeRes.Bytecode };
                RHI::RHIComputePipelineDesc rDesc{ &readLayout, readRes.Bytecode };
                nri::Pipeline* wPSO = RHI::RHIPipelineCache::Get().GetOrCreateComputePipeline(wDesc);
                nri::Pipeline* rPSO = RHI::RHIPipelineCache::Get().GetOrCreateComputePipeline(rDesc);
                okA &= Check(wPSO != nullptr && rPSO != nullptr, std::string(tag) + ": Test A compute PSO failed");

                if (okA) {
                    const std::array<nri::Descriptor*, 1> uavTex = { gb2Tex.GetUAV() };
                    const std::array<nri::Descriptor*, 1> srvTex = { gb2Tex.GetSRV() };
                    const std::array<nri::Descriptor*, 1> uavBuf = { outBuf.GetUAV() };
                    okA &= Check(pool.UpdateTextureRange(writeSet0, 0u, 0u, uavTex) &&
                                 pool.UpdateTextureRange(readSet0, 0u, 0u, srvTex) &&
                                 pool.UpdateBufferRange(readSet1, 0u, 0u, uavBuf),
                                 std::string(tag) + ": Test A descriptor updates failed");

                    RHI::RHICommandBuffer cmd;
                    okA &= Check(cmd.Init(device.GetGraphicsQueue()) && cmd.Begin(),
                                 std::string(tag) + ": Test A cmd begin failed");
                    if (okA) {
                        cmd.KeepAlive(gb2Tex.AcquireLease());
                        cmd.KeepAlive(outBuf.AcquireLease());
                        cmd.KeepAlive(rbBuf.AcquireLease());
                        cmd.TransitionTexture(gb2Tex.GetNative(), RHI::RHIResourceLayout::Undefined, RHI::RHIResourceLayout::ShaderResourceStorage);
                        cmd.TransitionBuffer(outBuf.GetNative(), RHI::RHIAccess::None, RHI::RHIAccess::ShaderResourceStorage);

                        cmd.SetPipelineLayout(nri::BindPoint::COMPUTE, writeLayout);
                        pool.Bind(cmd.GetNative());
                        RHI::RHIDescriptorPool::BindDescriptorSet(cmd.GetNative(), 0u, writeSet0, nri::BindPoint::COMPUTE);
                        cmd.SetPipeline(wPSO);
                        cmd.Dispatch(4u, 1u, 1u);

                        cmd.TransitionTexture(gb2Tex.GetNative(), RHI::RHIResourceLayout::ShaderResourceStorage, RHI::RHIResourceLayout::ShaderResource);

                        cmd.SetPipelineLayout(nri::BindPoint::COMPUTE, readLayout);
                        RHI::RHIDescriptorPool::BindDescriptorSet(cmd.GetNative(), 0u, readSet0, nri::BindPoint::COMPUTE);
                        RHI::RHIDescriptorPool::BindDescriptorSet(cmd.GetNative(), 1u, readSet1, nri::BindPoint::COMPUTE);
                        cmd.SetPipeline(rPSO);
                        cmd.Dispatch(4u, 1u, 1u);

                        cmd.TransitionBuffer(outBuf.GetNative(), RHI::RHIAccess::ShaderResourceStorage, RHI::RHIAccess::CopySource);
                        cmd.CopyBuffer(*rbBuf.GetNative(), 0ull, *outBuf.GetNative(), 0ull, 256u * sizeof(uint32_t));
                        okA &= Check(cmd.End() && cmd.Submit() && device.WaitIdle(),
                                     std::string(tag) + ": Test A submit failed");
                    }
                    if (okA) {
                        const void* mapped = rbBuf.Map();
                        okA &= Check(mapped != nullptr, std::string(tag) + ": Test A readback Map failed");
                        if (mapped) {
                            const auto* words = static_cast<const uint32_t*>(mapped);
                            uint32_t matches = 0u;
                            for (uint32_t fl = 0u; fl < 8u; ++fl) {
                                for (uint32_t id = 0u; id < 32u; ++id) {
                                    const uint32_t got = words[fl * 32u + id];
                                    if ((got & 0xFFu) == id && ((got >> 8u) & 0xFFu) == (fl << 3u)) {
                                        ++matches;
                                    }
                                }
                            }
                            rbBuf.Unmap();
                            okA &= Check(matches == 256u,
                                         std::string(tag) + ": Test A GPU 5-bit GBuffer2 round-trip matches=" + std::to_string(matches) + "/256");
                            std::cout << "[PASS] " << tag << " GBuffer2 fp16 5-bit GPU round-trip: " << matches << "/256 exact\n";
                        }
                    }
                }
                device.WaitIdle();
                pool.Shutdown();
                writeLayout.Shutdown();
                readLayout.Shutdown();
            }
            ok &= okA;
        }

        // -----------------------------------------------------------------
        // Test B: Synthetic 256x256 4-quadrant Character Tile Queue Routing
        // -----------------------------------------------------------------
        {
            bool okB = true;
            if (!RHI::RHIBindlessRegistry::Get().IsInitialized()) {
                okB &= Check(RHI::RHIBindlessRegistry::Get().Init(),
                             std::string(tag) + ": Test B RHIBindlessRegistry::Init failed");
            }
            VisibilityBufferPass visPass;
            okB &= Check(visPass.Init({}) && visPass.EnsureDeferredTileBinningInitialized() && visPass.IsDeferredTileBinningAvailable(),
                         std::string(tag) + ": Test B VisibilityBufferPass init failed");

            RHI::RHIShaderCompileResult fillRes;
            okB &= Check(CompileInlineCompute(kFillSyntheticGBufferHLSL, "FillSynth.hlsl", "CSFill", fmt, shaderDir, fillRes),
                         std::string(tag) + ": Test B CSFill compile failed");

            if (okB) {
                constexpr uint32_t kW = 256u;
                constexpr uint32_t kH = 256u;
                RHI::RHITexture gb0, gb1, gb2, gb3, depthTex, hdrOut;
                auto hdrDesc = RHI::RHITextureDesc::StorageTexture2D(kW, kH, RHI::RHITextureFormat::RGBA16_FLOAT, "S10HdrOut");
                hdrDesc.Usage = hdrDesc.Usage | RHI::RHITextureUsage::CopySource;
                okB &= Check(
                    gb0.Init(RHI::RHITextureDesc::StorageTexture2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S10GB0")) &&
                    gb1.Init(RHI::RHITextureDesc::StorageTexture2D(kW, kH, RHI::RHITextureFormat::RGBA16_FLOAT, "S10GB1")) &&
                    gb2.Init(RHI::RHITextureDesc::StorageTexture2D(kW, kH, RHI::RHITextureFormat::RGBA16_FLOAT, "S10GB2")) &&
                    gb3.Init(RHI::RHITextureDesc::StorageTexture2D(kW, kH, RHI::RHITextureFormat::RGBA16_FLOAT, "S10GB3")) &&
                    depthTex.Init(RHI::RHITextureDesc::StorageTexture2D(kW, kH, RHI::RHITextureFormat::R32_FLOAT, "S10Depth")) &&
                    hdrOut.Init(hdrDesc),
                    std::string(tag) + ": Test B texture creation failed");

                // 1. Fill 4 quadrants via CSFill
                if (okB) {
                    RHI::RHIPipelineLayout fillLayout;
                    RHI::RHIDescriptorPool fillPool;
                    RHI::RHIDescriptorPoolDesc fpd{};
                    fpd.MaxDescriptorSets = 1u;
                    fpd.MaxStorageTextures = 5u;
                    okB &= Check(fillLayout.Init(fillRes.Reflection.BuildPipelineLayoutDesc(0u)) && fillPool.Init(fpd),
                                 std::string(tag) + ": Test B fill layout/pool init failed");
                    nri::DescriptorSet* fillSet = fillPool.AllocateDescriptorSet(fillLayout, 0u);
                    RHI::RHIComputePipelineDesc fcp{ &fillLayout, fillRes.Bytecode };
                    nri::Pipeline* fillPSO = RHI::RHIPipelineCache::Get().GetOrCreateComputePipeline(fcp);
                    okB &= Check(fillSet != nullptr && fillPSO != nullptr, std::string(tag) + ": Test B fill set/PSO failed");
                    if (okB) {
                        const std::array<nri::Descriptor*, 1> u0 = { gb0.GetUAV() };
                        const std::array<nri::Descriptor*, 1> u1 = { gb1.GetUAV() };
                        const std::array<nri::Descriptor*, 1> u2 = { gb2.GetUAV() };
                        const std::array<nri::Descriptor*, 1> u3 = { gb3.GetUAV() };
                        const std::array<nri::Descriptor*, 1> u4 = { depthTex.GetUAV() };
                        okB &= Check(fillPool.UpdateTextureRange(fillSet, 0u, 0u, u0) &&
                                     fillPool.UpdateTextureRange(fillSet, 1u, 0u, u1) &&
                                     fillPool.UpdateTextureRange(fillSet, 2u, 0u, u2) &&
                                     fillPool.UpdateTextureRange(fillSet, 3u, 0u, u3) &&
                                     fillPool.UpdateTextureRange(fillSet, 4u, 0u, u4),
                                     std::string(tag) + ": Test B fill descriptor update failed");
                        RHI::RHICommandBuffer fcmd;
                        okB &= Check(fcmd.Init(device.GetGraphicsQueue()) && fcmd.Begin(),
                                     std::string(tag) + ": Test B fill cmd begin failed");
                        if (okB) {
                            for (auto* t : { &gb0, &gb1, &gb2, &gb3, &depthTex }) {
                                fcmd.KeepAlive(t->AcquireLease());
                                fcmd.TransitionTexture(t->GetNative(), RHI::RHIResourceLayout::Undefined, RHI::RHIResourceLayout::ShaderResourceStorage);
                            }
                            fcmd.KeepAlive(hdrOut.AcquireLease());
                            fcmd.TransitionTexture(hdrOut.GetNative(), RHI::RHIResourceLayout::Undefined, RHI::RHIResourceLayout::ShaderResourceStorage);
                            fcmd.SetPipelineLayout(nri::BindPoint::COMPUTE, fillLayout);
                            fillPool.Bind(fcmd.GetNative());
                            RHI::RHIDescriptorPool::BindDescriptorSet(fcmd.GetNative(), 0u, fillSet, nri::BindPoint::COMPUTE);
                            fcmd.SetPipeline(fillPSO);
                            fcmd.Dispatch(kW / 8u, kH / 8u, 1u);
                            for (auto* t : { &gb0, &gb1, &gb2, &gb3, &depthTex }) {
                                fcmd.TransitionTexture(t->GetNative(), RHI::RHIResourceLayout::ShaderResourceStorage, RHI::RHIResourceLayout::ShaderResource);
                            }
                            okB &= Check(fcmd.End() && fcmd.Submit() && device.WaitIdle(),
                                         std::string(tag) + ": Test B fill submit failed");
                        }
                    }
                    fillPool.Shutdown();
                    fillLayout.Shutdown();
                }

                // 2. Run VisDeferredTileClassify + RecordBinnedDeferredLighting inside RenderGraph
                if (okB && visPass.BeginFrame()) {
                    PerspectiveCamera synthCam;
                    synthCam.SetPerspective(60.0f, 1.0f, 0.1f, 100.0f);
                    synthCam.SetViewMatrix(glm::lookAt(glm::vec3(0, 0, 5), glm::vec3(0, 0, 0), glm::vec3(0, 1, 0)), glm::vec3(0, 0, 5));

                    VisResolveDispatchInputs inputs{};
                    inputs.ResolveConstants.ViewportParams = glm::vec4(static_cast<float>(kW), static_cast<float>(kH),
                                                                       1.0f / static_cast<float>(kW), 1.0f / static_cast<float>(kH));
                    inputs.ResolveConstants.ConfigParams = glm::uvec4(0u, 0u, 0u, 0u);
                    inputs.ResolveConstants.CameraPosAndHDR = glm::vec4(0.0f, 0.0f, 5.0f, 1.0f);
                    inputs.ResolveConstants.InvViewProjection = glm::inverse(synthCam.GetViewProjectionMatrix());
                    inputs.GBuffer = { &gb0, &gb1, &gb2, &gb3 };
                    inputs.SceneDepth = &depthTex;
                    inputs.OutHDRColor = &hdrOut;

                    okB &= Check(visPass.PrepareDeferredTileBinning(inputs, 0u, 0u),
                                 std::string(tag) + ": Test B PrepareDeferredTileBinning failed: " + visPass.GetDeferredBinningDiagnostic());

                    RenderGraph graph;
                    const auto rgGB0 = graph.Import("GB0", gb0.GetNative(), true);
                    const auto rgGB1 = graph.Import("GB1", gb1.GetNative(), true);
                    const auto rgGB2 = graph.Import("GB2", gb2.GetNative(), true);
                    const auto rgGB3 = graph.Import("GB3", gb3.GetNative(), true);
                    const auto rgDep = graph.Import("Dep", depthTex.GetNative(), true);
                    const auto rgHdr = graph.Import("HDR", hdrOut.GetNative(), true);
                    const auto rgFbRefl = graph.Import("VisFallbackReflUAV", visPass.GetFallbackFloatUAVTexture().GetNative(), false);

                    graph.AddPass("VisDeferredTileClassify",
                        std::vector<RenderGraph::Use>{
                            { rgGB2,    RHI::RHIResourceLayout::ShaderResource,        RenderGraph::Access::Read },
                            { rgHdr,    RHI::RHIResourceLayout::ShaderResourceStorage, RenderGraph::Access::ReadWrite },
                            { rgFbRefl, RHI::RHIResourceLayout::ShaderResourceStorage, RenderGraph::Access::Write }
                        });
                    graph.AddPass("VisDeferredLighting",
                        std::vector<RenderGraph::Use>{
                            { rgGB0,    RHI::RHIResourceLayout::ShaderResource,        RenderGraph::Access::Read },
                            { rgGB1,    RHI::RHIResourceLayout::ShaderResource,        RenderGraph::Access::Read },
                            { rgGB2,    RHI::RHIResourceLayout::ShaderResource,        RenderGraph::Access::Read },
                            { rgGB3,    RHI::RHIResourceLayout::ShaderResource,        RenderGraph::Access::Read },
                            { rgDep,    RHI::RHIResourceLayout::ShaderResource,        RenderGraph::Access::Read },
                            { rgHdr,    RHI::RHIResourceLayout::ShaderResourceStorage, RenderGraph::Access::ReadWrite },
                            { rgFbRefl, RHI::RHIResourceLayout::ShaderResourceStorage, RenderGraph::Access::Write }
                        },
                        { "VisDeferredTileClassify" });
                    graph.MarkOutput(rgHdr);

                    okB &= Check(visPass.DeclareDeferredTileClassifyReads(graph, "VisDeferredTileClassify", inputs) &&
                                 visPass.DeclareDeferredLightingReads(graph, "VisDeferredLighting", inputs) &&
                                 visPass.DeclareDeferredBinnedIndirectReads(graph, "VisDeferredLighting") &&
                                 graph.Compile(),
                                 std::string(tag) + ": Test B RenderGraph compile failed: " + graph.GetError());

                    RHI::RHICommandBuffer cmd;
                    okB &= Check(cmd.Init(device.GetGraphicsQueue()) && cmd.Begin(),
                                 std::string(tag) + ": Test B cmd begin failed");
                    if (okB) {
                        bool recOk = graph.BeginPass("VisDeferredTileClassify", cmd);
                        if (recOk) recOk = visPass.RecordDeferredTileClassify(cmd, inputs);
                        if (recOk) recOk = graph.BeginPass("VisDeferredLighting", cmd);
                        if (recOk) recOk = visPass.RecordBinnedDeferredLighting(cmd, inputs);
                        okB &= Check(recOk,
                                     std::string(tag) + ": Test B pass record failed: rg=" + graph.GetError() +
                                     " | bin=" + visPass.GetDeferredBinningDiagnostic() +
                                     " | diag=" + visPass.GetDiagnostic());
                        graph.EndRecording();
                        RHI::RHICompletionToken tok{};
                        okB &= Check(cmd.End() && cmd.SubmitAsync(tok, device.GetGraphicsQueue()) && device.WaitIdle(),
                                     std::string(tag) + ": Test B submit failed");
                        visPass.StampCompletion(tok);
                    }

                    VisDeferredTileTelemetry telem{};
                    uint32_t charTiles = 0u;
                    okB &= Check(visPass.ReadbackDeferredTileTelemetry(telem) &&
                                 visPass.ReadbackDeferredCharacterTileCount(charTiles),
                                 std::string(tag) + ": Test B telemetry readback failed");

                    std::cout << "[INFO] " << tag << " Character Tile Routing: Total=" << telem.TotalTiles
                              << " Skipped=" << telem.SkippedTiles
                              << " Simple=" << telem.SimpleTiles
                              << " Extended=" << telem.ExtendedTiles
                              << " Character=" << charTiles
                              << " Overflow=" << telem.OverflowTiles << "\n";
                    okB &= Check(telem.TotalTiles == 1024u &&
                                 telem.SkippedTiles == 256u &&
                                 telem.SimpleTiles == 256u &&
                                 telem.ExtendedTiles == 256u &&
                                 charTiles == 256u &&
                                 telem.OverflowTiles == 0u,
                                 std::string(tag) + ": Test B expected exact 256/256/256/256 tile quadrant split");

                    // Read back center pixel of Character quadrant (192, 192) from RGBA16F hdrOut
                    RHI::RHIBuffer pixRB;
                    RHI::RHIBufferDesc prd{};
                    const uint32_t rowAlign = (std::max)(
                        1u, device.GetNRICore().GetDeviceDesc(*device.GetNRIDevice()).memoryAlignment.uploadBufferTextureRow);
                    const uint32_t rowPitch = (8u + rowAlign - 1u) & ~(rowAlign - 1u);
                    prd.Size = rowPitch;
                    prd.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
                    prd.DebugName = "S10HdrCenterRB";
                    if (Check(pixRB.Init(prd), std::string(tag) + ": Test B hdr center readback buffer failed")) {
                        RHI::RHICommandBuffer rcmd;
                        if (Check(rcmd.Init(device.GetGraphicsQueue()) && rcmd.Begin(),
                                  std::string(tag) + ": Test B hdr center cmd failed")) {
                            rcmd.KeepAlive(hdrOut.AcquireLease());
                            rcmd.KeepAlive(pixRB.AcquireLease());
                            rcmd.TransitionTexture(hdrOut.GetNative(), RHI::RHIResourceLayout::ShaderResourceStorage, RHI::RHIResourceLayout::CopySource);
                            nri::TextureRegionDesc region{};
                            region.x = 192u;
                            region.y = 192u;
                            region.width = 1u;
                            region.height = 1u;
                            region.depth = 1u;
                            nri::TextureDataLayoutDesc dld{};
                            dld.rowPitch = rowPitch;
                            dld.slicePitch = rowPitch;
                            rcmd.ReadbackTextureToBuffer(*pixRB.GetNative(), dld, *hdrOut.GetNative(), region);
                            rcmd.TransitionTexture(hdrOut.GetNative(), RHI::RHIResourceLayout::CopySource, RHI::RHIResourceLayout::ShaderResourceStorage);
                            if (Check(rcmd.End() && rcmd.Submit() && device.WaitIdle(),
                                      std::string(tag) + ": Test B hdr readback submit failed")) {
                                const auto* halfs = static_cast<const uint16_t*>(pixRB.Map());
                                okB &= Check(halfs != nullptr && (halfs[0] != 0u || halfs[1] != 0u || halfs[2] != 0u),
                                             std::string(tag) + ": Test B Character tile must write non-zero shaded HDR pixel");
                                if (halfs) pixRB.Unmap();
                            }
                        }
                    }
                }
            }
            visPass.Shutdown();
            ok &= okB;
        }

        // -----------------------------------------------------------------
        // Test C: Legacy Scene Parity (models 0..5) + Simple-PBR Budget
        // -----------------------------------------------------------------
        {
            bool okC = true;
            constexpr uint32_t kW = 320u;
            constexpr uint32_t kH = 180u;
            RHI::RHITexture col, dep;
            auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S10LegCol");
            colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
            okC &= Check(col.Init(colDesc) && dep.Init(RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S10LegDep")),
                         std::string(tag) + ": Test C RT init failed");

            auto sphere = RHI::RHIMesh::CreateSphere(0.55f, 20u, 28u);
            auto cube = RHI::RHIMesh::CreateCube(1.0f);
            auto floorMesh = RHI::RHIMesh::CreatePlane(14.0f, 14.0f, 6u, 6u);
            auto stdMat = MakePBRMaterial("S10Std", { 0.8f, 0.25f, 0.2f, 1.0f }, 0.35f, 0.1f);
            auto coatMat = MakePBRMaterial("S10Coat", { 0.2f, 0.7f, 0.3f, 1.0f }, 0.3f, 0.2f, 0.85f, 0.08f);
            auto sheenMat = MakePBRMaterial("S10Sheen", { 0.25f, 0.2f, 0.65f, 1.0f }, 0.75f, 0.0f, 0.0f, 0.04f, true);
            okC &= Check(sphere && cube && floorMesh && stdMat && coatMat && sheenMat,
                         std::string(tag) + ": Test C mesh/material init failed");

            if (okC) {
                auto pushInst = [](RenderWorld& w, uint32_t id, const std::shared_ptr<RHI::RHIMesh>& m,
                                   const std::shared_ptr<const RHI::RHIMeshView>& mv, const std::shared_ptr<RHI::RHIMaterial>& mat,
                                   uint64_t uuid, const glm::mat4& xf) {
                    RenderMeshRecord mr{};
                    mr.NativeMesh = m;
                    mr.NativeView = mv;
                    RenderMaterialRecord matR{};
                    matR.RHIMaterialAsset = mat;
                    matR.MaterialUUID = uuid;
                    matR.PatternMode = 3;
                    matR.AlbedoColor = mat->GetDesc().BaseColor;
                    matR.Roughness = mat->GetDesc().Roughness;
                    matR.Metallic = mat->GetDesc().Metallic;
                    matR.SheenEnabled = mat->GetDesc().SheenEnabled;
                    matR.SheenColor = mat->GetDesc().SheenColor;
                    matR.SheenRoughness = mat->GetDesc().SheenRoughness;
                    RenderMeshInstance inst{};
                    inst.EntityID = id;
                    inst.StableUUID = uuid;
                    inst.WorldTransform = xf;
                    inst.PrevWorldTransform = xf;
                    w.EmplaceMeshInstance(inst, mr, matR);
                };

                RenderWorld legacyWorld{};
                legacyWorld.Skybox.Authored = true;
                legacyWorld.Skybox.Enabled = false;
                legacyWorld.Skybox.EnvironmentLighting = false;
                RenderDirectionalLight sun{};
                sun.Direction = glm::normalize(glm::vec3(-0.4f, -0.8f, -0.45f));
                sun.Color = { 1.0f, 0.96f, 0.9f };
                sun.Intensity = 3.0f;
                legacyWorld.DirectionalLight = sun;

                pushInst(legacyWorld, 1u, floorMesh, floorMesh->CaptureView(), stdMat, 1001ull, glm::mat4(1.0f));
                pushInst(legacyWorld, 2u, sphere, sphere->CaptureView(), stdMat, 1002ull,
                         glm::translate(glm::mat4(1.0f), { -1.3f, 0.6f, -2.5f }));
                pushInst(legacyWorld, 3u, cube, cube->CaptureView(), coatMat, 1003ull,
                         glm::translate(glm::mat4(1.0f), { 0.0f, 0.6f, -2.5f }));
                pushInst(legacyWorld, 4u, cube, cube->CaptureView(), sheenMat, 1004ull,
                         glm::translate(glm::mat4(1.0f), { 1.3f, 0.6f, -2.5f }));

                PerspectiveCamera cam;
                cam.SetPerspective(55.0f, static_cast<float>(kW) / static_cast<float>(kH), 0.1f, 100.0f);
                cam.SetViewMatrix(glm::lookAt(glm::vec3(0.0f, 1.5f, 3.5f), glm::vec3(0.0f, 0.4f, -2.5f), glm::vec3(0.0f, 1.0f, 0.0f)),
                                  glm::vec3(0.0f, 1.5f, 3.5f));

                auto makeVisSettings = [](bool binned) {
                    SceneRenderSettings s = TestSupport::MakeMinimalRenderSettings();
                    s.GeometryRouteMode = GeometryVisibilityMode::VisibilityIndexed;
                    s.EnableDeferredLightingTileBinning = binned;
                    s.EnableSkybox = false;
                    s.EnableShadows = false;
                    s.EnableToneMapping = false;
                    return s;
                };

                auto runView = [&](bool binned, uint32_t frames, std::vector<uint32_t>& outPx,
                                   VisDeferredTileTelemetry* outTelem, double& outAvgMs) -> bool {
                    const SceneRenderSettings s = makeVisSettings(binned);
                    // Warmup 1 frame before timing
                    renderer.RenderWorldView(legacyWorld, cam, &col, &dep, s, nullptr, {}, true);
                    device.WaitIdle();
                    if (!renderer.WasLastRenderSuccessful()) return false;

                    const auto t0 = std::chrono::steady_clock::now();
                    for (uint32_t f = 0u; f < frames; ++f) {
                        renderer.RenderWorldView(legacyWorld, cam, &col, &dep, s, nullptr, {}, false);
                        device.WaitIdle();
                        if (!renderer.WasLastRenderSuccessful()) return false;
                    }
                    const auto t1 = std::chrono::steady_clock::now();
                    outAvgMs = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(frames);
                    if (!ReadbackRGBA8Texture(device, col, outPx)) return false;
                    if (outTelem && !renderer.ReadbackLastDeferredTileTelemetry(*outTelem)) return false;
                    return true;
                };

                std::vector<uint32_t> unbinnedPx, binnedPx;
                VisDeferredTileTelemetry binTelem{};
                double unbinnedMs = 0.0, binnedMs = 0.0;
                okC &= Check(runView(false, 8u, unbinnedPx, nullptr, unbinnedMs) &&
                             runView(true, 8u, binnedPx, &binTelem, binnedMs),
                             std::string(tag) + ": Test C legacy scene render failed");

                const auto& lastDiag = renderer.GetDiagnostics().GetFrame().DeferredTileBinningTelemetry;
                const double psnr = ComputeImagePSNR(unbinnedPx, binnedPx);
                std::cout << "[PARITY] " << tag << " Legacy Scene Unbinned vs Binned: PSNR="
                          << std::fixed << std::setprecision(2) << psnr << " dB | Simple=" << binTelem.SimpleTiles
                          << " Extended=" << binTelem.ExtendedTiles << " Character=" << lastDiag.CharacterTiles
                          << " Skipped=" << binTelem.SkippedTiles
                          << " | avgMs unbinned=" << std::setprecision(3) << unbinnedMs
                          << " binned=" << binnedMs << "\n";
                okC &= Check(psnr >= 60.0, std::string(tag) + ": Test C legacy PSNR must be >= 60 dB");
                okC &= Check(binTelem.SimpleTiles > 0u && binTelem.ExtendedTiles > 0u &&
                             lastDiag.CharacterTiles == 0u &&
                             (binTelem.SimpleTiles + binTelem.ExtendedTiles + binTelem.SkippedTiles) == binTelem.TotalTiles,
                             std::string(tag) + ": Test C legacy tile telemetry mismatch");
            }
            ok &= okC;
        }

        ok &= Check(device.WaitIdle(), std::string(tag) + ": WaitIdle failed");
        ok &= Check(RHI::GetRHIValidationErrorCount() == valBefore,
                    std::string(tag) + ": NRI validation errors detected");
        cleanup.Cleanup();
        std::cout << (ok ? "[PASS] TestGpuShadingModelsAndGBufferMeta(" : "[FAIL] TestGpuShadingModelsAndGBufferMeta(") << tag << ")\n";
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
        ok &= Check(TestCpuShadingModelsAndGBufferMeta(), "TestCpuShadingModelsAndGBufferMeta");
    }
    if (runGpu) {
        ok &= Check(TestGpuShadingModelsAndGBufferMeta(RHI::RHIType::Direct3D12, "D3D12"),
                    "TestGpuShadingModelsAndGBufferMeta(D3D12)");
        ok &= Check(TestGpuShadingModelsAndGBufferMeta(RHI::RHIType::Vulkan, "Vulkan"),
                    "TestGpuShadingModelsAndGBufferMeta(Vulkan)");
    }
    subsystems.ShutdownAll();
    return ok ? 0 : 1;
}
