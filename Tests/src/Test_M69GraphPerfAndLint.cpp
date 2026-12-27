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
#include <Kite/BuiltinMasterMaterials.hpp>
#include <Kite/CustomMaterialProgram.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/MaterialUsageFlags.hpp>
#include <Kite/ParticleEffectDefinition.hpp>
#include <Kite/ParticleEmitter.hpp>
#include <Kite/ParticleSystem.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHIViewTargets.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include "Test_MinimalRenderSettings.hpp"
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/VFXAssetCodec.hpp>
#include <Kite/VFXMaterialBinding.hpp>
#include <Kite/VFXRenderTypes.hpp>

#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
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

    bool RunCpuTests() {
        std::cout << "[Suite] Running M69 Wave 2 CPU Tests (Async default, Pruning, Burst, Presets, Lint)...\n";
        bool ok = true;

        // 1. Default-on async MaterialGraph compilation
        CustomProgramCache cache;
        ok &= Assert(cache.IsAsyncMaterialGraphCompilationEnabled(),
                     "CustomProgramCache must default to async MaterialGraph compilation enabled");

        // 2. Particles-only variant pruning via EnumerateCompileDescs
        const auto* baseDoc = BuiltinMasterMaterials::FindBuiltin(BuiltinMasterMaterials::kStandardPBR);
        ok &= Assert(baseDoc != nullptr, "StandardPBR builtin material must exist");
        if (baseDoc) {
            MaterialGraphDocument particlesDoc = *baseDoc;
            particlesDoc.Name = "TestParticlesOnly";
            particlesDoc.Usage = {"Particles"};
            std::vector<RHI::RHIShaderCompileDesc> particleDescs;
            MaterialGraphDiagnostic err;
            const bool enumOk = MaterialGraphProgram::EnumerateCompileDescs(
                particlesDoc, RHI::RHIShaderFormat::DXIL, particleDescs, &err,
                MaterialNodeRegistry::Builtins(), MaterialHLSLRegistry::Builtins(), RHI::RHIType::Direct3D12);
            ok &= Assert(enumOk, "Particles-only EnumerateCompileDescs failed: " + err.Message);
            std::cout << "[Metric] Particles-only shader entry points = " << particleDescs.size() << "\n";
            ok &= Assert(particleDescs.size() == 6u,
                         "Particles-only MaterialGraph must compile strictly 6 particle entry points (got " +
                         std::to_string(particleDescs.size()) + ")");

            // Full (no usage restriction) should be strictly larger
            std::vector<RHI::RHIShaderCompileDesc> fullDescs;
            MaterialGraphDocument fullDoc = *baseDoc;
            fullDoc.Usage.clear();
            const bool fullOk = MaterialGraphProgram::EnumerateCompileDescs(
                fullDoc, RHI::RHIShaderFormat::DXIL, fullDescs, &err,
                MaterialNodeRegistry::Builtins(), MaterialHLSLRegistry::Builtins(), RHI::RHIType::Direct3D12);
            ok &= Assert(fullOk && fullDescs.size() > particleDescs.size(),
                         "Full MaterialGraph must emit more entry points than Particles-only");
            std::cout << "[Metric] Full MaterialGraph shader entry points = " << fullDescs.size() << "\n";
        }

        // 3. Legacy burst auto-normalization in config and deserializer
        {
            ParticleEmitterConfig cfg;
            cfg.BurstCount = 24u;
            cfg.BurstInterval = 0.0f;
            cfg.Bursts.clear();
            const bool normalized = cfg.NormalizeLegacyBurst();
            ok &= Assert(normalized, "NormalizeLegacyBurst must trigger for BurstCount>0 && BurstInterval==0 && Bursts.empty()");
            ok &= Assert(cfg.BurstCount == 0u && cfg.Bursts.size() == 1u &&
                         cfg.Bursts[0].Time == 0.0f && cfg.Bursts[0].MinCount == 24u && cfg.Bursts[0].MaxCount == 24u,
                         "Normalized burst must emit 24 particles at t=0");
            ok &= Assert(!cfg.NormalizeLegacyBurst(), "NormalizeLegacyBurst must be idempotent");
        }
        {
            const std::string legacyDsl = R"(
ParticleEmitter {
    schemaVersion: 3
    name: "LegacyBurstTest"
    boundsMin: [-2, -2, -2]
    boundsMax: [2, 2, 2]
    Emitter {
        id: "e1"
        name: "E1"
        Config {
            maxParticles: 64
            emissionRate: 0
            burstCount: 15
            burstInterval: 0
        }
    }
}
)";
            ParticleEffectDefinition def;
            std::vector<VFXDiagnostic> diags;
            ok &= Assert(VFXAssetCodec::Deserialize(legacyDsl, def, &diags), "Legacy burst DSL must deserialize cleanly");
            ok &= Assert(def.Emitters.size() == 1u && def.Emitters[0].Config.Bursts.size() == 1u &&
                         def.Emitters[0].Config.Bursts[0].MinCount == 15u,
                         "Deserializer must normalize legacy burstCount=15 into t=0 Burst");
            bool sawWarn = false;
            for (const auto& d : diags) {
                if (d.Code == "VFX_LEGACY_BURST_NORMALIZED") sawWarn = true;
            }
            ok &= Assert(sawWarn, "Deserializer must emit VFX_LEGACY_BURST_NORMALIZED warning");
        }

        // 4. All 6 native-shader presets produce valid configs
        const ParticleEmitterConfig presets[] = {
            ParticleEmitterConfig::CreateMuzzleFlash(),
            ParticleEmitterConfig::CreateExplosion(),
            ParticleEmitterConfig::CreateFireAndSmoke(),
            ParticleEmitterConfig::CreateSparks(),
            ParticleEmitterConfig::CreateShockwave(),
            ParticleEmitterConfig::CreateDust()
        };
        for (const auto& p : presets) {
            ok &= Assert(!p.Name.empty() && p.MaxParticles > 0u, "Preset must have non-empty name and MaxParticles > 0");
            ok &= Assert(p.MaterialPath.empty(), "Native preset '" + p.Name + "' must use zero MaterialGraph");
        }
        ok &= Assert(presets[4].HeatDistortionEnabled, "Shockwave preset must enable native HeatDistortion");
        ok &= Assert(presets[1].ReceiveShadows && presets[2].ReceiveShadows && presets[5].ReceiveShadows,
                     "Explosion/FireAndSmoke/Dust presets must enable ReceiveShadows");

        // 5. AssetLinter V005, V006, V007 rules on a temp project
        const auto tmpRoot = std::filesystem::temp_directory_path() / "kite_m69_wave2_lint_test";
        std::error_code ec;
        std::filesystem::remove_all(tmpRoot, ec);
        std::filesystem::create_directories(tmpRoot / "Assets" / "vfx", ec);
        std::filesystem::create_directories(tmpRoot / "Assets" / "materials", ec);

        {
            std::ofstream proj(tmpRoot / "LintTest.kiteproj");
            proj << "Project:\n"
                 << "  SchemaVersion: 2\n"
                 << "  Name: LintTest\n"
                 << "  StartScene: \"\"\n"
                 << "  AssetDirectory: Assets\n"
                 << "  RHIBackend: Direct3D12\n"
                 << "  DynamicAssetRoots:\n"
                 << "    - vfx\n"
                 << "    - materials\n";
        }
        {
            std::ofstream mat(tmpRoot / "Assets" / "materials" / "M_BadVfx.kiteasset");
            mat << "Material {\n  name: \"M_BadVfx\"\n  type: \"Graph\"\n  surfaceType: \"Additive\"\n  usage: \"StaticMesh\"\n}\n";
        }
        {
            std::ofstream vfx(tmpRoot / "Assets" / "vfx" / "BadEffect.kiteasset");
            vfx << R"(ParticleEmitter {
    schemaVersion: 3
    name: "BadEffect"
    boundsMin: [-2, -2, -2]
    boundsMax: [2, 2, 2]
    Emitter {
        id: "e_six"
        name: "Six"
        materialRef: "materials/M_BadVfx.kiteasset"
        Config {
            maxParticles: 32
            emissionRate: 10
            blendMode: "AlphaBlend"
            shadingModel: "SixPointLightmap"
            burstCount: 10
            burstInterval: 0
        }
    }
}
)";
        }

        AssetLintOptions lintOpts;
        lintOpts.ProfileName = "Development";
        const auto report = AssetLinter::LintProject(tmpRoot / "LintTest.kiteproj", lintOpts);
        bool sawV005 = false, sawV006 = false, sawV007 = false;
        for (const auto& d : report.Diagnostics) {
            if (d.Code == "V005") sawV005 = true;
            if (d.Code == "V006") sawV006 = true;
            if (d.Code == "V007") sawV007 = true;
        }
        ok &= Assert(sawV005, "AssetLinter must emit V005 for legacy burstCount>0 && burstInterval==0");
        ok &= Assert(sawV006, "AssetLinter must emit V006 for MaterialGraph missing Particles / blend mismatch");
        ok &= Assert(sawV007, "AssetLinter must emit V007 for SixPointLightmap missing +XYZ/-XYZ maps");
        std::filesystem::remove_all(tmpRoot, ec);

        // 6. Real ControlRigGym lint check (0 errors)
        const std::filesystem::path ctrlProj = std::filesystem::path(KITE_SOURCE_DIR) / "Samples" / "ControlRig" / "ControlRig.kiteproj";
        if (std::filesystem::exists(ctrlProj)) {
            const auto crReport = AssetLinter::LintProject(ctrlProj, lintOpts);
            std::cout << "[Metric] ControlRig lint: errors=" << crReport.ErrorCount
                      << " warnings=" << crReport.WarningCount << "\n";
            ok &= Assert(crReport.ErrorCount == 0u, "ControlRig.kiteproj lint must report 0 errors");
        }

        return ok;
    }

    bool RunGpuTests() {
        std::cout << "[Suite] Running M69 Wave 2 GPU Tests (Async placeholder + steady-state prepare perf)...\n";
        bool ok = true;

        RHI::RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = RHI::RHIType::Direct3D12;
        devDesc.AllowFallback = false;
        devDesc.Headless = true;
        devDesc.EnableValidation = true;
        auto& device = RHI::RHIDevice::Get();
        if (!device.Init(devDesc)) {
            std::cerr << "[FAIL] Failed to initialize D3D12 device\n";
            return false;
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

        {
            RHISceneRenderer renderer;
            ok &= Assert(renderer.Init(device, false), "RHISceneRenderer::Init failed");
            struct RendererGuard {
                RHI::RHIDevice* Dev;
                RHISceneRenderer* R;
                ~RendererGuard() {
                    if (Dev) Dev->WaitIdle();
                    if (R) R->Shutdown();
                }
            } rGuard{ &device, &renderer };

            ok &= Assert(renderer.GetCustomProgramCache().IsAsyncMaterialGraphCompilationEnabled(),
                         "RHISceneRenderer must default to async MaterialGraph compilation");

            RenderWorld world{};
            world.Skybox.Enabled = false;
            RenderDirectionalLight sun{};
            sun.Direction = glm::normalize(glm::vec3(0.4f, 0.8f, 0.3f));
            sun.Intensity = 1.0f;
            world.DirectionalLight = sun;

            VFXEmitterHeader hdr{};
            hdr.AtlasAndSoftParams = {1.0f, 1.0f, 0.0f, 0.5f};
            hdr.LightingAndStretch = {0.4f, 0.25f, 1.0f, 0.0f};
            hdr.ModeFlags = {0u, 0u, static_cast<uint32_t>(VFXBlendMode::AlphaBlend), static_cast<uint32_t>(VFXShadingModel::VolumetricWrap)};
            world.VFX.EmitterHeaders.push_back(hdr);
            for (uint32_t i = 0; i < 64u; ++i) {
                VFXRenderParticle p{};
                p.Position = {static_cast<float>(i % 8) * 0.4f - 1.4f, 1.0f, static_cast<float>(i / 8) * 0.4f - 1.4f};
                p.ScaleX = 0.6f;
                p.ScaleY = 0.6f;
                p.ScaleZ = 0.6f;
                p.ColorRG_Half = VFXPackHalf2(0.8f, 0.8f);
                p.ColorBA_Half = VFXPackHalf2(0.8f, 0.8f);
                world.VFX.Particles.push_back(p);
            }
            RenderVFXEmitterBatch batch{};
            batch.HeaderIndex = 0u;
            batch.ParticleOffset = 0u;
            batch.ParticleCount = 64u;
            batch.GeometryMode = VFXGeometryMode::Billboard;
            batch.BlendMode = VFXBlendMode::AlphaBlend;
            batch.ShadingModel = VFXShadingModel::VolumetricWrap;
            batch.ReceiveShadows = true;
            batch.ShadowStrength = 0.85f;
            batch.Material.BlendMode = VFXBlendMode::AlphaBlend;
            batch.Material.ShadingModel = VFXShadingModel::VolumetricWrap;
            batch.Material.ReceiveShadows = true;
            batch.Material.ShadowStrength = 0.85f;
            batch.MaterialResolved = true;
            world.VFX.Batches.push_back(batch);

            PerspectiveCamera cam;
            cam.SetPerspective(60.0f, 1.0f, 0.1f, 200.0f);
            cam.SetPosition({0.0f, 2.0f, 6.0f});

            RHI::RHITexture colTex, depTex;
            auto colDesc = RHI::RHITextureDesc::RenderTarget2D(256, 256, RHI::RHITextureFormat::RGBA8_UNORM, "M69W2Col");
            colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::CopySource | RHI::RHITextureUsage::ShaderResource;
            auto depDesc = RHI::RHITextureDesc::DepthStencil2D(256, 256, RHI::RHITextureFormat::D32_FLOAT, "M69W2Dep");
            ok &= Assert(colTex.Init(colDesc) && depTex.Init(depDesc), "Failed to create M69 Wave 2 targets");

            auto vt = std::make_shared<RHI::RHIViewTargets>();
            RHI::RHIViewTargetDesc vtDesc{};
            vtDesc.Width = 256;
            vtDesc.Height = 256;
            vtDesc.ColorFormat = RHI::RHITextureFormat::RGBA8_UNORM;
            vtDesc.DepthFormat = RHI::RHITextureFormat::D32_FLOAT;
            vtDesc.Samples = 1u;
            vtDesc.HistoryCount = 2u;
            vtDesc.OwnPrimary = false;
            vtDesc.EnableNormal = true;
            vtDesc.EnableVelocity = true;
            ok &= Assert(vt->Configure(vtDesc, &colTex, &depTex), "Failed to configure view targets");

            SceneRenderSettings settings = Kite::TestSupport::MakeMinimalRenderSettings();
            settings.GeometryRouteMode = GeometryVisibilityMode::CPUForward;
            settings.EnableParticles = true;
            settings.EnableClusteredLighting = true;
            settings.EnableShadows = true;
            settings.EnableSkybox = false;

            const uint64_t valBefore = RHI::GetRHIValidationErrorCount();
            // Warmup 4 frames
            for (int f = 0; f < 4; ++f) {
                renderer.RenderWorldView(world, cam, &colTex, &depTex, settings, nullptr, vt, true);
                device.WaitIdle();
            }
            // Timed steady-state frames
            constexpr int kTimedFrames = 16;
            const auto t0 = std::chrono::steady_clock::now();
            for (int f = 0; f < kTimedFrames; ++f) {
                renderer.RenderWorldView(world, cam, &colTex, &depTex, settings, nullptr, vt, true);
                device.WaitIdle();
            }
            const auto t1 = std::chrono::steady_clock::now();
            const double avgFrameMs = std::chrono::duration<double, std::milli>(t1 - t0).count() / kTimedFrames;
            std::cout << "[Metric] D3D12 VFX 64-particle steady-state avg frame time = " << avgFrameMs << " ms\n";
            ok &= Assert(RHI::GetRHIValidationErrorCount() == valBefore,
                         "Expected 0 RHI validation errors during steady-state VFX render");

            // PrewarmVFXMaterialGraph returns cleanly without stalling
            const bool prewarmQueued = renderer.GetCustomProgramCache().PrewarmVFXMaterialGraph(
                std::string(BuiltinMasterMaterials::kStandardPBR), device);
            ok &= Assert(prewarmQueued, "PrewarmVFXMaterialGraph should accept builtin material without error");
            renderer.WaitForPendingMaterialGraphCompiles();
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
