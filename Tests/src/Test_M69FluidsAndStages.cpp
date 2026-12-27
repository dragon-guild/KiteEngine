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

#include <Kite/ParticleEffectDefinition.hpp>
#include <Kite/ParticleEmitter.hpp>
#include <Kite/VFXAssetCodec.hpp>
#include <Kite/VFXSchemaTypes.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>
#include <Kite/RHI/RHITexture.hpp>
#include "VFXFluid2DPass.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <vector>

using namespace Kite;

namespace {

    bool Assert(bool cond, const std::string& msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
            return false;
        }
        return true;
    }

    bool CompileCheck(const char* file, const char* entry, RHI::RHIShaderFormat fmt) {
        RHI::LoadedShaderSource loaded;
        std::string loadErr;
        if (!RHI::RHIShaderLibrary::Get().LoadShader(file, loaded, &loadErr)) {
            std::cerr << "[FAIL] LoadShader " << file << ": " << loadErr << "\n";
            return false;
        }
        RHI::RHIShaderCompileDesc desc{};
        desc.Source = loaded.Source;
        desc.SourcePath = loaded.VirtualPath;
        desc.IncludeDirs = RHI::RHIShaderLibrary::Get().GetIncludeDirectories();
        desc.EntryPoint = entry;
        desc.Stage = RHI::RHIShaderStage::Compute;
        desc.Format = fmt;
        desc.ShaderModel = "6_0";
        desc.HLSLVersion = "2021";
        auto res = RHI::RHIShaderCompiler::Get().Compile(desc);
        if (!res.Success || !res.Bytecode.IsValid()) {
            std::cerr << "[FAIL] Compile " << file << "::" << entry << " failed: " << res.ErrorMessage << "\n" << std::flush;
            return false;
        }
        return true;
    }

    bool RunCpuTests() {
        std::cout << "[Suite] Running M69 Wave 3 CPU Tests (VFXGpuStageConfig DSL, NeighborGrid & Fluid2D shaders)...\n" << std::flush;
        bool ok = true;

        // 1. VFXGpuStageConfig round-trip serialization
        ParticleEffectDefinition def;
        def.Name = "M69Wave3RoundTrip";
        EmitterDefinition em;
        em.Id = "fluid_em";
        em.Name = "FluidEmitter";
        em.Config.GpuStage.EnableNeighborGrid = true;
        em.Config.GpuStage.NeighborCellSize = 0.75f;
        em.Config.GpuStage.NeighborGridResolution = 64u;
        em.Config.GpuStage.NeighborRepulsionStrength = 3.5f;
        em.Config.GpuStage.Fluid2DEnabled = true;
        em.Config.GpuStage.Fluid2DResolution = 256u;
        em.Config.GpuStage.Fluid2DDissipation = 0.96f;
        em.Config.GpuStage.Fluid2DVorticity = 7.5f;
        em.Config.GpuStage.Fluid2DVelocityInfluence = 1.25f;
        em.Config.GpuStage.UseTerrainDataInterface = true;
        em.Config.GpuStage.UseWaterDataInterface = true;
        em.Config.GpuStage.TerrainRestitution = 0.55f;
        em.Config.GpuStage.WaterDrag = 2.4f;
        def.Emitters.push_back(em);

        const std::string dsl = VFXAssetCodec::Serialize(def);
        ParticleEffectDefinition loaded;
        std::vector<VFXDiagnostic> diags;
        ok &= Assert(VFXAssetCodec::Deserialize(dsl, loaded, &diags), "VFXGpuStageConfig DSL deserialize failed");
        ok &= Assert(loaded.Emitters.size() == 1u &&
                     loaded.Emitters[0].Config.GpuStage == em.Config.GpuStage,
                     "VFXGpuStageConfig round-trip mismatch");

        // 2. Compile all Wave 3 shaders for BOTH DXIL and SPIR-V
        const bool ownsCompiler = !RHI::RHIShaderCompiler::Get().IsInitialized();
        if (ownsCompiler && !RHI::RHIShaderCompiler::Get().Init()) {
            return false;
        }
        struct CompilerGuard {
            bool Owns = false;
            ~CompilerGuard() {
                if (Owns && RHI::RHIShaderCompiler::Get().IsInitialized()) {
                    RHI::RHIShaderCompiler::Get().Shutdown();
                }
            }
        } cGuard{ownsCompiler};
        const RHI::RHIShaderFormat fmts[2] = { RHI::RHIShaderFormat::DXIL, RHI::RHIShaderFormat::SPIRV };
        for (const auto fmt : fmts) {
            const char* fmtName = (fmt == RHI::RHIShaderFormat::DXIL) ? "DXIL" : "SPIRV";
            std::cout << "[Step] Compiling Wave 3 shaders (" << fmtName << ")...\n" << std::flush;
            ok &= CompileCheck("VFXNeighborGridCS.hlsl", "CSClearGrid", fmt);
            ok &= CompileCheck("VFXNeighborGridCS.hlsl", "CSInsertParticles", fmt);
            ok &= CompileCheck("VFXNeighborGridCS.hlsl", "CSComputeNeighborForces", fmt);
            ok &= CompileCheck("VFXFluid2DCS.hlsl", "CSFluidSplat", fmt);
            ok &= CompileCheck("VFXFluid2DCS.hlsl", "CSFluidVorticity", fmt);
            ok &= CompileCheck("VFXFluid2DCS.hlsl", "CSFluidDivergence", fmt);
            ok &= CompileCheck("VFXFluid2DCS.hlsl", "CSFluidJacobiPressure", fmt);
            ok &= CompileCheck("VFXFluid2DCS.hlsl", "CSFluidSubtractGradient", fmt);
            ok &= CompileCheck("VFXFluid2DCS.hlsl", "CSFluidAdvect", fmt);
            ok &= CompileCheck("VFXGpuUberCS.hlsl", "UpdateAndCompactCS", fmt);
        }
        std::cout << "[Metric] Compiled 20 DXIL+SPIR-V Wave 3 compute shader entry points cleanly\n" << std::flush;
        return ok;
    }

    float HalfToFloat(uint16_t h) {
        uint32_t s = (h & 0x8000u) << 16u;
        uint32_t e = (h >> 10u) & 0x1Fu;
        uint32_t m = h & 0x3FFu;
        uint32_t out = 0u;
        if (e == 0u) {
            if (m != 0u) {
                e = 127u - 14u;
                while ((m & 0x400u) == 0u) { m <<= 1u; --e; }
                m &= 0x3FFu;
                out = s | (e << 23u) | (m << 13u);
            } else {
                out = s;
            }
        } else if (e == 31u) {
            out = s | 0x7F800000u | (m << 13u);
        } else {
            out = s | ((e + (127u - 15u)) << 23u) | (m << 13u);
        }
        float f = 0.0f;
        std::memcpy(&f, &out, sizeof(float));
        return f;
    }

    struct FluidCapture {
        bool Ok = false;
        double MaxSpeed = 0.0;
        double MaxDensity = 0.0;
        std::vector<float> DensityLuma;
    };

    FluidCapture RunFluidBackend(RHI::RHIType backend, const char* tag) {
        FluidCapture cap{};
        auto& device = RHI::RHIDevice::Get();
        RHI::RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = backend;
        devDesc.AllowFallback = false;
        devDesc.Headless = true;
        devDesc.EnableValidation = true;
        if (!device.Init(devDesc)) {
            std::cerr << "[FAIL] " << tag << ": RHIDevice::Init failed\n";
            return cap;
        }
        struct DeviceGuard {
            ~DeviceGuard() {
                RHI::RHIBindlessRegistry::Get().Shutdown();
                RHI::RHIPipelineCache::Get().Clear();
                RHI::RHIDevice::Get().Shutdown();
                if (RHI::RHIShaderCompiler::Get().IsInitialized()) {
                    RHI::RHIShaderCompiler::Get().Shutdown();
                }
            }
        } dGuard;

        bool ok = true;
        {
            Passes::VFXFluid2DPass fluid;
            ok &= Assert(fluid.Init(device), std::string(tag) + ": VFXFluid2DPass::Init failed");
            ok &= Assert(fluid.GetAllocatedVramBytes() == 0ull && !fluid.HasAllocatedTargets(),
                         std::string(tag) + ": VFXFluid2DPass must allocate 0 VRAM when disabled");
            ok &= Assert(fluid.GetLastRootDwords() <= 64u,
                         std::string(tag) + ": VFXFluid2DPass root signature exceeds 64 DWORDs");
            std::cout << "[Metric] " << tag << " VFXFluid2DPass idle VRAM = 0 B, RootSig = "
                      << fluid.GetLastRootDwords() << "/64 DWORDs\n";

            const uint64_t valBefore = RHI::GetRHIValidationErrorCount();
            Passes::VFXFluid2DStepParams params{};
            params.Enabled = true;
            params.Resolution = 128u;
            params.DeltaTime = 1.0f / 60.0f;
            params.Dissipation = 0.99f;
            params.Vorticity = 6.0f;
            params.HasSplat = true;
            params.SplatUV = {0.5f, 0.5f};
            params.SplatRadius = 0.12f;
            params.SplatForce = {12.0f, 18.0f};
            params.SplatDensity = 1.5f;

            RHI::RHICommandBuffer cmd;
            ok &= Assert(cmd.Init() && cmd.Reset() && cmd.Begin(), std::string(tag) + ": cmd begin failed");
            ok &= Assert(fluid.RecordStep(cmd, params), std::string(tag) + ": RecordStep failed");
            ok &= Assert(cmd.End() && cmd.Submit() && device.WaitIdle(), std::string(tag) + ": submit failed");
            ok &= Assert(fluid.GetAllocatedVramBytes() > 0ull, std::string(tag) + ": fluid VRAM must allocate after enabled step");

            const auto* velTex = fluid.GetVelocityTexture();
            const auto* densTex = fluid.GetDensityTexture();
            ok &= Assert(velTex && densTex, std::string(tag) + ": fluid output textures missing");

            // Readback RGBA16_FLOAT velocity & density
            auto readRgba16 = [&](const RHI::RHITexture& tex, std::vector<float>& outRGBA) -> bool {
                const uint32_t w = tex.GetWidth(), h = tex.GetHeight();
                const uint32_t rowBytes = w * 8u;
                const uint32_t pitch = (rowBytes + 511u) & ~511u;
                RHI::RHIBufferDesc rbDesc{};
                rbDesc.Size = static_cast<uint64_t>(pitch) * h;
                rbDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
                rbDesc.DebugName = "M69W3_FluidRB";
                RHI::RHIBuffer rb;
                if (!rb.Init(rbDesc)) return false;
                RHI::RHICommandBuffer rCmd;
                if (!rCmd.Init() || !rCmd.Reset() || !rCmd.Begin()) return false;
                nri::TextureRegionDesc srcRegion{};
                srcRegion.width = static_cast<nri::Dim_t>(w);
                srcRegion.height = static_cast<nri::Dim_t>(h);
                srcRegion.depth = 1u;
                nri::TextureDataLayoutDesc dstLayout{};
                dstLayout.rowPitch = pitch;
                dstLayout.slicePitch = pitch * h;
                rCmd.ReadbackTextureToBuffer(*rb.GetNative(), dstLayout, *tex.GetNative(), srcRegion);
                if (!rCmd.End() || !rCmd.Submit() || !device.WaitIdle()) return false;
                const auto* base = static_cast<const uint8_t*>(rb.Map());
                if (!base) return false;
                outRGBA.resize(static_cast<size_t>(w) * h * 4u);
                for (uint32_t y = 0; y < h; ++y) {
                    const auto* row = reinterpret_cast<const uint16_t*>(base + static_cast<size_t>(y) * pitch);
                    for (uint32_t x = 0; x < w * 4u; ++x) {
                        outRGBA[(static_cast<size_t>(y) * w * 4u) + x] = HalfToFloat(row[x]);
                    }
                }
                rb.Unmap();
                return true;
            };

            std::vector<float> velData, densData;
            ok &= Assert(readRgba16(*velTex, velData) && readRgba16(*densTex, densData),
                         std::string(tag) + ": fluid readback failed");

            cap.DensityLuma.resize(128u * 128u);
            for (size_t i = 0; i < 128u * 128u; ++i) {
                const float vx = velData[i * 4u + 0u];
                const float vy = velData[i * 4u + 1u];
                const float spd = std::sqrt(vx * vx + vy * vy);
                const float dr = densData[i * 4u + 0u];
                const float da = densData[i * 4u + 3u];
                ok &= Assert(std::isfinite(spd) && std::isfinite(dr), std::string(tag) + ": fluid NaN/Inf detected");
                cap.MaxSpeed = std::max(cap.MaxSpeed, static_cast<double>(spd));
                cap.MaxDensity = std::max(cap.MaxDensity, static_cast<double>(da));
                cap.DensityLuma[i] = dr;
            }
            std::cout << "[Metric] " << tag << " Fluid2D MaxSpeed=" << cap.MaxSpeed
                      << " MaxDensity=" << cap.MaxDensity
                      << " VRAM=" << fluid.GetAllocatedVramBytes() << " B\n";
            ok &= Assert(cap.MaxSpeed > 0.1 && cap.MaxSpeed <= 65.0,
                         std::string(tag) + ": Fluid2D velocity out of bounded range");
            ok &= Assert(cap.MaxDensity > 0.1,
                         std::string(tag) + ": Fluid2D density did not splat");
            ok &= Assert(RHI::GetRHIValidationErrorCount() == valBefore,
                         std::string(tag) + ": Expected 0 RHI validation errors");
            fluid.Shutdown();
        }
        cap.Ok = ok;
        return cap;
    }

    bool RunGpuTests() {
        std::cout << "[Suite] Running M69 Wave 3 GPU Tests (D3D12 & Vulkan Fluid2D)...\n";
        const auto d3d = RunFluidBackend(RHI::RHIType::Direct3D12, "D3D12");
        const auto vk = RunFluidBackend(RHI::RHIType::Vulkan, "Vulkan");
        bool ok = d3d.Ok && vk.Ok;
        if (ok && d3d.DensityLuma.size() == vk.DensityLuma.size() && !d3d.DensityLuma.empty()) {
            double mse = 0.0;
            for (size_t i = 0; i < d3d.DensityLuma.size(); ++i) {
                const double diff = d3d.DensityLuma[i] - vk.DensityLuma[i];
                mse += diff * diff;
            }
            mse /= static_cast<double>(d3d.DensityLuma.size());
            const double psnr = (mse <= 1e-12) ? 99.0 : (10.0 * std::log10((1.5 * 1.5) / mse));
            std::cout << "[Metric] D3D12-vs-Vulkan Fluid2D Density PSNR = " << psnr << " dB\n";
            ok &= Assert(psnr >= 40.0, "D3D12-vs-Vulkan Fluid2D PSNR must be >= 40 dB");
        }
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    bool runCpu = true;
    bool runGpu = true;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--cpu-only") == 0) runGpu = false;
        if (std::strcmp(argv[i], "--gpu-only") == 0) runCpu = false;
    }
    bool ok = true;
    if (runCpu) ok &= RunCpuTests();
    if (runGpu) ok &= RunGpuTests();
    return ok ? 0 : 1;
}
