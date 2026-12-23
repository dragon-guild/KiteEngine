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

#include <Kite/AssetLinter.hpp>
#include <Kite/Components.hpp>
#include <Kite/Entity.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/LightingComponents.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/MaterialPermutationLedger.hpp>
#include <Kite/MaterialUsageEditorService.hpp>
#include <Kite/MaterialUsageFallback.hpp>
#include <Kite/MaterialUsageFlags.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectSerializer.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneExtraction.hpp>
#include <Kite/SceneSerializer.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIDiagnostics.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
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

    std::string ReadTextFile(const std::filesystem::path& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f.is_open()) return {};
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    }

    bool WriteTextFile(const std::filesystem::path& path, const std::string& text) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        if (!f.is_open()) return false;
        f.write(text.data(), static_cast<std::streamsize>(text.size()));
        return static_cast<bool>(f);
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

    MaterialGraphDocument MakeColoredSurfaceGraph(const std::string& name,
                                                  const std::array<float, 3>& rgb,
                                                  std::vector<std::string> usage = {}) {
        MaterialGraphDocument doc = MaterialGraph::Create(name);
        doc.Domain = "Surface";
        doc.SurfaceType = "Opaque";
        doc.Usage = std::move(usage);
        MaterialGraphNode c{};
        c.ID = 2;
        c.Type = "Constant";
        c.Properties.push_back({"value", MaterialValue{MaterialValueType::Float3, {rgb[0], rgb[1], rgb[2]}}, {}});
        c.Outputs.push_back({"value", MaterialValueType::Float3, std::nullopt});
        doc.Nodes.push_back(std::move(c));
        doc.Connections.push_back({{2, "value"}, {1, "BaseColor"}});
        return doc;
    }

    bool TestEditorAutoFlagAndDirty() {
        bool ok = true;
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_s25_editor_flag_test";
        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
        std::filesystem::create_directories(tempDir, ec);
        ScopedAssetDir guard(tempDir);

        MaterialGraphDocument doc = MakeColoredSurfaceGraph("S25_EditorFlag", {0.2f, 0.7f, 0.3f}, {"StaticMesh"});
        const std::filesystem::path matPath = tempDir / "S25_EditorFlag.kiteasset";
        MaterialGraphDiagnostic diag{};
        ok &= Check(MaterialGraph::Save(matPath, doc, &diag), "Save initial material: " + diag.Message);

        bool dirtied = false;
        std::string err;
        ok &= Check(MaterialUsageEditorService::EnsureUsageOnAssign(
                        matPath, MaterialUsageFlag::StaticMesh, &dirtied, true, &err),
                    "EnsureUsageOnAssign StaticMesh failed: " + err);
        ok &= Check(!dirtied, "Assigning already-flagged primitive must NOT dirty asset");

        ok &= Check(MaterialUsageEditorService::EnsureUsageOnAssign(
                        matPath, MaterialUsageFlag::SkeletalMesh, &dirtied, true, &err),
                    "EnsureUsageOnAssign SkeletalMesh failed: " + err);
        ok &= Check(dirtied, "Assigning new primitive kind (SkeletalMesh) MUST set flag and dirty asset");

        MaterialGraphDocument reloaded{};
        ok &= Check(MaterialGraph::Load(matPath, reloaded, &diag), "Reload flagged material: " + diag.Message);
        const uint32_t mask = MaterialUsageMaskFromList(reloaded.Usage);
        ok &= Check(HasMaterialUsage(mask, !reloaded.Usage.empty(), MaterialUsageFlag::StaticMesh) &&
                        HasMaterialUsage(mask, !reloaded.Usage.empty(), MaterialUsageFlag::SkeletalMesh),
                    "Reloaded material must contain both StaticMesh and SkeletalMesh usage flags");

        // Repeating assignment is idempotent and does not dirty
        ok &= Check(MaterialUsageEditorService::EnsureUsageOnAssign(
                        matPath, MaterialUsageFlag::SkeletalMesh, &dirtied, true, &err),
                    "Repeat EnsureUsageOnAssign SkeletalMesh failed: " + err);
        ok &= Check(!dirtied, "Repeat assignment of SkeletalMesh must NOT dirty asset");

        std::filesystem::remove_all(tempDir, ec);
        std::cout << "[INFO] TestEditorAutoFlagAndDirty " << (ok ? "PASS" : "FAIL") << "\n";
        return ok;
    }

    bool TestUsageDrivenPermutationDrop() {
        bool ok = true;
        const std::filesystem::path grassPath =
            std::filesystem::path(KITE_SOURCE_DIR) / "Samples/Sandbox/Content/materials/M_Island_Grass.kiteasset";
        const std::string raw = ReadTextFile(grassPath);
        ok &= Check(!raw.empty(), "Read M_Island_Grass.kiteasset");

        MaterialGraphDocument doc{};
        MaterialGraphDiagnostic diag{};
        ok &= Check(MaterialGraph::Parse(raw, doc, &diag), "Parse M_Island_Grass: " + diag.Message);

        MaterialPermutationEntry baselineEntry{};
        ok &= Check(ComputeMaterialPermutationEntry(doc, "M_Island_Grass_baseline", baselineEntry, &diag),
                    "Baseline ComputeMaterialPermutationEntry: " + diag.Message);

        const uint32_t sandboxMask = MaterialUsageFlag::StaticMesh | MaterialUsageFlag::InstancedFoliage;
        MaterialPermutationEntry usageEntry{};
        ok &= Check(ComputeMaterialPermutationEntry(doc, "M_Island_Grass_usage", usageEntry, &diag, sandboxMask),
                    "Usage-driven ComputeMaterialPermutationEntry: " + diag.Message);

        std::cout << "[INFO] M_Island_Grass permutations: baseline=" << baselineEntry.TotalDescs
                  << " (" << baselineEntry.DxilDescs << "+" << baselineEntry.SpirvDescs << ")"
                  << " usageDriven=" << usageEntry.TotalDescs
                  << " (" << usageEntry.DxilDescs << "+" << usageEntry.SpirvDescs << ")\n";

        ok &= Check(baselineEntry.TotalDescs == 64u, "Baseline M_Island_Grass should match S03 frozen 64 descs");
        ok &= Check(usageEntry.TotalDescs < baselineEntry.TotalDescs,
                    "Usage-driven cooking MUST drop M_Island_Grass permutation count below S03 baseline (64)");
        ok &= Check(usageEntry.DxilDescs == 25u && usageEntry.TotalDescs == 50u,
                    "Expected StaticMesh+InstancedFoliage to drop Skinned(1)+Particles(6) per backend (32->25, 64->50)");

        // Particles-only material must drop Bindless/VisBuffer/Skinned stages
        MaterialGraphDocument particleDoc = MakeColoredSurfaceGraph("S25_ParticlesOnly", {1.0f, 0.5f, 0.0f}, {"Particles"});
        MaterialPermutationEntry particleEntry{};
        ok &= Check(ComputeMaterialPermutationEntry(particleDoc, "S25_ParticlesOnly", particleEntry, &diag),
                    "ParticlesOnly ComputeMaterialPermutationEntry: " + diag.Message);
        ok &= Check(particleEntry.DxilDescs < 20u,
                    "Particles-only material should drop Static/Skinned/Bindless/VisBuffer stages (got " +
                        std::to_string(particleEntry.DxilDescs) + " DXIL)");
        std::cout << "[INFO] ParticlesOnly DXIL=" << particleEntry.DxilDescs << " total=" << particleEntry.TotalDescs << "\n";
        return ok;
    }

    bool TestCookerLintM021AndM019() {
        bool ok = true;
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_s25_lint_test";
        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
        std::filesystem::create_directories(tempDir / "assets/materials", ec);
        std::filesystem::create_directories(tempDir / "assets/scenes", ec);

        auto proj = std::make_shared<Project>();
        proj->GetConfig().Name = "S25LintProj";
        proj->GetConfig().AssetDirectory = "assets";
        proj->GetConfig().StartScene = "scenes/Main.kitescene";
        const std::filesystem::path projPath = tempDir / "S25LintProj.kiteproj";
        ok &= Check(ProjectSerializer(proj).Serialize(projPath), "Save temp project");

        // Write a MaterialGraph with Usage: ["Particles"] assigned to a StaticMesh -> must fail with M021
        MaterialGraphDocument badMat = MakeColoredSurfaceGraph("M_ParticlesOnly", {0.9f, 0.1f, 0.1f}, {"Particles"});
        const std::filesystem::path matPath = tempDir / "assets/materials/M_ParticlesOnly.kiteasset";
        MaterialGraphDiagnostic diag{};
        ok &= Check(MaterialGraph::Save(matPath, badMat, &diag), "Save badMat: " + diag.Message);

        Scene scene;
        Entity e = scene.CreateEntity("StaticCube");
        auto& mesh = e.AddComponent<MeshInstance3D>();
        (void)mesh;
        auto& mat = e.AddComponent<MaterialComponent>();
        mat.UseMaterialGraph = true;
        mat.AssetPath = "materials/M_ParticlesOnly.kiteasset";
        const std::filesystem::path scenePath = tempDir / "assets/scenes/Main.kitescene";
        SceneSerializer ser(&scene);
        ok &= Check(ser.Serialize(scenePath.string()), "Save temp scene");

        auto hasLintCode = [](const AssetLintReport& report, std::string_view code) {
            return std::any_of(report.Diagnostics.begin(), report.Diagnostics.end(),
                               [&](const CookGraphDiagnostic& d) { return d.Code == code; });
        };

        // 1. Missing StaticMesh usage -> M021
        AssetLintOptions opts{};
        opts.ValidateM37ShaderPrewarm = false;
        opts.ValidateTextures = false;
        opts.ValidateNaniteGeometry = false;
        opts.ValidateLightingAndColorAssets = false;
        AssetLintReport report1 = AssetLinter::LintProject(projPath, opts);
        ok &= Check(hasLintCode(report1, "M021"), "Expected M021 Error when StaticMesh uses Particles-only MaterialGraph");

        // 2. Fix usage -> M021 clears
        bool modified = false;
        EnsureMaterialUsageFlag(badMat, MaterialUsageFlag::StaticMesh, &modified);
        ok &= Check(modified && MaterialGraph::Save(matPath, badMat, &diag), "Save fixed usage material");
        AssetLintReport report2 = AssetLinter::LintProject(projPath, opts);
        ok &= Check(!hasLintCode(report2, "M021"), "Expected zero M021 errors after adding StaticMesh usage flag");

        // 3. Tight M019 per-material budget -> M019 Error
        opts.MaxMaterialPermutationsPerMaterial = 4u;
        AssetLintReport report3 = AssetLinter::LintProject(projPath, opts);
        ok &= Check(hasLintCode(report3, "M019"), "Expected M019 Error when material exceeds per-material permutation cap");

        // 4. Tight M019 project total budget -> M019 Error
        opts.MaxMaterialPermutationsPerMaterial = 128u;
        opts.MaxProjectMaterialPermutations = 4u;
        AssetLintReport report4 = AssetLinter::LintProject(projPath, opts);
        ok &= Check(hasLintCode(report4, "M019"), "Expected M019 Error when project exceeds total permutation cap");

        std::filesystem::remove_all(tempDir, ec);
        std::cout << "[INFO] TestCookerLintM021AndM019 " << (ok ? "PASS" : "FAIL") << "\n";
        return ok;
    }

    void CleanupSubsystems() {
        RHI::RHIBindlessRegistry::Get().Shutdown();
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool TestRuntimeMissingUsageFallbackOnBackend(RHI::RHIType backend, const char* label) {
        bool ok = true;
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_s25_gpu_fallback";
        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
        std::filesystem::create_directories(tempDir, ec);
        ScopedAssetDir assetGuard(tempDir);

        ResetMaterialUsageFallbackLogForTests();
        const uint64_t errBefore = RHI::GetRHIValidationErrorCount();

        MaterialGraphDocument particlesOnly = MakeColoredSurfaceGraph(
            "S25_RuntimeFallback_Mat", {1.0f, 0.0f, 1.0f}, {"Particles"});
        const std::filesystem::path matPath = tempDir / "S25_RuntimeFallback_Mat.kiteasset";
        MaterialGraphDiagnostic diag{};
        if (!Check(MaterialGraph::Save(matPath, particlesOnly, &diag), "Save fallback test mat: " + diag.Message)) {
            return false;
        }

        auto& device = RHI::RHIDevice::Get();
        RHI::RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = backend;
        devDesc.AllowFallback = false;
        devDesc.Headless = true;
        devDesc.EnableValidation = true;
        if (!device.Init(devDesc)) {
            std::cerr << "[FAIL] Failed to init " << label << " device\n";
            CleanupSubsystems();
            return false;
        }
        JobSystem::Init();
        auto& svc = RenderService::Get();
        if (!svc.Init()) {
            std::cerr << "[FAIL] Failed to init RenderService on " << label << "\n";
            CleanupSubsystems();
            return false;
        }

        Scene scene;
        {
            Entity cam = scene.CreateEntity("Cam");
            auto& tr = cam.GetComponent<TransformComponent>();
            tr.Translation = {0.0f, 0.0f, 3.5f};
            auto& cc = cam.AddComponent<CameraComponent>();
            cc.Primary = true;
        }
        {
            Entity sun = scene.CreateEntity("Sun");
            auto& dl = scene.GetRegistry().emplace<DirectionalLightComponent>(static_cast<entt::entity>(sun));
            dl.Intensity = 4.0f;
            dl.Color = {1.0f, 1.0f, 1.0f};
            dl.Azimuth = 35.0f;
            dl.Elevation = 45.0f;
        }
        {
            Entity cube = scene.CreateEntity("FallbackCube");
            auto& mesh = cube.AddComponent<MeshInstance3D>();
            mesh.RHIMeshAsset = RHI::RHIMesh::CreateCube(1.2f);
            auto& mat = cube.AddComponent<MaterialComponent>();
            mat.UseMaterialGraph = true;
            mat.AssetPath = "S25_RuntimeFallback_Mat.kiteasset";
            mat.AlbedoColor = {0.2f, 0.8f, 0.2f, 1.0f};
        }
        scene.UpdateWorldTransforms();

        RenderWorld world;
        ExtractRenderWorldInto(scene, world, {});

        RHI::RHITexture color, depth;
        auto colDesc = RHI::RHITextureDesc::RenderTarget2D(256, 256, RHI::RHITextureFormat::RGBA8_UNORM, "S25_Color");
        colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource;
        auto depDesc = RHI::RHITextureDesc::DepthStencil2D(256, 256, RHI::RHITextureFormat::D32_FLOAT, "S25_Depth");
        ok &= Check(color.Init(colDesc), "Init color RT");
        ok &= Check(depth.Init(depDesc), "Init depth RT");

        PerspectiveCamera cam;
        cam.SetPosition({0.0f, 0.0f, 3.5f});
        cam.SetRotation({0.0f, 0.0f, 0.0f});
        cam.SetPerspective(45.0f, 1.0f, 0.1f, 100.0f);

        ViewRequest req{};
        req.Kind = RenderViewKind::Main;
        req.Width = 256u;
        req.Height = 256u;
        req.Camera = cam;
        req.Settings = TestSupport::MakeMinimalRenderSettings();
        req.Settings.EnableShadows = false;
        req.Settings.EnableSkybox = false;
        req.Settings.EnableTAA = false;
        req.Settings.EnableBloom = false;
        req.Settings.EnableAutoExposure = false;
        req.Settings.EnableToneMapping = false;
        req.ColorTarget = &color;
        req.DepthTarget = &depth;
        req.ViewInstanceKey = 0x532500ull;

        for (uint32_t f = 0; f < 4u; ++f) {
            req.CameraCut = (f == 0u);
            req.ProfilerFrameIndex = f + 1ull;
            const auto res = svc.RenderView(world, req);
            ok &= Check(res.Success, std::string(label) + " RenderView failed on frame " + std::to_string(f) + ": " + res.ErrorMessage);
        }

        const uint64_t fallbackCount = GetMaterialUsageFallbackCountForTests();
        const uint64_t nriErrors = RHI::GetRHIValidationErrorCount() - errBefore;
        std::cout << "[INFO] [" << label << "] missingUsageLogCount=" << fallbackCount
                  << " nriErrors=" << nriErrors << "\n";
        ok &= Check(fallbackCount == 1ull,
                    std::string(label) + " expected missing-usage warning logged EXACTLY ONCE across 4 frames (got " +
                        std::to_string(fallbackCount) + ")");
        ok &= Check(nriErrors == 0ull,
                    std::string(label) + " expected 0 [NRI Error] (got " + std::to_string(nriErrors) + ")");

        color.Shutdown();
        depth.Shutdown();
        svc.Shutdown();
        CleanupSubsystems();
        std::filesystem::remove_all(tempDir, ec);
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
        ok &= TestEditorAutoFlagAndDirty();
        ok &= TestUsageDrivenPermutationDrop();
        ok &= TestCookerLintM021AndM019();
        if (!ok) return 1;
        std::cout << "[PASS] KiteM53UsageFlagsAndLedgerTests\n";
        return 0;
    }

    ok &= TestRuntimeMissingUsageFallbackOnBackend(RHI::RHIType::Direct3D12, "D3D12");
    ok &= TestRuntimeMissingUsageFallbackOnBackend(RHI::RHIType::Vulkan, "Vulkan");
    if (!ok) return 1;
    std::cout << "[PASS] KiteM53UsageFlagsAndLedgerTests_GPU\n";
    return 0;
}
