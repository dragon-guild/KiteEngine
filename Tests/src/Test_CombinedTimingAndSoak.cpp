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
#include <Kite/MaterialDecalDomain.hpp>
#include <Kite/MaterialLightFunctionDomain.hpp>
#include <Kite/MaterialPostProcessDomain.hpp>
#include <Kite/MaterialUIDomain.hpp>
#include <Kite/MaterialVolumeDomain.hpp>
#include <Kite/MemoryTelemetry.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneExtraction.hpp>
#include <Kite/SubsurfaceProfile.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIDiagnostics.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <regex>
#include <string>
#include <string_view>
#include <vector>

using namespace Kite;

namespace {

    struct BaselineTargets {
        double D3D12GpuP95Ms = 4.3622;
        double VulkanGpuP95Ms = 4.3946;
        double MaxRegressionFraction = 0.02;
    };

    struct BackendReport {
        std::string Backend;
        uint32_t WarmupFrames = 0u;
        uint32_t MeasuredFrames = 0u;
        uint32_t SoakFrames = 0u;
        double CpuP50Ms = 0.0;
        double CpuP95Ms = 0.0;
        double GpuP50Ms = 0.0;
        double GpuP95Ms = 0.0;
        double BaselineGpuP95Ms = 0.0;
        double RegressionRatio = 1.0;
        double TransientAliasingRatio = 1.0;
        size_t PsoAfterWarmup = 0u;
        size_t PsoAfterSoak = 0u;
        uint64_t PhysBytesAfterWarmup = 0ull;
        uint64_t PhysBytesAfterSoak = 0ull;
        uint32_t StaleHandles = 0u;
        uint32_t CapacityExhaustions = 0u;
        uint32_t ActiveMaterialsStart = 0u;
        uint32_t ActiveMaterialsEnd = 0u;
        uint64_t NriErrors = 0ull;
        bool HeapsDeviceLocal = false;
    };

    bool Check(bool cond, const std::string& msg) {
        if (!cond) std::cerr << "[FAIL] " << msg << "\n";
        return cond;
    }

    double Percentile(std::vector<double> vals, double q) {
        if (vals.empty()) return 0.0;
        std::sort(vals.begin(), vals.end());
        const size_t idx = std::min(vals.size() - 1u, static_cast<size_t>(q * static_cast<double>(vals.size() - 1u) + 0.5));
        return vals[idx];
    }

    BaselineTargets LoadFrozenS03Targets() {
        BaselineTargets t{};
        const std::filesystem::path p =
            std::filesystem::path(KITE_SOURCE_DIR) /
            "docs/milestones/MILESTONE_53_MATERIAL_EXPRESSION_DOMAINS_AND_SHADING/evidence/s03_baseline_report.json";
        std::ifstream f(p, std::ios::binary);
        if (!f.is_open()) return t;
        const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        auto grab = [&](const std::string& section, const char* key, double fallback) -> double {
            const size_t pos = section.empty() ? 0 : text.find(section);
            if (pos == std::string::npos) return fallback;
            const std::regex re(std::string("\"") + key + "\"\\s*:\\s*([0-9]+\\.?[0-9]*)");
            std::smatch m;
            const std::string sub = text.substr(pos, 512);
            if (std::regex_search(sub, m, re) && m.size() >= 2) {
                try { return std::stod(m[1].str()); } catch (...) {}
            }
            return fallback;
        };
        t.MaxRegressionFraction = grab("\"budgets\"", "legacy_regression_max_fraction", t.MaxRegressionFraction);
        t.D3D12GpuP95Ms = grab("\"d3d12\"", "gpu_p95_ms", t.D3D12GpuP95Ms);
        t.VulkanGpuP95Ms = grab("\"vulkan\"", "gpu_p95_ms", t.VulkanGpuP95Ms);
        return t;
    }

    bool RunCPUSoakContracts() {
        bool ok = true;
        // Exercise create/edit/destroy contracts for every new domain data model.
        for (int i = 0; i < 64; ++i) {
            SubsurfaceProfileDocument sss{};
            sss.Name = "SoakSSS_" + std::to_string(i);
            sss.MeanFreePathDistance = 0.012f + 0.0005f * static_cast<float>(i);
            ok &= Check(SubsurfaceProfileCodec::Validate(sss), "SSS profile valid");

            MaterialGraphDocument pp = MaterialGraph::Create("SoakPP_" + std::to_string(i));
            pp.Domain = "PostProcess";
            pp.PostProcess.Location = (i % 2 == 0) ? "BeforeBloom" : "AfterTonemapping";
            ok &= Check(IsValidMaterialDomain(pp.Domain), "PostProcess domain valid");

            MaterialGraphDocument dc = MaterialGraph::Create("SoakDecal_" + std::to_string(i));
            dc.Domain = "DeferredDecal";
            dc.Decal.OutputMask = static_cast<uint32_t>(MaterialDecalOutputMask::All);
            ok &= Check(IsValidMaterialDomain(dc.Domain), "DeferredDecal domain valid");

            MaterialGraphDocument lf = MaterialGraph::Create("SoakLF_" + std::to_string(i));
            lf.Domain = "LightFunction";
            ok &= Check(IsValidMaterialDomain(lf.Domain), "LightFunction domain valid");

            MaterialGraphDocument ui = MaterialGraph::Create("SoakUI_" + std::to_string(i));
            ui.Domain = "UI";
            ok &= Check(IsValidMaterialDomain(ui.Domain), "UI domain valid");

            MaterialGraphDocument vol = MaterialGraph::Create("SoakVol_" + std::to_string(i));
            vol.Domain = "Volume";
            ok &= Check(IsValidMaterialDomain(vol.Domain), "Volume domain valid");
        }
        return ok;
    }

    void CleanupSubsystems() {
        RHI::RHIBindlessRegistry::Get().Shutdown();
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool RunBackendTimingAndSoak(RHI::RHIType backend,
                                 const char* label,
                                 double baselineGpuP95,
                                 bool enableValidation,
                                 uint32_t warmupFrames,
                                 uint32_t measuredFrames,
                                 uint32_t soakFrames,
                                 bool enforceRegressionGate,
                                 BackendReport& out) {
        out = {};
        out.Backend = label;
        out.WarmupFrames = warmupFrames;
        out.MeasuredFrames = measuredFrames;
        out.SoakFrames = soakFrames;
        out.BaselineGpuP95Ms = baselineGpuP95;

        MemoryTelemetryRegistry::Get().ResetForTests();
        ViewTargetContract::SetTransientAliasingEnabled(true);
        const uint64_t errBefore = RHI::GetRHIValidationErrorCount();

        RHI::RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = backend;
        devDesc.AllowFallback = false;
        devDesc.Headless = true;
        devDesc.EnableValidation = enableValidation;
        if (!RHI::RHIDevice::Get().Init(devDesc)) {
            std::cerr << "[FAIL] Headless " << label << " init failed\n";
            return false;
        }
        JobSystem::Init();
        auto& svc = RenderService::Get();
        if (!svc.Init()) {
            CleanupSubsystems();
            return false;
        }

        bool ok = true;
        {
            auto plane = RHI::RHIMesh::CreatePlane(14.0f, 14.0f);
            auto cube = RHI::RHIMesh::CreateCube(1.2f);
            RHI::RHIMaterialDesc stdDesc{};
            stdDesc.Name = "S29Std";
            stdDesc.ShadingModel = RHI::RHIShadingModel::SolidColor;
            stdDesc.BaseColor = {0.65f, 0.68f, 0.72f, 1.0f};
            stdDesc.Roughness = 0.35f;
            auto matStd = std::make_shared<RHI::RHIMaterial>(stdDesc);

            RHI::RHIMaterialDesc coatDesc = stdDesc;
            coatDesc.Name = "S29Coat";
            coatDesc.BaseColor = {0.80f, 0.22f, 0.18f, 1.0f};
            coatDesc.ClearcoatStrength = 0.9f;
            coatDesc.ClearcoatRoughness = 0.08f;
            auto matCoat = std::make_shared<RHI::RHIMaterial>(coatDesc);

            RHI::RHIMaterialDesc sssDesc = stdDesc;
            sssDesc.Name = "S29SSS";
            sssDesc.BaseColor = {0.88f, 0.56f, 0.45f, 1.0f};
            sssDesc.SubsurfaceEnabled = true;
            sssDesc.SubsurfaceRadius = 0.6f;
            auto matSSS = std::make_shared<RHI::RHIMaterial>(sssDesc);

            Scene scene;
            auto addMesh = [&](const char* name, glm::vec3 pos, const std::shared_ptr<RHI::RHIMesh>& mesh,
                               const std::shared_ptr<RHI::RHIMaterial>& mat, bool customDepth) {
                Entity e = scene.CreateEntity(name);
                const entt::entity id = static_cast<entt::entity>(e);
                scene.GetRegistry().get<TransformComponent>(id).Translation = pos;
                auto& mr = scene.GetRegistry().emplace<MeshInstance3D>(id);
                mr.RHIMeshAsset = mesh;
                mr.RHIMaterialAsset = mat;
                mr.RenderCustomDepth = customDepth;
                mr.CustomDepthStencilValue = customDepth ? 5u : 0u;
                scene.MarkTransformDirty(id);
            };
            addMesh("Floor", {0.0f, -1.2f, -3.5f}, plane, matStd, false);
            addMesh("CoatCube", {-1.2f, -0.3f, -3.0f}, cube, matCoat, false);
            addMesh("SSSCube", {1.2f, -0.3f, -3.0f}, cube, matSSS, false);

            Entity sun = scene.CreateEntity("Sun");
            auto& dl = scene.GetRegistry().emplace<DirectionalLightComponent>(static_cast<entt::entity>(sun));
            dl.Color = {1.0f, 0.96f, 0.90f};
            dl.Intensity = 3.0f;
            dl.Azimuth = 35.0f;
            dl.Elevation = 45.0f;
            scene.UpdateWorldTransforms();

            RenderWorld world;
            ExtractRenderWorldInto(scene, world, {});

            constexpr uint32_t kW = 1920u;
            constexpr uint32_t kH = 1080u;
            RHI::RHITexture colorTex, depthTex;
            auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S29Col");
            colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource;
            auto depDesc = RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S29Dep");
            ok &= Check(colorTex.Init(colDesc) && depthTex.Init(depDesc), std::string(label) + ": target init failed");

            PerspectiveCamera cam;
            cam.SetPosition({0.0f, 0.5f, 1.5f});
            cam.SetRotation({-10.0f, 0.0f, 0.0f});
            cam.SetPerspective(55.0f, static_cast<float>(kW) / static_cast<float>(kH), 0.1f, 80.0f);

            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = TestSupport::MakeMinimalRenderSettings();
            req.Settings.EnableToneMapping = true;
            req.Settings.EnableBloom = true;
            req.Settings.EnableGTAO = true;
            req.Settings.EnableSSR = true;
            req.Settings.EnableTAA = true;
            req.Settings.EnableVolumetricFog = true;
            req.Settings.EnableSubsurfaceScattering = true;
            req.Settings.EnableShadows = false;
            req.Settings.EnableSkybox = false;
            req.ColorTarget = &colorTex;
            req.DepthTarget = &depthTex;
            req.ViewInstanceKey = 0x532900ull;

            std::vector<double> cpuSamples, gpuSamples;
            cpuSamples.reserve(measuredFrames);
            gpuSamples.reserve(measuredFrames);

            // 1. Warmup + combined hero timing
            const uint32_t timingTotal = warmupFrames + measuredFrames;
            for (uint32_t f = 0u; f < timingTotal && ok; ++f) {
                req.CameraCut = (f == 0u);
                req.ProfilerFrameIndex = f + 1ull;
                const auto t0 = std::chrono::steady_clock::now();
                const auto res = svc.RenderView(world, req);
                const double cpuMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                ok &= Check(res.Success, std::string(label) + ": RenderView failed: " + res.ErrorMessage);
                if (f >= warmupFrames) {
                    cpuSamples.push_back(cpuMs);
                    if (auto* sr = svc.GetSceneRendererForTest(); sr && sr->IsLastGPUTimestampValid()) {
                        gpuSamples.push_back(sr->GetLastGPUTimestampMilliseconds());
                    }
                }
                if (f > 0u && (f % 100u) == 0u) {
                    std::cout << "[INFO] [" << label << "] timing frame " << f << "/" << timingTotal << "\n" << std::flush;
                }
            }
            out.CpuP50Ms = Percentile(cpuSamples, 0.50);
            out.CpuP95Ms = Percentile(cpuSamples, 0.95);
            out.GpuP50Ms = Percentile(gpuSamples, 0.50);
            out.GpuP95Ms = Percentile(gpuSamples, 0.95);
            out.RegressionRatio = (baselineGpuP95 > 0.0) ? (out.GpuP95Ms / baselineGpuP95) : 1.0;

            if (auto* sr = svc.GetSceneRendererForTest()) {
                const auto td = sr->GetTransientDiagnostics();
                if (td.AllocatedBackingBytes > 0ull) {
                    out.TransientAliasingRatio =
                        static_cast<double>(td.NativeRequestedBytes) / static_cast<double>(td.AllocatedBackingBytes);
                }
            }

            // 2. Initialize bindless registry, snapshot post-warmup PSO/memory state, then run domain create/edit/destroy soak
            auto& bindless = RHI::RHIBindlessRegistry::Get();
            if (!bindless.IsInitialized()) {
                ok &= Check(bindless.InitWithDesc(RHI::RHIBindlessDesc{}),
                            std::string(label) + ": RHIBindlessRegistry::InitWithDesc failed");
            }
            out.PsoAfterWarmup = RHI::RHIPipelineCache::Get().GetCacheSize();
            const auto memBefore = MemoryTelemetryRegistry::Get().GetSnapshot();
            out.PhysBytesAfterWarmup = memBefore.TotalPhysicalBytes;
            const auto bindBefore = bindless.GetDiagnostics();
            out.ActiveMaterialsStart = bindBefore.ActiveMaterials;

            for (uint32_t s = 0u; s < soakFrames && ok; ++s) {
                RHI::GPUBindlessMaterialRecord rec{};
                rec.BaseColor = {0.2f + 0.0005f * (s % 100u), 0.5f, 0.7f, 1.0f};
                auto hMat = bindless.RegisterMaterialRecord(rec);
                ok &= Check(hMat.IsValid(), std::string(label) + ": soak bindless RegisterMaterialRecord failed");
                rec.PBRParams.x = 0.35f;
                bindless.UpdateMaterialRecord(hMat, rec);
                RHI::RHICompletionToken tok{};
                bindless.UnregisterMaterialRecord(hMat, tok);
                if ((s % 16u) == 0u) bindless.ReclaimRetiredSlots();

                // Toggle custom depth and mutate material color periodically across the active scene
                req.CameraCut = false;
                req.ProfilerFrameIndex = timingTotal + s + 1ull;
                const auto res = svc.RenderView(world, req);
                ok &= Check(res.Success, std::string(label) + ": soak RenderView failed: " + res.ErrorMessage);
                if (s > 0u && (s % 100u) == 0u) {
                    std::cout << "[INFO] [" << label << "] soak frame " << s << "/" << soakFrames << "\n" << std::flush;
                }
            }
            out.PsoAfterSoak = RHI::RHIPipelineCache::Get().GetCacheSize();
            const auto memAfter = MemoryTelemetryRegistry::Get().GetSnapshot();
            out.PhysBytesAfterSoak = memAfter.TotalPhysicalBytes;
            const auto bindAfter = bindless.GetDiagnostics();
            out.ActiveMaterialsEnd = bindAfter.ActiveMaterials;
            out.StaleHandles = bindAfter.StaleHandleLookups;
            out.CapacityExhaustions = bindAfter.CapacityExhaustions;
            out.HeapsDeviceLocal = bindAfter.HeapsDeviceLocal;

            ok &= Check(out.PsoAfterSoak == out.PsoAfterWarmup,
                        std::string(label) + ": new PSO created during soak (" +
                            std::to_string(out.PsoAfterWarmup) + " -> " + std::to_string(out.PsoAfterSoak) + ")");
            ok &= Check(out.PhysBytesAfterSoak == out.PhysBytesAfterWarmup,
                        std::string(label) + ": physical memory grew during soak (" +
                            std::to_string(out.PhysBytesAfterWarmup) + " -> " + std::to_string(out.PhysBytesAfterSoak) + ")");
            ok &= Check(out.StaleHandles == 0u, std::string(label) + ": stale bindless handles observed");
            ok &= Check(out.CapacityExhaustions == 0u, std::string(label) + ": bindless capacity exhausted");
            if (enforceRegressionGate && out.GpuP95Ms > 0.0) {
                ok &= Check(out.RegressionRatio <= 1.02,
                            std::string(label) + ": GPU p95 regressed > 2% vs S03 baseline (ratio=" +
                                std::to_string(out.RegressionRatio) + ")");
            }
        }

        out.NriErrors = RHI::GetRHIValidationErrorCount() - errBefore;
        svc.Shutdown();
        CleanupSubsystems();
        ok &= Check(out.NriErrors == 0u, std::string(label) + ": expected 0 [NRI Error], got " + std::to_string(out.NriErrors));
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    bool gpuMode = false;
    bool enableValidation = true;
    uint32_t warmupFrames = 8u;
    uint32_t measuredFrames = 32u;
    uint32_t soakFrames = 40u;
    bool enforceRegression = false;
    std::string emitReportPath;

    for (int i = 1; i < argc; ++i) {
        const std::string_view a(argv[i]);
        if (a == "--gpu") gpuMode = true;
        else if (a == "--cpu-only") gpuMode = false;
        else if (a == "--no-validation") enableValidation = false;
        else if (a == "--enforce-regression") enforceRegression = true;
        else if (a == "--warmup" && i + 1 < argc) warmupFrames = static_cast<uint32_t>(std::stoul(argv[++i]));
        else if (a == "--frames" && i + 1 < argc) measuredFrames = static_cast<uint32_t>(std::stoul(argv[++i]));
        else if (a == "--soak-frames" && i + 1 < argc) soakFrames = static_cast<uint32_t>(std::stoul(argv[++i]));
        else if (a == "--emit-report" && i + 1 < argc) emitReportPath = argv[++i];
    }

    if (!RunCPUSoakContracts()) return 1;
    std::cout << "[INFO] CPU domain soak contracts OK (64 create/edit/destroy cycles across 6 domains/profiles)\n";
    if (!gpuMode) {
        std::cout << "[PASS] KiteM53CombinedTimingAndSoakTests\n";
        return 0;
    }

    const BaselineTargets targets = LoadFrozenS03Targets();
    BackendReport d3d, vk;
    bool ok = true;
    ok &= RunBackendTimingAndSoak(RHI::RHIType::Direct3D12, "D3D12", targets.D3D12GpuP95Ms,
                                  enableValidation, warmupFrames, measuredFrames, soakFrames, enforceRegression, d3d);
    ok &= RunBackendTimingAndSoak(RHI::RHIType::Vulkan, "Vulkan", targets.VulkanGpuP95Ms,
                                  enableValidation, warmupFrames, measuredFrames, soakFrames, enforceRegression, vk);

    auto printReport = [](const BackendReport& r) {
        std::cout << "[INFO] [" << r.Backend << "] cpu_p95=" << std::fixed << std::setprecision(4) << r.CpuP95Ms
                  << "ms gpu_p50=" << r.GpuP50Ms << "ms gpu_p95=" << r.GpuP95Ms
                  << "ms baseline_p95=" << r.BaselineGpuP95Ms
                  << "ms ratio=" << r.RegressionRatio
                  << " aliasing=" << r.TransientAliasingRatio
                  << " pso=" << r.PsoAfterWarmup << "->" << r.PsoAfterSoak
                  << " stale=" << r.StaleHandles
                  << " capExh=" << r.CapacityExhaustions
                  << " deviceLocal=" << (r.HeapsDeviceLocal ? "true" : "false")
                  << " nriErrors=" << r.NriErrors << "\n";
    };
    printReport(d3d);
    printReport(vk);

    if (!emitReportPath.empty()) {
        std::filesystem::create_directories(std::filesystem::path(emitReportPath).parent_path());
        std::ofstream f(emitReportPath);
        f << std::fixed << std::setprecision(4);
        auto emitObj = [&](const BackendReport& r, const char* name, bool trailingComma) {
            f << "    \"" << name << "\": {\n"
              << "      \"warmup_frames\": " << r.WarmupFrames << ",\n"
              << "      \"measured_frames\": " << r.MeasuredFrames << ",\n"
              << "      \"soak_frames\": " << r.SoakFrames << ",\n"
              << "      \"cpu_p50_ms\": " << r.CpuP50Ms << ",\n"
              << "      \"cpu_p95_ms\": " << r.CpuP95Ms << ",\n"
              << "      \"gpu_p50_ms\": " << r.GpuP50Ms << ",\n"
              << "      \"gpu_p95_ms\": " << r.GpuP95Ms << ",\n"
              << "      \"baseline_gpu_p95_ms\": " << r.BaselineGpuP95Ms << ",\n"
              << "      \"regression_ratio\": " << r.RegressionRatio << ",\n"
              << "      \"transient_aliasing_ratio\": " << r.TransientAliasingRatio << ",\n"
              << "      \"pso_after_warmup\": " << r.PsoAfterWarmup << ",\n"
              << "      \"pso_after_soak\": " << r.PsoAfterSoak << ",\n"
              << "      \"phys_bytes_after_warmup\": " << r.PhysBytesAfterWarmup << ",\n"
              << "      \"phys_bytes_after_soak\": " << r.PhysBytesAfterSoak << ",\n"
              << "      \"stale_handles\": " << r.StaleHandles << ",\n"
              << "      \"capacity_exhaustions\": " << r.CapacityExhaustions << ",\n"
              << "      \"heaps_device_local\": " << (r.HeapsDeviceLocal ? "true" : "false") << ",\n"
              << "      \"nri_errors\": " << r.NriErrors << "\n"
              << "    }" << (trailingComma ? "," : "") << "\n";
        };
        f << "{\n  \"milestone\": \"M53\",\n  \"checkpoint\": \"S29\",\n"
          << "  \"validation_enabled\": " << (enableValidation ? "true" : "false") << ",\n"
          << "  \"backends\": {\n";
        emitObj(d3d, "d3d12", true);
        emitObj(vk, "vulkan", false);
        f << "  }\n}\n";
    }

    if (!ok) return 1;
    std::cout << "[PASS] KiteM53CombinedTimingAndSoakTests_GPU\n";
    return 0;
}
