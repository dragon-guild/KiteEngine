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

#include <Kite/Components.hpp>
#include <Kite/Entity.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/LightingComponents.hpp>
#include <Kite/MaterialDebugViewTelemetry.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneExtraction.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIDiagnostics.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using namespace Kite;

namespace {

    bool Check(bool cond, const std::string& msg) {
        if (!cond) std::cerr << "[FAIL] " << msg << "\n";
        return cond;
    }

    bool TestEnumAndComplexityExtractionCPU() {
        bool ok = true;
        std::set<std::string> names;
        for (uint32_t i = 0u; i < kMaterialDebugViewModeCount; ++i) {
            const auto mode = static_cast<MaterialDebugViewMode>(i);
            const char* name = MaterialDebugViewModeName(mode);
            ok &= Check(name && std::string_view(name).size() > 0u, "Empty mode name for index " + std::to_string(i));
            ok &= Check(names.insert(name).second, "Duplicate mode name: " + std::string(name));
        }
        ok &= Check(kMaterialDebugViewModeCount == 15u, "Expected 15 MaterialDebugViewMode values");

        // Unavailable complexity must NEVER format as "0"
        RHI::RHIShaderBytecode empty{};
        const auto unavail = ExtractMaterialShaderComplexity(empty);
        ok &= Check(!unavail.Available, "Empty bytecode must report Available=false");
        ok &= Check(unavail.FormatDisplay() == "unavailable",
                    "Unavailable complexity must format as 'unavailable', got '" + unavail.FormatDisplay() + "'");
        ok &= Check(unavail.SourceLabel == "unavailable", "Unavailable source label must be 'unavailable'");

        // Bogus non-SPIRV/DXIL bytes must also report unavailable, never 0
        RHI::RHIShaderBytecode bogus{};
        bogus.Format = RHI::RHIShaderFormat::SPIRV;
        bogus.Data = { 0xDE, 0xAD, 0xBE, 0xEF };
        const auto bogusStats = ExtractMaterialShaderComplexity(bogus);
        ok &= Check(!bogusStats.Available && bogusStats.FormatDisplay() == "unavailable",
                    "Corrupt bytecode must report 'unavailable', never '0'");

        // Real DXIL & SPIR-V complexity reflection
        auto& compiler = RHI::RHIShaderCompiler::Get();
        if (!compiler.Init()) {
            std::cerr << "[FAIL] RHIShaderCompiler::Init failed\n";
            return false;
        }
        const std::string hlsl =
            "cbuffer C : register(b0, space0) { float4 k; };\n"
            "float4 PSMain(float4 pos : SV_Position) : SV_Target0 {\n"
            "    float a = sin(pos.x * 0.1) + cos(pos.y * 0.1);\n"
            "    return float4(k.rgb * a, 1.0);\n"
            "}\n";

        RHI::RHIShaderCompileDesc dxilDesc{};
        dxilDesc.Source = hlsl;
        dxilDesc.EntryPoint = "PSMain";
        dxilDesc.Stage = RHI::RHIShaderStage::Fragment;
        dxilDesc.Format = RHI::RHIShaderFormat::DXIL;
        dxilDesc.ShaderModel = "6_0";
        const auto dxilRes = compiler.Compile(dxilDesc);
        ok &= Check(dxilRes.Success && dxilRes.Bytecode.IsValid(), "Compile DXIL complexity test shader: " + dxilRes.ErrorMessage);
        const auto dxilStats = ExtractMaterialShaderComplexity(dxilRes.Bytecode);
        ok &= Check(dxilStats.Available && dxilStats.InstructionCount > 0u,
                    "DXIL complexity stats must be available and > 0");
        ok &= Check(dxilStats.SourceLabel == "DXIL reflection",
                    "DXIL complexity source label mismatch: " + dxilStats.SourceLabel);
        std::cout << "[INFO] DXIL complexity: " << dxilStats.FormatDisplay() << "\n";

        RHI::RHIShaderCompileDesc spvDesc = dxilDesc;
        spvDesc.Format = RHI::RHIShaderFormat::SPIRV;
        const auto spvRes = compiler.Compile(spvDesc);
        ok &= Check(spvRes.Success && spvRes.Bytecode.IsValid(), "Compile SPIR-V complexity test shader: " + spvRes.ErrorMessage);
        const auto spvStats = ExtractMaterialShaderComplexity(spvRes.Bytecode);
        ok &= Check(spvStats.Available && spvStats.InstructionCount > 0u,
                    "SPIR-V complexity stats must be available and > 0");
        ok &= Check(spvStats.SourceLabel == "SPIR-V IR ops reflection",
                    "SPIR-V complexity source label mismatch: " + spvStats.SourceLabel);
        std::cout << "[INFO] SPIR-V complexity: " << spvStats.FormatDisplay() << "\n";

        compiler.Shutdown();
        return ok;
    }

    void CleanupSubsystems() {
        RHI::RHIBindlessRegistry::Get().Shutdown();
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool ReadbackRGBA8(RHI::RHITexture& tex, std::vector<uint8_t>& outRGBA) {
        const uint32_t w = tex.GetWidth();
        const uint32_t h = tex.GetHeight();
        const uint32_t rowPitch = ((w * 4u) + 255u) & ~255u;
        RHI::RHIBufferDesc rbDesc{};
        rbDesc.Size = static_cast<uint64_t>(rowPitch) * h;
        rbDesc.Usage = RHI::RHIBufferUsage::None;
        rbDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
        rbDesc.DebugName = "S26_Readback";
        RHI::RHIBuffer staging;
        if (!staging.Init(rbDesc)) {
            return false;
        }
        RHI::RHICommandBuffer cmd;
        if (!cmd.Init(RHI::RHIDevice::Get().GetGraphicsQueue())) return false;
        cmd.Begin();
        cmd.TransitionTexture(tex.GetNative(), RHI::RHIResourceLayout::ColorAttachment, RHI::RHIResourceLayout::CopySource);
        nri::TextureRegionDesc src{};
        src.x = 0; src.y = 0; src.z = 0;
        src.width = static_cast<nri::Dim_t>(w);
        src.height = static_cast<nri::Dim_t>(h);
        src.depth = 1;
        nri::TextureDataLayoutDesc dst{};
        dst.offset = 0;
        dst.rowPitch = rowPitch;
        dst.slicePitch = rowPitch * h;
        cmd.ReadbackTextureToBuffer(*staging.GetNative(), dst, *tex.GetNative(), src);
        cmd.TransitionTexture(tex.GetNative(), RHI::RHIResourceLayout::CopySource, RHI::RHIResourceLayout::ColorAttachment);
        cmd.End();
        cmd.Submit();
        RHI::RHIDevice::Get().WaitIdle();
        outRGBA.assign(static_cast<size_t>(w) * h * 4u, 0u);
        if (const uint8_t* ptr = static_cast<const uint8_t*>(staging.Map())) {
            for (uint32_t y = 0; y < h; ++y) {
                std::memcpy(outRGBA.data() + y * w * 4u, ptr + y * rowPitch, w * 4u);
            }
            staging.Unmap();
            return true;
        }
        return false;
    }

    uint64_t CountNonDarkPixels(const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h) {
        uint64_t count = 0u;
        for (uint32_t i = 0; i < w * h; ++i) {
            const uint8_t r = rgba[i * 4u + 0u];
            const uint8_t g = rgba[i * 4u + 1u];
            const uint8_t b = rgba[i * 4u + 2u];
            if (r + g + b > 40) ++count;
        }
        return count;
    }

    bool TestAllModesOnBackend(RHI::RHIType backend, const char* label, const char* expectedSourceLabel) {
        bool ok = true;
        const uint64_t errBefore = RHI::GetRHIValidationErrorCount();

        auto& device = RHI::RHIDevice::Get();
        RHI::RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = backend;
        devDesc.AllowFallback = false;
        devDesc.Headless = true;
        devDesc.EnableValidation = true;
        if (!device.Init(devDesc)) {
            std::cerr << "[FAIL] Init failed for " << label << "\n";
            CleanupSubsystems();
            return false;
        }
        JobSystem::Init();
        auto& svc = RenderService::Get();
        if (!svc.Init()) {
            std::cerr << "[FAIL] RenderService::Init failed for " << label << "\n";
            CleanupSubsystems();
            return false;
        }

        auto cube = RHI::RHIMesh::CreateCube(1.0f);
        Scene scene;
        auto addCube = [&](const char* name, glm::vec3 pos, glm::vec4 col, float rough, float metal,
                           float coat, bool customDepth, uint32_t stencil, bool missingGraph) {
            Entity e = scene.CreateEntity(name);
            auto id = static_cast<entt::entity>(e);
            scene.GetRegistry().get<TransformComponent>(id).Translation = pos;
            auto& mr = scene.GetRegistry().emplace<MeshInstance3D>(id);
            mr.RHIMeshAsset = cube;
            mr.RenderCustomDepth = customDepth;
            mr.CustomDepthStencilValue = stencil;
            auto& mat = scene.GetRegistry().emplace<MaterialComponent>(id);
            mat.AlbedoColor = col;
            mat.Roughness = rough;
            mat.Metallic = metal;
            mat.ClearcoatStrength = coat;
            mat.AOStrength = 0.85f;
            if (missingGraph) {
                mat.UseMaterialGraph = true;
                mat.AssetPath = "missing_complexity_sentinel.kiteasset";
            }
            scene.MarkTransformDirty(id);
        };
        addCube("TaggedCoatCube", { -0.95f, 0.0f, -3.5f }, { 0.9f, 0.12f, 0.12f, 1.0f }, 0.25f, 0.9f, 0.9f, true, 42u, false);
        addCube("OverlapFront",   {  0.75f, 0.0f, -3.5f }, { 0.15f, 0.85f, 0.25f, 1.0f }, 0.6f, 0.1f, 0.0f, false, 0u, false);
        addCube("OverlapBack",    {  0.75f, 0.0f, -4.2f }, { 0.18f, 0.35f, 0.92f, 1.0f }, 0.4f, 0.5f, 0.0f, false, 0u, true);

        Entity sun = scene.CreateEntity("Sun");
        auto& dl = scene.GetRegistry().emplace<DirectionalLightComponent>(static_cast<entt::entity>(sun));
        dl.Intensity = 4.0f;
        dl.Color = { 1.0f, 0.98f, 0.95f };
        dl.Azimuth = 35.0f;
        dl.Elevation = 45.0f;
        scene.UpdateWorldTransforms();

        RenderWorld world;
        ExtractRenderWorldInto(scene, world, {});

        constexpr uint32_t kW = 256u, kH = 256u;
        RHI::RHITexture color, depth;
        auto cDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S26_Color");
        cDesc.Usage = cDesc.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
        auto dDesc = RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S26_Depth");
        ok &= Check(color.Init(cDesc) && depth.Init(dDesc), std::string(label) + ": target init failed");

        PerspectiveCamera cam;
        cam.SetPosition({ 0.0f, 0.0f, 0.0f });
        cam.SetRotation({ 0.0f, 0.0f, 0.0f });
        cam.SetPerspective(55.0f, 1.0f, 0.1f, 60.0f);

        std::vector<uint8_t> rgba;
        for (uint32_t m = 0u; m < kMaterialDebugViewModeCount; ++m) {
            const auto mode = static_cast<MaterialDebugViewMode>(m);
            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = TestSupport::MakeMinimalRenderSettings();
            req.Settings.EnableShadows = false;
            req.Settings.EnableSkybox = false;
            req.Settings.EnableTAA = false;
            req.Settings.EnableBloom = false;
            req.Settings.EnableAutoExposure = false;
            req.Settings.EnableToneMapping = true;
            req.Settings.MaterialDebugView = mode;
            req.ColorTarget = &color;
            req.DepthTarget = &depth;
            req.ViewInstanceKey = 0x532600ull;
            req.CameraCut = (m == 0u);
            req.ProfilerFrameIndex = m + 1ull;

            const auto res = svc.RenderView(world, req);
            ok &= Check(res.Success, std::string(label) + " mode " + MaterialDebugViewModeName(mode) + " failed: " + res.ErrorMessage);
            if (mode == MaterialDebugViewMode::Lit) continue;

            const auto tele = svc.GetSceneRendererForTest()->GetLastMaterialDebugTelemetry();
            ok &= Check(ReadbackRGBA8(color, rgba), std::string(label) + " readback failed for " + MaterialDebugViewModeName(mode));
            const uint64_t litPx = CountNonDarkPixels(rgba, kW, kH);
            ok &= Check(litPx > 500u, std::string(label) + " mode " + MaterialDebugViewModeName(mode) +
                                          " rendered too few non-dark pixels: " + std::to_string(litPx));

            if (mode == MaterialDebugViewMode::ShaderComplexity) {
                ok &= Check(tele.ComplexitySourceLabel == expectedSourceLabel,
                            std::string(label) + " complexity source mismatch: " + tele.ComplexitySourceLabel);
                ok &= Check(tele.ComplexityAvailableShaders >= 2u,
                            std::string(label) + " expected >=2 available complexity shaders");
                ok &= Check(tele.UnavailableComplexityObserved,
                            std::string(label) + " expected UnavailableComplexityObserved=true for missing graph cube");
            }
            if (mode == MaterialDebugViewMode::QuadOverdraw) {
                ok &= Check(tele.QuadOverdrawForwardActive,
                            std::string(label) + " expected QuadOverdrawForwardActive=true");
                // Sample overlapping right-side center vs background top-left corner
                const size_t bgIdx = (4u * kW + 4u) * 4u;
                const size_t leftIdx = ((kH / 2u) * kW + (kW * 3u / 10u)) * 4u;
                const size_t rightIdx = ((kH / 2u) * kW + (kW * 7u / 10u)) * 4u;
                const int bgLum = rgba[bgIdx] + rgba[bgIdx + 1] + rgba[bgIdx + 2];
                const int leftLum = rgba[leftIdx] + rgba[leftIdx + 1] + rgba[leftIdx + 2];
                const int rightLum = rgba[rightIdx] + rgba[rightIdx + 1] + rgba[rightIdx + 2];
                std::cout << "[INFO] [" << label << "] QuadOverdraw bg=" << bgLum
                          << " singleCube=" << leftLum << " overlapCubes=" << rightLum
                          << " (R/G/B right=" << int(rgba[rightIdx]) << "," << int(rgba[rightIdx+1]) << "," << int(rgba[rightIdx+2]) << ")\n";
                ok &= Check(leftLum > bgLum && rightLum > bgLum,
                            std::string(label) + " QuadOverdraw cubes must differ from background");
                // Overlapping cube (2 layers) must produce non-identical heatmap color from single cube (1 layer)
                const bool diffHeat =
                    std::abs(int(rgba[rightIdx]) - int(rgba[leftIdx])) +
                    std::abs(int(rgba[rightIdx+1]) - int(rgba[leftIdx+1])) +
                    std::abs(int(rgba[rightIdx+2]) - int(rgba[leftIdx+2])) > 20;
                ok &= Check(diffHeat, std::string(label) + " QuadOverdraw overlap color must differ from single layer");
            }
            if (mode == MaterialDebugViewMode::CustomDepth || mode == MaterialDebugViewMode::CustomStencil) {
                const size_t bgIdx = (4u * kW + 4u) * 4u;
                const size_t taggedIdx = ((kH / 2u) * kW + (kW * 3u / 10u)) * 4u;
                const int bgLum = rgba[bgIdx] + rgba[bgIdx + 1] + rgba[bgIdx + 2];
                const int tagLum = rgba[taggedIdx] + rgba[taggedIdx + 1] + rgba[taggedIdx + 2];
                ok &= Check(bgLum == 0 && tagLum > 40,
                            std::string(label) + " " + MaterialDebugViewModeName(mode) +
                                " expected bg=0 tagged>40 (got bg=" + std::to_string(bgLum) + " tag=" + std::to_string(tagLum) + ")");
            }
            std::cout << "[INFO] [" << label << "] mode=" << MaterialDebugViewModeName(mode)
                      << " litPx=" << litPx << " src=" << tele.ComplexitySourceLabel << "\n";
        }

        const uint64_t nriErrors = RHI::GetRHIValidationErrorCount() - errBefore;
        std::cout << "[INFO] [" << label << "] nriErrors=" << nriErrors << "\n";
        ok &= Check(nriErrors == 0ull, std::string(label) + " expected 0 [NRI Error], got " + std::to_string(nriErrors));

        color.Shutdown();
        depth.Shutdown();
        svc.Shutdown();
        CleanupSubsystems();
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    bool runGpu = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--gpu") runGpu = true;
    }
    bool ok = true;
    if (!runGpu) {
        ok &= TestEnumAndComplexityExtractionCPU();
        if (!ok) return 1;
        std::cout << "[PASS] KiteM53MaterialDebugViewTests\n";
        return 0;
    }
    ok &= TestAllModesOnBackend(RHI::RHIType::Direct3D12, "D3D12", "DXIL reflection");
    ok &= TestAllModesOnBackend(RHI::RHIType::Vulkan, "Vulkan", "SPIR-V IR ops reflection");
    if (!ok) return 1;
    std::cout << "[PASS] KiteM53MaterialDebugViewTests_GPU\n";
    return 0;
}
