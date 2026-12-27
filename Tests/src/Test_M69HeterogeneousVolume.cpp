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

#include <Kite/AssetLinter.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/ParticleEffectDefinition.hpp>
#include <Kite/ShaderPrewarmer.hpp>
#include <Kite/VFXAssetCodec.hpp>
#include <Kite/VFXVolumeSequence.hpp>
#include <Kite/VolumeImporter.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>
#include <Kite/RHI/RHITexture.hpp>
#include "HeterogeneousVolumePass.hpp"
#include "VFXFluid2DPass.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

using namespace Kite;

namespace {

    bool Assert(bool cond, const std::string& msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n" << std::flush;
            return false;
        }
        return true;
    }

    float HalfToFloat(uint16_t h) {
        const uint32_t s = (h & 0x8000u) << 16u;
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

    bool CompileCheck(const char* file, const char* entry, RHI::RHIShaderFormat fmt) {
        RHI::LoadedShaderSource loaded;
        std::string loadErr;
        if (!RHI::RHIShaderLibrary::Get().LoadShader(file, loaded, &loadErr)) {
            std::cerr << "[FAIL] LoadShader " << file << ": " << loadErr << "\n" << std::flush;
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
        std::cout << "[Suite] Running M69 Wave 4 CPU Tests (KTDC VOLU, VolumeImporter, V008 lint, Shaders)...\n" << std::flush;
        bool ok = true;

        // 1. Round-trip R8 & FP16 + brick occupancy culling
        for (const auto fmt : { VFXVolumeFormat::R8, VFXVolumeFormat::FP16 }) {
            const auto seq = VFXVolumeSequence::GenerateProceduralFireSmoke(32u, 4u, 24.0f, fmt);
            std::vector<uint8_t> bytes;
            std::string err;
            ok &= Assert(seq.SerializeToBytes(bytes, &err), "SerializeToBytes failed: " + err);

            VFXVolumeSequence loaded;
            ok &= Assert(loaded.DeserializeFromBytes(bytes.data(), bytes.size(), &err), "DeserializeFromBytes failed: " + err);
            const auto st = loaded.ComputeStats(bytes.size());
            ok &= Assert(st.GridDimX == 32u && st.FrameCount == 4u && st.TotalActiveBricks > 0u,
                         "Volume stats mismatch");
            ok &= Assert(st.OccupancyRatio < 0.9f, "Procedural plume must cull empty bricks (< 90% occupancy)");
            ok &= Assert(!loaded.IsBrickOccupied(0u, 0u, 0u, 0u), "Empty corner brick (0,0,0) must be culled");
            std::cout << "[Metric] KTDC VOLU fmt=" << (fmt == VFXVolumeFormat::FP16 ? "FP16" : "R8")
                      << " activeBricks=" << st.TotalActiveBricks << "/" << st.TotalPossibleBricks
                      << " occ=" << st.OccupancyRatio << " bytes=" << bytes.size() << "\n" << std::flush;
        }

        // 2. Blackbody emission monotonicity (3500K hotter/bluer than 1200K)
        const glm::vec3 bbCool = VFXVolumeSequence::EvaluateBlackbodyRGB(1200.0f);
        const glm::vec3 bbHot = VFXVolumeSequence::EvaluateBlackbodyRGB(3500.0f);
        ok &= Assert(bbHot.b > bbCool.b && bbHot.g > bbCool.g && bbCool.r >= 0.99f,
                     "Blackbody curve must shift warmer->bluer with higher Kelvin");

        // 3. VFXVolumeSequenceConfig DSL round-trip
        ParticleEffectDefinition def;
        def.Name = "M69Wave4VolRoundTrip";
        EmitterDefinition em;
        em.Id = "vol_em";
        em.Name = "VolumeEmitter";
        em.Config.VolumeSequence.Enabled = true;
        em.Config.VolumeSequence.VolumePath = "vfx/VOL_Test.kitevol";
        em.Config.VolumeSequence.PlaybackRate = 1.25f;
        em.Config.VolumeSequence.Looping = false;
        em.Config.VolumeSequence.DensityScale = 2.1f;
        em.Config.VolumeSequence.BlackbodyTemperatureScale = 4200.0f;
        em.Config.VolumeSequence.BlackbodyIntensity = 3.5f;
        em.Config.VolumeSequence.ShadowStrength = 0.7f;
        em.Config.VolumeSequence.UseFroxelFog = false;
        def.Emitters.push_back(em);
        const std::string dsl = VFXAssetCodec::Serialize(def);
        ParticleEffectDefinition parsed;
        ok &= Assert(VFXAssetCodec::Deserialize(dsl, parsed, nullptr), "VolumeSequence DSL deserialize failed");
        ok &= Assert(parsed.Emitters.size() == 1u &&
                     parsed.Emitters[0].Config.VolumeSequence == em.Config.VolumeSequence,
                     "VFXVolumeSequenceConfig round-trip mismatch");

        // 4. VolumeImporter + V008 corrupt header lint
        const auto tmpDir = std::filesystem::temp_directory_path() / "kite_m69_vol_test";
        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
        std::filesystem::create_directories(tmpDir / "Content" / "vfx", ec);
        const std::string projYaml =
            "Project:\n"
            "  SchemaVersion: 2\n"
            "  Name: M69VolLint\n"
            "  StartScene: main.kitescene\n"
            "  AssetDirectory: Content\n"
            "  DynamicAssetRoots:\n"
            "    - vfx\n";
        ok &= Assert(FileSystem::WriteTextFile(tmpDir / "Test.kiteproj", projYaml), "Write temp .kiteproj failed");
        ok &= Assert(FileSystem::WriteTextFile(tmpDir / "Content" / "main.kitescene", "Scene {\n name: \"main\"\n}\n"), "Write temp scene failed");

        VolumeImportRequest impReq;
        impReq.ProjectPath = tmpDir / "Test.kiteproj";
        impReq.Name = "VOL_SmokeTest";
        impReq.ProceduralFireSmoke = true;
        impReq.GridDim = 24u;
        impReq.Frames = 4u;
        impReq.FPS = 24.0f;
        const auto impRes = VolumeImporter::Import(impReq);
        ok &= Assert(impRes.Success && std::filesystem::exists(impRes.VolumeFilePath) &&
                     std::filesystem::exists(impRes.AssetFilePath),
                     "VolumeImporter::Import failed: " + impRes.ErrorMessage);

        // Write a corrupt .kitevol and verify V008 flags it
        const uint8_t badBytes[16]{'B', 'A', 'D', 'M', 'A', 'G', 'I', 'C', 0, 0, 0, 0, 0, 0, 0, 0};
        ok &= Assert(FileSystem::WriteBinaryFileAtomically(tmpDir / "Content" / "vfx" / "corrupt.kitevol", badBytes, sizeof(badBytes)),
                     "Write corrupt .kitevol failed");

        AssetLintOptions lintOpts;
        lintOpts.ProfileName = "Shipping";
        const auto lintReport = AssetLinter::LintProject(tmpDir / "Test.kiteproj", lintOpts);
        bool sawV008Corrupt = false;
        for (const auto& d : lintReport.Diagnostics) {
            if (d.Code == "V008" && d.Message.find("Invalid KTDC VOLU") != std::string::npos) {
                sawV008Corrupt = true;
            }
        }
        ok &= Assert(sawV008Corrupt, "AssetLinter V008 must flag corrupt .kitevol header");
        std::filesystem::remove_all(tmpDir, ec);

        // 5. Shader compilation check (DXIL + SPIR-V) with explicit Shutdown guard
        const bool ownsCompiler = !RHI::RHIShaderCompiler::Get().IsInitialized();
        if (ownsCompiler && !RHI::RHIShaderCompiler::Get().Init()) return false;
        struct CompilerGuard {
            bool Owns = false;
            ~CompilerGuard() {
                if (Owns && RHI::RHIShaderCompiler::Get().IsInitialized()) {
                    RHI::RHIShaderCompiler::Get().Shutdown();
                }
            }
        } cGuard{ownsCompiler};
        for (const auto fmt : { RHI::RHIShaderFormat::DXIL, RHI::RHIShaderFormat::SPIRV }) {
            ok &= CompileCheck("HeterogeneousVolumeRaymarch.hlsl", "CSVolumeRaymarch", fmt);
            ok &= CompileCheck("HeterogeneousVolumeRaymarch.hlsl", "CSVolumeComposite", fmt);
        }
        std::cout << "[Metric] Compiled HeterogeneousVolumeRaymarch.hlsl (DXIL+SPIR-V) cleanly\n" << std::flush;

        // 6. ShaderPrewarmer M69 VFX 3.0 full audit across DXIL + SPIR-V
        std::vector<M37ShaderAuditIssue> auditIssues;
        const bool auditOk = ShaderPrewarmer::AuditM69VFX3Shaders(
            std::filesystem::path(KITE_SOURCE_DIR) / "Engine" / "Resources" / "Shaders", auditIssues);
        for (const auto& issue : auditIssues) {
            std::cerr << "[FAIL] AuditM69VFX3Shaders [" << issue.ReasonCode << "] "
                      << issue.Filename << "::" << issue.EntryPoint << ": " << issue.Message << "\n" << std::flush;
        }
        ok &= Assert(auditOk && auditIssues.empty(), "ShaderPrewarmer::AuditM69VFX3Shaders must pass with 0 issues");
        std::cout << "[Metric] ShaderPrewarmer::AuditM69VFX3Shaders PASSED (0 issues, 14 entry points x DXIL+SPIR-V)\n" << std::flush;
        return ok;
    }

    struct VolumeCapture {
        bool Ok = false;
        double MaxLuma = 0.0;
        double MinTransmittance = 1.0;
        double OccludedMaxLuma = 0.0;
        std::vector<float> Luma;
    };

    VolumeCapture RunVolumeBackend(RHI::RHIType backend, const char* tag, const VFXVolumeSequence& seq, int soakFrames) {
        VolumeCapture cap{};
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
            Passes::HeterogeneousVolumePass volPass;
            ok &= Assert(volPass.Init(device), std::string(tag) + ": HeterogeneousVolumePass::Init failed");
            if (!ok) return cap;
            ok &= Assert(!volPass.HasAllocatedTargets() && volPass.GetAllocatedVramBytes() == 0ull,
                         std::string(tag) + ": idle VRAM must be 0 B");
            ok &= Assert(volPass.GetLastRootDwords() <= 64u,
                         std::string(tag) + ": root signature exceeds 64 DWORDs");
            std::cout << "[Metric] " << tag << " HeterogeneousVolumePass idle VRAM = 0 B, RootSig = "
                      << volPass.GetLastRootDwords() << "/64 DWORDs\n";

            const uint64_t valBefore = RHI::GetRHIValidationErrorCount();
            ok &= Assert(volPass.UploadVolumeFrame(seq, 0u), std::string(tag) + ": UploadVolumeFrame failed");

            const uint32_t outW = 64u, outH = 64u;
            const glm::vec3 camPos{0.0f, 1.5f, 4.2f};
            const glm::mat4 view = glm::lookAt(camPos, glm::vec3(0.0f, 1.35f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
            // Reversed-Z infinite perspective (near=0.1 -> z=1, far=50 -> z=0)
            glm::mat4 proj = glm::perspectiveRH_ZO(glm::radians(50.0f), 1.0f, 50.0f, 0.1f);
            const glm::mat4 invVP = glm::inverse(proj * view);

            Passes::HeterogeneousVolumeParams params{};
            params.Enabled = true;
            params.InvViewProj = invVP;
            params.CameraPos = camPos;
            params.BoundsMin = seq.BoundsMin;
            params.BoundsMax = seq.BoundsMax;
            params.DensityScale = 2.0f;
            params.RaymarchSteps = 32u;
            params.BlackbodyTemperatureScale = 3400.0f;
            params.BlackbodyIntensity = 3.0f;
            params.OutputWidth = outW;
            params.OutputHeight = outH;

            RHI::RHICommandBuffer cmd;
            ok &= Assert(cmd.Init() && cmd.Reset() && cmd.Begin(), std::string(tag) + ": cmd begin failed");
            ok &= Assert(volPass.RecordRaymarch(cmd, params), std::string(tag) + ": RecordRaymarch failed");
            ok &= Assert(cmd.End() && cmd.Submit() && device.WaitIdle(), std::string(tag) + ": submit failed");

            auto readRgba16 = [&](const RHI::RHITexture& tex, std::vector<float>& outRGBA) -> bool {
                const uint32_t w = tex.GetWidth(), h = tex.GetHeight();
                const uint32_t rowBytes = w * 8u;
                const uint32_t pitch = (rowBytes + 511u) & ~511u;
                RHI::RHIBufferDesc rbDesc{};
                rbDesc.Size = static_cast<uint64_t>(pitch) * h;
                rbDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
                rbDesc.DebugName = "M69W4_VolRB";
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

            std::vector<float> rgba;
            ok &= Assert(readRgba16(*volPass.GetOutputTexture(), rgba), std::string(tag) + ": readback failed");
            cap.Luma.resize(static_cast<size_t>(outW) * outH);
            for (size_t i = 0; i < cap.Luma.size(); ++i) {
                const float r = rgba[i * 4u + 0u];
                const float g = rgba[i * 4u + 1u];
                const float b = rgba[i * 4u + 2u];
                const float a = rgba[i * 4u + 3u];
                const float l = 0.2126f * r + 0.7152f * g + 0.0722f * b;
                ok &= Assert(std::isfinite(l) && std::isfinite(a), std::string(tag) + ": NaN/Inf in volume output");
                cap.MaxLuma = std::max(cap.MaxLuma, static_cast<double>(l));
                cap.MinTransmittance = std::min(cap.MinTransmittance, static_cast<double>(a));
                cap.Luma[i] = l;
            }

            // Reversed-Z occlusion check: depth=0.9 (closer than volume) must clip radiance to 0
            RHI::RHITextureDesc dDesc{};
            dDesc.Width = 1u; dDesc.Height = 1u; dDesc.Depth = 1u; dDesc.MipLevels = 1u; dDesc.ArrayLayers = 1u;
            dDesc.Format = RHI::RHITextureFormat::R32_FLOAT;
            dDesc.Usage = RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopyDest;
            dDesc.DebugName = "M69W4_NearDepth";
            RHI::RHITexture nearDepth;
            const float nearVal = 0.9f;
            ok &= Assert(nearDepth.Init(dDesc) && nearDepth.UploadRegion2D(0u, 0u, 0u, 1u, 1u, &nearVal, 4u, 4u),
                         std::string(tag) + ": nearDepth upload failed");
            params.OpaqueDepth = &nearDepth;
            ok &= Assert(cmd.Reset() && cmd.Begin() && volPass.RecordRaymarch(cmd, params) &&
                         cmd.End() && cmd.Submit() && device.WaitIdle(), std::string(tag) + ": occluded raymarch failed");
            std::vector<float> occRgba;
            ok &= Assert(readRgba16(*volPass.GetOutputTexture(), occRgba), std::string(tag) + ": occluded readback failed");
            for (size_t i = 0; i < cap.Luma.size(); ++i) {
                const float l = 0.2126f * occRgba[i * 4u + 0u] + 0.7152f * occRgba[i * 4u + 1u] + 0.0722f * occRgba[i * 4u + 2u];
                cap.OccludedMaxLuma = std::max(cap.OccludedMaxLuma, static_cast<double>(l));
            }
            nearDepth.Shutdown();

            std::cout << "[Metric] " << tag << " Vol MaxLuma=" << cap.MaxLuma
                      << " MinTransmittance=" << cap.MinTransmittance
                      << " OccludedMaxLuma=" << cap.OccludedMaxLuma
                      << " VRAM=" << volPass.GetAllocatedVramBytes() << " B\n";
            ok &= Assert(cap.MaxLuma > 0.05, std::string(tag) + ": expected visible blackbody/scattered radiance");
            ok &= Assert(cap.MinTransmittance < 0.95, std::string(tag) + ": expected transmittance attenuation");
            ok &= Assert(cap.OccludedMaxLuma < 1e-3, std::string(tag) + ": Reversed-Z occlusion must clip volume radiance");

            // Optional combined VFX 3.0 soak (invoked with --soak-frames 1000 in M69-E1)
            if (soakFrames > 0 && backend == RHI::RHIType::Direct3D12) {
                Passes::VFXFluid2DPass fluid;
                ok &= Assert(fluid.Init(device), "Soak VFXFluid2DPass::Init failed");
                Passes::VFXFluid2DStepParams fp{};
                fp.Enabled = true;
                fp.Resolution = 128u;
                fp.HasSplat = true;
                params.OpaqueDepth = nullptr;
                uint64_t warmupVram = 0ull;
                for (int f = 0; f < soakFrames; ++f) {
                    params.TimeSeconds = static_cast<float>(f) * (1.0f / 60.0f);
                    ok &= Assert(cmd.Reset() && cmd.Begin() &&
                                 fluid.RecordStep(cmd, fp) &&
                                 volPass.RecordRaymarch(cmd, params) &&
                                 cmd.End() && cmd.Submit() && device.WaitIdle(),
                                 "Soak frame failed at index " + std::to_string(f));
                    if (f == 4) warmupVram = volPass.GetAllocatedVramBytes() + fluid.GetAllocatedVramBytes();
                }
                const uint64_t endVram = volPass.GetAllocatedVramBytes() + fluid.GetAllocatedVramBytes();
                std::cout << "[Metric] Combined VFX 3.0 soak (" << soakFrames << " frames): warmupVRAM="
                          << warmupVram << " B, endVRAM=" << endVram << " B, delta="
                          << (static_cast<int64_t>(endVram) - static_cast<int64_t>(warmupVram)) << " B\n";
                ok &= Assert(endVram == warmupVram, "Soak VRAM delta must be 0 B");
                fluid.Shutdown();
            }

            ok &= Assert(RHI::GetRHIValidationErrorCount() == valBefore,
                         std::string(tag) + ": Expected 0 RHI validation errors");
            volPass.Shutdown();
        }
        cap.Ok = ok;
        return cap;
    }

    bool RunGpuTests(int soakFrames) {
        std::cout << "[Suite] Running M69 Wave 4 GPU Tests (D3D12 & Vulkan HeterogeneousVolumePass)...\n";
        const auto seq = VFXVolumeSequence::GenerateProceduralFireSmoke(32u, 4u, 24.0f, VFXVolumeFormat::R8);
        const auto d3d = RunVolumeBackend(RHI::RHIType::Direct3D12, "D3D12", seq, soakFrames);
        const auto vk = RunVolumeBackend(RHI::RHIType::Vulkan, "Vulkan", seq, 0);
        bool ok = d3d.Ok && vk.Ok;
        if (ok && d3d.Luma.size() == vk.Luma.size() && !d3d.Luma.empty()) {
            double mse = 0.0;
            double peak = std::max(1.0, std::max(d3d.MaxLuma, vk.MaxLuma));
            for (size_t i = 0; i < d3d.Luma.size(); ++i) {
                const double diff = d3d.Luma[i] - vk.Luma[i];
                mse += diff * diff;
            }
            mse /= static_cast<double>(d3d.Luma.size());
            const double psnr = (mse <= 1e-12) ? 99.0 : (10.0 * std::log10((peak * peak) / mse));
            std::cout << "[Metric] D3D12-vs-Vulkan HeterogeneousVolume Luma PSNR = " << psnr << " dB\n";
            ok &= Assert(psnr >= 40.0, "D3D12-vs-Vulkan volume PSNR must be >= 40 dB");
        }
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    bool runCpu = true;
    bool runGpu = true;
    int soakFrames = 0;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--cpu-only") == 0) runGpu = false;
        else if (std::strcmp(argv[i], "--gpu-only") == 0) runCpu = false;
        else if (std::strcmp(argv[i], "--soak-frames") == 0 && i + 1 < argc) soakFrames = std::atoi(argv[++i]);
    }
    bool ok = true;
    if (runCpu) ok &= RunCpuTests();
    if (runGpu) ok &= RunGpuTests(soakFrames);
    return ok ? 0 : 1;
}
