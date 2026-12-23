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
#include <Kite/Components.hpp>
#include <Kite/Entity.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/LightingComponents.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/MemoryTelemetry.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneExtraction.hpp>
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
#include <sstream>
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

    std::string ReadFileText(const std::filesystem::path& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f.is_open()) return {};
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    }

    double Percentile(std::vector<double> vals, double q) {
        if (vals.empty()) return 0.0;
        std::sort(vals.begin(), vals.end());
        const size_t idx = std::min(vals.size() - 1u, static_cast<size_t>(q * static_cast<double>(vals.size() - 1u) + 0.5));
        return vals[idx];
    }

    struct LedgerEntry {
        std::string Name;
        std::string Category; // "builtin" or "sandbox"
        size_t DxilDescs = 0u;
        size_t SpirvDescs = 0u;
        size_t TotalDescs = 0u;
    };

    struct PermutationLedger {
        std::vector<LedgerEntry> Entries;
        size_t TotalBuiltinDescs = 0u;
        size_t TotalSandboxDescs = 0u;
        size_t TotalDescs = 0u;
    };

    bool BuildPermutationLedger(PermutationLedger& outLedger) {
        outLedger = {};
        auto addDoc = [&](const std::string& name, const std::string& category, const MaterialGraphDocument& doc) {
            std::vector<RHI::RHIShaderCompileDesc> dxil, spirv;
            MaterialGraphDiagnostic diag{};
            if (!MaterialGraphProgram::EnumerateCompileDescs(doc, RHI::RHIShaderFormat::DXIL, dxil, &diag) ||
                !MaterialGraphProgram::EnumerateCompileDescs(doc, RHI::RHIShaderFormat::SPIRV, spirv, &diag)) {
                std::cerr << "[FAIL] EnumerateCompileDescs failed for " << name << ": " << diag.Message << "\n";
                return false;
            }
            LedgerEntry e{ name, category, dxil.size(), spirv.size(), dxil.size() + spirv.size() };
            if (category == "builtin") outLedger.TotalBuiltinDescs += e.TotalDescs;
            else outLedger.TotalSandboxDescs += e.TotalDescs;
            outLedger.TotalDescs += e.TotalDescs;
            outLedger.Entries.push_back(std::move(e));
            return true;
        };

        auto builtinPaths = BuiltinMasterMaterials::ListBuiltinPaths();
        builtinPaths.push_back(BuiltinMasterMaterials::kTerrainSplat);
        std::sort(builtinPaths.begin(), builtinPaths.end());
        for (const auto& path : builtinPaths) {
            const auto* doc = BuiltinMasterMaterials::FindBuiltin(path);
            if (!doc || !addDoc(path, "builtin", *doc)) {
                return false;
            }
        }

        const std::filesystem::path sandboxRoot = std::filesystem::path(KITE_SOURCE_DIR) / "Samples" / "Sandbox" / "Content";
        std::vector<std::filesystem::path> sandboxFiles;
        if (std::filesystem::exists(sandboxRoot)) {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(sandboxRoot)) {
                if (entry.is_regular_file() && entry.path().extension() == ".kiteasset") {
                    sandboxFiles.push_back(entry.path());
                }
            }
        }
        std::sort(sandboxFiles.begin(), sandboxFiles.end());
        for (const auto& path : sandboxFiles) {
            const std::string raw = ReadFileText(path);
            if (raw.find("Material {") == std::string::npos || raw.find("type: \"Graph\"") == std::string::npos) {
                continue;
            }
            MaterialGraphDocument doc;
            MaterialGraphDiagnostic diag{};
            if (!MaterialGraph::Parse(raw, doc, &diag)) {
                std::cerr << "[FAIL] Parse failed for " << path.string() << ": " << diag.Message << "\n";
                return false;
            }
            const std::string rel = std::filesystem::relative(path, std::filesystem::path(KITE_SOURCE_DIR)).generic_string();
            if (!addDoc(rel, "sandbox", doc)) {
                return false;
            }
        }
        return !outLedger.Entries.empty();
    }

    struct BackendBaselineResult {
        std::string Backend;
        bool Executed = false;
        uint32_t WarmupFrames = 0u;
        uint32_t MeasuredFrames = 0u;
        double CpuP50Ms = 0.0;
        double CpuP95Ms = 0.0;
        double GpuP50Ms = 0.0;
        double GpuP95Ms = 0.0;
        double TransientAliasingRatio = 1.0;
        uint64_t BindlessMaterialHeapUploads = 0ull;
        uint64_t BindlessParamHeapUploads = 0ull;
        uint64_t NriErrors = 0ull;
    };

    void CleanupSubsystems() {
        RHI::RHIBindlessRegistry::Get().Shutdown();
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) {
            RHI::RHIDevice::Get().Shutdown();
        }
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) {
            RHI::RHIShaderCompiler::Get().Shutdown();
        }
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) {
            JobSystem::Shutdown();
        }
    }

    bool MeasureBackendBaseline(RHI::RHIType backend,
                                const char* label,
                                bool enableValidation,
                                uint32_t warmupFrames,
                                uint32_t measuredFrames,
                                BackendBaselineResult& outResult) {
        outResult = {};
        outResult.Backend = label;
        outResult.WarmupFrames = warmupFrames;
        outResult.MeasuredFrames = measuredFrames;

        MemoryTelemetryRegistry::Get().ResetForTests();
        ViewTargetContract::SetTransientAliasingEnabled(true);
        const uint64_t errBefore = RHI::GetRHIValidationErrorCount();

        auto& device = RHI::RHIDevice::Get();
        RHI::RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = backend;
        devDesc.AllowFallback = false;
        devDesc.Headless = true;
        devDesc.EnableValidation = enableValidation;
        if (!device.Init(devDesc)) {
            std::cerr << "[WARN] Headless " << label << " unavailable; skipping\n";
            return true;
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
            stdDesc.Name = "M53BaseStd";
            stdDesc.ShadingModel = RHI::RHIShadingModel::SolidColor;
            stdDesc.BaseColor = { 0.65f, 0.68f, 0.72f, 1.0f };
            stdDesc.Roughness = 0.35f;
            auto matStd = std::make_shared<RHI::RHIMaterial>(stdDesc);

            RHI::RHIMaterialDesc coatDesc = stdDesc;
            coatDesc.Name = "M53BaseCoat";
            coatDesc.BaseColor = { 0.80f, 0.22f, 0.18f, 1.0f };
            coatDesc.ClearcoatStrength = 0.9f;
            coatDesc.ClearcoatRoughness = 0.08f;
            auto matCoat = std::make_shared<RHI::RHIMaterial>(coatDesc);

            RHI::RHIMaterialDesc sssDesc = stdDesc;
            sssDesc.Name = "M53BaseSSS";
            sssDesc.BaseColor = { 0.88f, 0.56f, 0.45f, 1.0f };
            sssDesc.SubsurfaceEnabled = true;
            sssDesc.SubsurfaceRadius = 0.6f;
            auto matSSS = std::make_shared<RHI::RHIMaterial>(sssDesc);

            Scene scene;
            auto addMesh = [&](const char* name, glm::vec3 pos, const std::shared_ptr<RHI::RHIMesh>& mesh,
                               const std::shared_ptr<RHI::RHIMaterial>& mat) {
                Entity e = scene.CreateEntity(name);
                const entt::entity id = static_cast<entt::entity>(e);
                scene.GetRegistry().get<TransformComponent>(id).Translation = pos;
                auto& mr = scene.GetRegistry().emplace<MeshInstance3D>(id);
                mr.RHIMeshAsset = mesh;
                mr.RHIMaterialAsset = mat;
                scene.MarkTransformDirty(id);
            };
            addMesh("Floor", { 0.0f, -1.2f, -3.5f }, plane, matStd);
            addMesh("CoatCube", { -1.2f, -0.3f, -3.0f }, cube, matCoat);
            addMesh("SSSCube", { 1.2f, -0.3f, -3.0f }, cube, matSSS);

            Entity sun = scene.CreateEntity("Sun");
            auto& dl = scene.GetRegistry().emplace<DirectionalLightComponent>(static_cast<entt::entity>(sun));
            dl.Color = { 1.0f, 0.96f, 0.90f };
            dl.Intensity = 3.0f;
            dl.Azimuth = 35.0f;
            dl.Elevation = 45.0f;
            scene.UpdateWorldTransforms();

            RenderWorld world;
            ExtractRenderWorldInto(scene, world, {});

            constexpr uint32_t kW = 1920u;
            constexpr uint32_t kH = 1080u;
            RHI::RHITexture colorTex, depthTex;
            auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "M53BaseCol");
            colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource;
            auto depDesc = RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "M53BaseDep");
            ok &= Check(colorTex.Init(colDesc) && depthTex.Init(depDesc), std::string(label) + ": target init failed");

            PerspectiveCamera cam;
            cam.SetPosition({ 0.0f, 0.5f, 1.5f });
            cam.SetRotation({ -10.0f, 0.0f, 0.0f });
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
            req.ViewInstanceKey = 0x530300ull;

            std::vector<double> cpuSamples, gpuSamples;
            cpuSamples.reserve(measuredFrames);
            gpuSamples.reserve(measuredFrames);

            const uint32_t total = warmupFrames + measuredFrames;
            for (uint32_t f = 0u; f < total && ok; ++f) {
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
            }
            if (auto* sr = svc.GetSceneRendererForTest()) {
                const auto td = sr->GetTransientDiagnostics();
                if (td.AllocatedBackingBytes > 0ull) {
                    outResult.TransientAliasingRatio =
                        static_cast<double>(td.NativeRequestedBytes) / static_cast<double>(td.AllocatedBackingBytes);
                }
            }
            const auto bindlessDiag = RHI::RHIBindlessRegistry::Get().GetDiagnostics();
            outResult.BindlessMaterialHeapUploads = bindlessDiag.MaterialHeapUploads;
            outResult.BindlessParamHeapUploads = bindlessDiag.ParamHeapUploads;
            outResult.CpuP50Ms = Percentile(cpuSamples, 0.50);
            outResult.CpuP95Ms = Percentile(cpuSamples, 0.95);
            outResult.GpuP50Ms = Percentile(gpuSamples, 0.50);
            outResult.GpuP95Ms = Percentile(gpuSamples, 0.95);
            outResult.NriErrors = RHI::GetRHIValidationErrorCount() - errBefore;
            outResult.Executed = ok;

            ok &= Check(outResult.NriErrors == 0ull, std::string(label) + ": expected 0 NRI validation errors");
            std::cout << "[INFO] " << label << " (" << measuredFrames << "f): cpu_p50=" << std::fixed
                      << std::setprecision(3) << outResult.CpuP50Ms << " ms, cpu_p95=" << outResult.CpuP95Ms
                      << " ms, gpu_p50=" << outResult.GpuP50Ms << " ms, gpu_p95=" << outResult.GpuP95Ms
                      << " ms, aliasRatio=" << outResult.TransientAliasingRatio << "x\n";
        }
        svc.Shutdown();
        CleanupSubsystems();
        return ok;
    }

    std::string BuildBaselineReportJson(const std::string& revision,
                                        uint32_t samples,
                                        const PermutationLedger& ledger,
                                        const std::vector<BackendBaselineResult>& gpuResults) {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(4);
        oss << "{\n"
            << "  \"milestone\": \"M53\",\n"
            << "  \"phase\": 82,\n"
            << "  \"checkpoint\": \"S03\",\n"
            << "  \"revision\": \"" << revision << "\",\n"
            << "  \"hardware\": \"NVIDIA GeForce RTX 3070 / Core i5-13400 / Windows 11\",\n"
            << "  \"backend\": \"d3d12+vulkan\",\n"
            << "  \"samples\": " << samples << ",\n"
            << "  \"budgets\": {\n"
            << "    \"legacy_regression_max_fraction\": 0.02,\n"
            << "    \"subsurface_profile_30pct_ms\": 0.8,\n"
            << "    \"hair_cards_50pct_extra_ms\": 1.5,\n"
            << "    \"eye_extra_ms\": 0.1,\n"
            << "    \"single_layer_water_fullscreen_ms\": 0.7,\n"
            << "    \"thin_translucent_vs_translucent_ratio\": 1.1,\n"
            << "    \"post_process_5node_ms\": 0.15,\n"
            << "    \"custom_depth_50prims_ms\": 0.3,\n"
            << "    \"graph_decals_100_ms\": 0.5,\n"
            << "    \"light_function_512_ms\": 0.1,\n"
            << "    \"ui_200_elements_4mats_ms\": 0.2,\n"
            << "    \"local_fog_volumes_4_ms\": 0.3,\n"
            << "    \"bindless_flush_allocs\": 0\n"
            << "  },\n"
            << "  \"permutation_ledger\": {\n"
            << "    \"prewarm_baseline_shaders_m54\": 841,\n"
            << "    \"total_builtin_descs\": " << ledger.TotalBuiltinDescs << ",\n"
            << "    \"total_sandbox_descs\": " << ledger.TotalSandboxDescs << ",\n"
            << "    \"total_descs\": " << ledger.TotalDescs << ",\n"
            << "    \"materials\": [\n";
        for (size_t i = 0; i < ledger.Entries.size(); ++i) {
            const auto& e = ledger.Entries[i];
            oss << "      { \"name\": \"" << e.Name << "\", \"category\": \"" << e.Category
                << "\", \"dxil\": " << e.DxilDescs << ", \"spirv\": " << e.SpirvDescs
                << ", \"total\": " << e.TotalDescs << " }" << (i + 1 < ledger.Entries.size() ? "," : "") << "\n";
        }
        oss << "    ]\n"
            << "  },\n"
            << "  \"gpu_baselines\": {\n";
        for (size_t i = 0; i < gpuResults.size(); ++i) {
            const auto& r = gpuResults[i];
            oss << "    \"" << r.Backend << "\": {\n"
                << "      \"warmup_frames\": " << r.WarmupFrames << ",\n"
                << "      \"measured_frames\": " << r.MeasuredFrames << ",\n"
                << "      \"cpu_p50_ms\": " << r.CpuP50Ms << ",\n"
                << "      \"cpu_p95_ms\": " << r.CpuP95Ms << ",\n"
                << "      \"gpu_p50_ms\": " << r.GpuP50Ms << ",\n"
                << "      \"gpu_p95_ms\": " << r.GpuP95Ms << ",\n"
                << "      \"transient_aliasing_ratio\": " << r.TransientAliasingRatio << ",\n"
                << "      \"bindless_material_heap_uploads\": " << r.BindlessMaterialHeapUploads << ",\n"
                << "      \"bindless_param_heap_uploads\": " << r.BindlessParamHeapUploads << ",\n"
                << "      \"nri_errors\": " << r.NriErrors << "\n"
                << "    }" << (i + 1 < gpuResults.size() ? "," : "") << "\n";
        }
        oss << "  }\n"
            << "}\n";
        return oss.str();
    }

} // namespace

int main(int argc, char** argv) {
    bool cpuOnly = false;
    bool runGpu = false;
    bool validation = true;
    uint32_t warmup = 8u;
    uint32_t frames = 24u;
    std::string emitPath;
    std::string revision = "744c3d1b";

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--cpu-only") cpuOnly = true;
        else if (arg == "--gpu") runGpu = true;
        else if (arg == "--no-validation") validation = false;
        else if (arg == "--warmup" && i + 1 < argc) warmup = static_cast<uint32_t>(std::stoul(argv[++i]));
        else if (arg == "--frames" && i + 1 < argc) frames = static_cast<uint32_t>(std::stoul(argv[++i]));
        else if (arg == "--emit-baseline" && i + 1 < argc) emitPath = argv[++i];
        else if (arg == "--revision" && i + 1 < argc) revision = argv[++i];
    }
    if (!runGpu) cpuOnly = true;

    PermutationLedger ledger;
    if (!BuildPermutationLedger(ledger)) {
        return 1;
    }
    std::cout << "[INFO] M53 Permutation Ledger: entries=" << ledger.Entries.size()
              << " builtin=" << ledger.TotalBuiltinDescs
              << " sandbox=" << ledger.TotalSandboxDescs
              << " total=" << ledger.TotalDescs << "\n";

    if (cpuOnly) {
        const std::filesystem::path committed = std::filesystem::path(KITE_SOURCE_DIR) /
            "docs/milestones/MILESTONE_53_MATERIAL_EXPRESSION_DOMAINS_AND_SHADING/evidence/s03_baseline_report.json";
        const std::string text = ReadFileText(committed);
        if (text.empty() ||
            text.find("\"total_descs\": " + std::to_string(ledger.TotalDescs)) == std::string::npos) {
            std::cerr << "[FAIL] s03_baseline_report.json missing or total_descs mismatch (expected "
                      << ledger.TotalDescs << ")\n";
            return 1;
        }
        std::cout << "[PASS] KiteM53BaselineAndLedgerTests (CPU ledger)\n";
        return 0;
    }

    std::vector<BackendBaselineResult> results(2);
    bool ok = true;
    ok &= MeasureBackendBaseline(RHI::RHIType::Direct3D12, "d3d12", validation, warmup, frames, results[0]);
    ok &= MeasureBackendBaseline(RHI::RHIType::Vulkan, "vulkan", validation, warmup, frames, results[1]);
    if (!ok) {
        return 1;
    }

    if (!emitPath.empty()) {
        std::filesystem::create_directories(std::filesystem::path(emitPath).parent_path());
        std::ofstream out(emitPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            std::cerr << "[FAIL] Cannot write baseline report to " << emitPath << "\n";
            return 1;
        }
        out << BuildBaselineReportJson(revision, frames, ledger, results);
        std::cout << "[PASS] Emitted M53 S03 baseline report -> " << emitPath << "\n";
    }

    std::cout << "[PASS] KiteM53BaselineAndLedgerTests_GPU\n";
    return 0;
}
