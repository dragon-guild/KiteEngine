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

#include <Kite/AudioComponents.hpp>
#include <Kite/Components.hpp>
#include <Kite/DestructibleComponent.hpp>
#include <Kite/DestructibleMeshAsset.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/FractureGenerator.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/PhysicsComponents.hpp>
#include <Kite/PhysicsEngine.hpp>
#include <Kite/PhysicsLayers.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectSerializer.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneDestructionSystem.hpp>
#include <Kite/SceneExtraction.hpp>
#include <Kite/ScenePhysicsBridge.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHITexture.hpp>
#include <Kite/RHI/RHIViewTargets.hpp>
#include "Test_MinimalRenderSettings.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

    bool Check(bool cond, const std::string& msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
        }
        return cond;
    }

    std::shared_ptr<Kite::DestructibleMeshData> MakeTestWallAsset() {
        using namespace Kite;
        FractureRequest req{};
        req.Name = "M70RenderWall";
        req.Mode = FractureMode::BrickMasonry;
        req.BrickGrid = { 6, 6, 1 };
        req.BoundsMin = { -2.5f, 0.0f, -0.25f };
        req.BoundsMax = {  2.5f, 3.0f,  0.25f };
        req.AnchorHeightThreshold = 0.6f;
        req.Seed = 2026u;
        req.CookPhysicsHulls = true;

        auto data = std::make_shared<DestructibleMeshData>();
        std::string err;
        if (!FractureGenerator::Generate(req, *data, &err)) {
            std::cerr << "[FAIL] FractureGenerator failed: " << err << "\n";
            return nullptr;
        }
        return data;
    }

    bool RunCpuTests() {
        using namespace Kite;
        std::cout << "[Suite] Running M70 Wave 3 CPU Tests (DEBRIS Pool, Audio Throttle, DestroyedChunkBits)...\n";
        bool ok = true;

        // 1. ProjectPhysicsSettings default & YAML round-trip check
        {
            const std::filesystem::path tmpProj = std::filesystem::temp_directory_path() / "m70_phys_roundtrip.kiteproj";
            auto proj = std::make_shared<Project>();
            auto& cfg = proj->GetConfig();
            ok &= Check(cfg.PhysicsSettings.MaxActiveDebrisBodies == 128u, "Default MaxActiveDebrisBodies == 128");
            ok &= Check(std::abs(cfg.PhysicsSettings.MaxDebrisLifetimeSec - 12.0f) < 1e-3f, "Default MaxDebrisLifetimeSec == 12");
            ok &= Check(std::abs(cfg.PhysicsSettings.DebrisFadeOutSec - 2.0f) < 1e-3f, "Default DebrisFadeOutSec == 2");
            cfg.Name = "M70PhysTest";
            cfg.PhysicsSettings.MaxActiveDebrisBodies = 64u;
            cfg.PhysicsSettings.MaxDebrisLifetimeSec = 9.5f;
            cfg.PhysicsSettings.DebrisFadeOutSec = 1.5f;
            ProjectSerializer saver(proj);
            ok &= Check(saver.Serialize(tmpProj), "ProjectSerializer::Serialize failed");
            auto loadedProj = std::make_shared<Project>();
            ProjectSerializer loader(loadedProj);
            ok &= Check(loader.Deserialize(tmpProj), "ProjectSerializer::Deserialize failed");
            const auto& loaded = loadedProj->GetConfig();
            ok &= Check(loaded.PhysicsSettings.MaxActiveDebrisBodies == 64u, "Round-trip MaxActiveDebrisBodies");
            ok &= Check(std::abs(loaded.PhysicsSettings.MaxDebrisLifetimeSec - 9.5f) < 1e-3f, "Round-trip MaxDebrisLifetimeSec");
            ok &= Check(std::abs(loaded.PhysicsSettings.DebrisFadeOutSec - 1.5f) < 1e-3f, "Round-trip DebrisFadeOutSec");
            std::error_code ec;
            std::filesystem::remove(tmpProj, ec);
        }

        // 2. M29D DEBRIS broadphase & object-layer collision matrix
        {
            LayerCollisionMatrix matrix{};
            ObjectLayerPairFilterImpl pairFilter(&matrix);
            ObjectVsBroadPhaseLayerFilterImpl bpFilter;

            const JPH::ObjectLayer debris = Layers::Make(BroadPhaseCategory::Debris, 0);
            const JPH::ObjectLayer moving = Layers::Make(BroadPhaseCategory::Moving, 0);
            const JPH::ObjectLayer nonMoving = Layers::Make(BroadPhaseCategory::NonMoving, 0);
            const JPH::ObjectLayer sensor = Layers::Make(BroadPhaseCategory::StaticSensor, 0);

            ok &= Check(!pairFilter.ShouldCollide(debris, debris), "DEBRIS vs DEBRIS must be false");
            ok &= Check(!pairFilter.ShouldCollide(debris, sensor), "DEBRIS vs STATIC_SENSOR must be false");
            ok &= Check(pairFilter.ShouldCollide(debris, nonMoving), "DEBRIS vs NON_MOVING must be true");
            ok &= Check(pairFilter.ShouldCollide(debris, moving), "DEBRIS vs MOVING must be true");
            ok &= Check(!bpFilter.ShouldCollide(debris, BroadPhaseLayers::DEBRIS), "BP DEBRIS vs DEBRIS must be false");
            ok &= Check(!bpFilter.ShouldCollide(debris, BroadPhaseLayers::STATIC_SENSOR), "BP DEBRIS vs STATIC_SENSOR must be false");
            ok &= Check(bpFilter.ShouldCollide(debris, BroadPhaseLayers::NON_MOVING), "BP DEBRIS vs NON_MOVING must be true");
            ok &= Check(bpFilter.ShouldCollide(debris, BroadPhaseLayers::MOVING), "BP DEBRIS vs MOVING must be true");
        }

        // 3. DebrisPool hard cap + FIFO eviction, audio cooldown throttle, DestroyedChunkBits sync
        PhysicsEngine::Init();
        struct PhysGuard {
            ~PhysGuard() {
                PhysicsEngine::Shutdown();
                if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) {
                    JobSystem::Shutdown();
                }
            }
        } pGuard;

        auto wallAsset = MakeTestWallAsset();
        if (!Check(wallAsset != nullptr, "Wall asset generation failed")) return false;

        Scene sceneA;
        PhysicsScene physA;
        auto& dsysA = sceneA.GetDestructionSystem();
        SceneDestructionSystem::DebrisPoolConfig cfg{};
        cfg.MaxActiveDebrisBodies = 8u;
        cfg.MaxDebrisLifetimeSec = 10.0f;
        cfg.DebrisFadeOutSec = 2.0f;
        cfg.MinAudioCooldownSec = 0.08f;
        cfg.MaxAudioBurstsPerFrame = 4u;
        dsysA.SetPoolConfig(cfg);
        dsysA.RegisterAsset("test/wall.kiteasset", wallAsset);

        auto wallA = sceneA.CreateEntity("WallA");
        wallA.GetComponent<TransformComponent>().Translation = { 0.0f, 0.0f, 0.0f };
        auto& dcA = wallA.AddComponent<DestructibleComponent>();
        dcA.DestructibleAssetPath = "test/wall.kiteasset";
        auto& rbA = wallA.AddComponent<RigidBody3D>();
        rbA.MotionType = BodyMotionType::Static;
        auto& csA = wallA.AddComponent<CollisionShape3D>();
        csA.ShapeType = CollisionShapeType::Box;
        csA.HalfExtent = { 2.5f, 1.5f, 0.25f };
        auto& iacA = wallA.AddComponent<PhysicsImpactAudioComponent>();
        iacA.CooldownSeconds = 0.08f;
        sceneA.UpdateWorldTransforms();
        ScenePhysicsBridge::CreateBodyForEntity(sceneA, wallA, &physA);

        uint32_t cbEvents = 0u;
        uint32_t cbAudioOk = 0u;
        dsysA.SetImpactCallback([&](const DestructionImpactEvent& ev) {
            ++cbEvents;
            if (ev.TriggeredAudio) ++cbAudioOk;
        });

        // Fire 10 rapid impacts across wall height without advancing clock past 0.08s
        for (int i = 0; i < 10; ++i) {
            const float x = -2.0f + 0.45f * static_cast<float>(i);
            const float y = 1.2f + 0.25f * static_cast<float>(i % 4);
            dsysA.ApplyPointDamage(sceneA, &physA, wallA, { x, y, 0.0f }, { 0.0f, 0.0f, -1.0f }, 120.0f, 20.0f);
            ok &= Check(dsysA.GetActiveDebrisBodyCount() <= 8u, "DebrisPool cap exceeded (<= 8)");
        }
        ok &= Check(dsysA.GetTotalRecycledBodies() > 0u, "DebrisPool must recycle/evict bodies when cap hit");
        ok &= Check(dsysA.GetTotalAudioTriggers() == 1u, "Audio throttle must allow 1 burst in 0.00s window");
        ok &= Check(dsysA.GetTotalAudioThrottled() >= 9u, "Audio throttle must suppress remaining rapid impacts");
        ok &= Check(iacA.TotalTriggeredCount == 1u && iacA.TotalSuppressedByCooldown >= 1u,
                    "PhysicsImpactAudioComponent counters must reflect destruction throttle");
        ok &= Check(cbEvents > 0u && cbAudioOk == 1u, "Impact callback must fire with throttled audio flag");

        // Advance simulation past cooldown -> next impact may trigger audio
        dsysA.Step(sceneA, &physA, 0.12f);
        dsysA.ApplyPointDamage(sceneA, &physA, wallA, { 0.0f, 2.5f, 0.0f }, { 0.0f, 0.0f, -1.0f }, 120.0f, 20.0f);
        ok &= Check(dsysA.GetTotalAudioTriggers() == 2u, "Audio must trigger again after cooldown expires");

        // Compact DestroyedChunkBits round-trip & late-join parity
        const auto maskBytes = dcA.SerializeDestroyedMask();
        ok &= Check(!maskBytes.empty() && maskBytes.size() <= 16u, "DestroyedChunkBits must be compact (<= 16 B for <= 128 chunks)");
        const float ratioA = dcA.RuntimeIntactRatio;

        Scene sceneB;
        PhysicsScene physB;
        auto& dsysB = sceneB.GetDestructionSystem();
        dsysB.RegisterAsset("test/wall.kiteasset", wallAsset);
        auto wallB = sceneB.CreateEntity("WallB");
        wallB.GetComponent<TransformComponent>().Translation = { 0.0f, 0.0f, 0.0f };
        auto& dcB = wallB.AddComponent<DestructibleComponent>();
        dcB.DestructibleAssetPath = "test/wall.kiteasset";
        sceneB.UpdateWorldTransforms();
        dcB.ApplyDestroyedMask(maskBytes.data(), maskBytes.size());
        ok &= Check(dsysB.ApplyDestroyedChunkMask(sceneB, &physB, wallB), "ApplyDestroyedChunkMask failed");
        ok &= Check(std::abs(dcB.RuntimeIntactRatio - ratioA) < 1e-4f, "Late-join intact ratio must match source wall");
        for (uint32_t i = 0; i < static_cast<uint32_t>(wallAsset->Chunks.size()); ++i) {
            ok &= Check(dcB.IsChunkDestroyed(i) == dcA.IsChunkDestroyed(i), "DestroyedChunkBits mismatch at chunk " + std::to_string(i));
        }

        const uint64_t vfxChips = dsysA.GetTotalVfxChipsSpawned();
        const size_t scorchCount = dsysA.GetActiveScorchDecalCount();
        ok &= Check(vfxChips >= 50u, "Impact must spawn >= 50 VFX mesh micro-debris chips automatically");
        ok &= Check(scorchCount > 0u && scorchCount <= 16u, "Impact must spawn bounded scorch DecalVolumeComponent (1..16)");

        // Stage 2.5: Fast flying debris trailing dust + molten laser-cut scorch decal cooldown
        for (int s = 0; s < 12; ++s) {
            physA.Step(1.0f / 60.0f);
            dsysA.Step(sceneA, &physA, 1.0f / 60.0f);
        }
        DestructionFieldDesc cut{};
        cut.Kind = DestructionFieldKind::CuttingBeam;
        cut.Origin = { -2.5f, 1.4f, 0.0f };
        cut.TargetOrDirection = { 2.5f, 1.4f, 0.0f };
        cut.Radius = 0.7f;
        cut.StrainMagnitude = 220.0f;
        cut.ForceMagnitude = 10.0f;
        dsysA.ApplyField(sceneA, &physA, cut);
        for (int s = 0; s < 12; ++s) {
            physA.Step(1.0f / 60.0f);
            dsysA.Step(sceneA, &physA, 1.0f / 60.0f);
        }
        ok &= Check(dsysA.GetTotalTrailDustBursts() > 0ull, "Fast flying debris must emit trailing dust puffs");
        ok &= Check(dsysA.GetActiveScorchDecalCount() <= 16u, "Molten scorch decals must stay bounded <= 16");

        dsysA.Clear(&physA);
        dsysB.Clear(&physB);
        ok &= Check(dsysA.GetActiveScorchDecalCount() == 0u, "Clear() must remove transient scorch decals");
        std::cout << "[Metric] CPU recycled=" << dsysA.GetTotalRecycledBodies()
                  << " audioTrig=" << dsysA.GetTotalAudioTriggers()
                  << " audioThrottled=" << dsysA.GetTotalAudioThrottled()
                  << " vfxChips=" << vfxChips
                  << " scorchDecals=" << scorchCount
                  << " maskBytes=" << maskBytes.size() << " ratioA=" << ratioA << "\n";
        return ok;
    }

    double ComputePSNR_RGBA8(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
        if (a.size() != b.size() || a.empty()) return 0.0;
        double mseSum = 0.0;
        for (size_t i = 0u; i < a.size(); ++i) {
            for (int c = 0; c < 3; ++c) {
                const double va = static_cast<double>((a[i] >> (c * 8)) & 0xFFu);
                const double vb = static_cast<double>((b[i] >> (c * 8)) & 0xFFu);
                const double d = va - vb;
                mseSum += d * d;
            }
        }
        const double mse = mseSum / (static_cast<double>(a.size()) * 3.0);
        if (mse <= 1e-9) return 99.0;
        return 10.0 * std::log10((255.0 * 255.0) / mse);
    }

    double MeanLuma(const std::vector<uint32_t>& px) {
        if (px.empty()) return 0.0;
        double sum = 0.0;
        for (uint32_t p : px) {
            sum += 0.2126 * (p & 0xFFu) + 0.7152 * ((p >> 8) & 0xFFu) + 0.0722 * ((p >> 16) & 0xFFu);
        }
        return sum / static_cast<double>(px.size());
    }

    bool ReadbackRGBA8(Kite::RHI::RHIDevice& device,
                       Kite::RHI::RHITexture& tex,
                       Kite::RHI::RHIResourceLayout curLayout,
                       uint32_t w,
                       uint32_t h,
                       std::vector<uint32_t>& outPixels) {
        using namespace Kite::RHI;
        const uint64_t rowPitch = (static_cast<uint64_t>(w) * 4ull + 255ull) & ~255ull;
        RHIBuffer rb;
        RHIBufferDesc rbDesc{};
        rbDesc.Size = rowPitch * h;
        rbDesc.Usage = RHIBufferUsage::None;
        rbDesc.MemoryLocation = RHIMemoryLocation::HostReadback;
        rbDesc.DebugName = "M70_Readback";
        if (!rb.Init(rbDesc)) return false;

        RHICommandBuffer cmd;
        if (!cmd.Init() || !cmd.Begin()) return false;
        if (curLayout != RHIResourceLayout::CopySource) {
            cmd.TransitionTexture(tex.GetNative(), curLayout, RHIResourceLayout::CopySource);
        }
        nri::TextureDataLayoutDesc dl{};
        dl.rowPitch = static_cast<uint32_t>(rowPitch);
        dl.slicePitch = static_cast<uint32_t>(rowPitch * h);
        nri::TextureRegionDesc region{};
        region.width = static_cast<nri::Dim_t>(w);
        region.height = static_cast<nri::Dim_t>(h);
        region.depth = 1u;
        cmd.ReadbackTextureToBuffer(*rb.GetNative(), dl, *tex.GetNative(), region);
        if (curLayout != RHIResourceLayout::CopySource) {
            cmd.TransitionTexture(tex.GetNative(), RHIResourceLayout::CopySource, curLayout);
        }
        if (!cmd.End() || !cmd.Submit() || !device.WaitIdle()) return false;

        const auto* mapped = static_cast<const uint8_t*>(rb.Map());
        if (!mapped) return false;
        outPixels.resize(static_cast<size_t>(w) * h);
        for (uint32_t y = 0u; y < h; ++y) {
            std::memcpy(&outPixels[static_cast<size_t>(y) * w],
                        mapped + static_cast<size_t>(y) * rowPitch,
                        static_cast<size_t>(w) * 4u);
        }
        rb.Unmap();
        return true;
    }

    struct GpuResult {
        bool Ok = false;
        std::vector<uint32_t> Intact;
        std::vector<uint32_t> Breached;
    };

    GpuResult RunGpuBackend(Kite::RHI::RHIType backend,
                            const std::shared_ptr<Kite::DestructibleMeshData>& wallAsset) {
        using namespace Kite;
        using namespace Kite::RHI;
        GpuResult res{};
        const char* tag = (backend == RHIType::Vulkan) ? "Vulkan" : "D3D12";
        std::cout << "[Suite] Running M70 GPU Tests (" << tag << ")...\n";

        auto& device = RHIDevice::Get();
        RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = backend;
        devDesc.AllowFallback = false;
        devDesc.Headless = true;
        devDesc.EnableValidation = true;
        if (!device.Init(devDesc)) {
            res.Ok = Check(false, std::string(tag) + ": RHIDevice::Init failed");
            return res;
        }
        struct DeviceGuard {
            ~DeviceGuard() {
                RHIBindlessRegistry::Get().Shutdown();
                RHIPipelineCache::Get().Clear();
                RHIDevice::Get().Shutdown();
                if (RHIShaderCompiler::Get().IsInitialized()) {
                    RHIShaderCompiler::Get().Shutdown();
                }
            }
        } dGuard;

        bool ok = true;
        const uint32_t kW = 128u, kH = 128u;
        {
            RHISceneRenderer renderer;
            if (!renderer.Init(device, false)) {
                res.Ok = Check(false, std::string(tag) + ": RHISceneRenderer::Init failed");
                return res;
            }
            struct RendererGuard {
                RHIDevice* Dev;
                RHISceneRenderer* R;
                ~RendererGuard() {
                    if (Dev) Dev->WaitIdle();
                    if (R) R->Shutdown();
                }
            } rGuard{ &device, &renderer };

            RHITexture col, dep;
            auto colDesc = RHITextureDesc::RenderTarget2D(kW, kH, RHITextureFormat::RGBA8_UNORM, "M70_Color");
            colDesc.Usage = colDesc.Usage | RHITextureUsage::CopySource | RHITextureUsage::ShaderResource;
            auto depDesc = RHITextureDesc::DepthStencil2D(kW, kH, RHITextureFormat::D32_FLOAT, "M70_Depth");
            ok &= Check(col.Init(colDesc) && dep.Init(depDesc), std::string(tag) + ": target init failed");

            auto vt = std::make_shared<RHIViewTargets>();
            RHIViewTargetDesc vtDesc{};
            vtDesc.Width = kW;
            vtDesc.Height = kH;
            vtDesc.ColorFormat = RHITextureFormat::RGBA8_UNORM;
            vtDesc.DepthFormat = RHITextureFormat::D32_FLOAT;
            vtDesc.Samples = 1u;
            vtDesc.HistoryCount = 2u;
            vtDesc.OwnPrimary = false;
            ok &= Check(vt->Configure(vtDesc, &col, &dep), std::string(tag) + ": RHIViewTargets::Configure failed");

            SceneRenderSettings settings = Kite::TestSupport::MakeMinimalRenderSettings();
            settings.GeometryRouteMode = GeometryVisibilityMode::CPUForward;
            settings.EnableShadows = false;
            settings.EnableSkybox = false;

            Scene scene;
            PhysicsScene phys;
            scene.GetDestructionSystem().RegisterAsset("test/wall.kiteasset", wallAsset);

            auto wallEnt = scene.CreateEntity("GPUWall");
            auto& tc = wallEnt.GetComponent<TransformComponent>();
            tc.Translation = { 0.0f, 1.5f, 0.0f };
            tc.Scale = { 5.0f, 3.0f, 0.5f };
            auto& mc = wallEnt.AddComponent<MeshInstance3D>();
            mc.AssetPath = "builtin://cube";
            mc.RHIMeshAsset = RHIMesh::CreateCube(1.0f);
            mc.Color1 = { 0.72f, 0.70f, 0.66f, 1.0f };
            auto& dc = wallEnt.AddComponent<DestructibleComponent>();
            dc.DestructibleAssetPath = "test/wall.kiteasset";
            auto lightEnt = scene.CreateEntity("DirLight");
            lightEnt.GetComponent<TransformComponent>().Rotation = glm::quat(glm::vec3(-0.6f, 0.4f, 0.0f));
            auto& dl = lightEnt.AddComponent<DirectionalLightComponent>();
            dl.Intensity = 3.0f;
            dl.Color = { 1.0f, 0.98f, 0.95f };
            scene.UpdateWorldTransforms();

            PerspectiveCamera cam;
            cam.SetPerspective(55.0f, 1.0f, 0.1f, 100.0f);
            cam.SetPosition({ 0.0f, 1.5f, 6.0f });
            cam.SetRotation({ 0.0f, 0.0f, 0.0f });

            SceneExtractionOptions opts{};
            opts.Settings = &settings;
            opts.CameraOverride = &cam;
            opts.UpdateTransforms = false;

            auto captureFrame = [&](std::vector<uint32_t>& outPx) -> bool {
                RenderWorld rw = ExtractRenderWorld(scene, opts);
                renderer.RenderWorldView(rw, cam, &col, &dep, settings, nullptr, vt, true);
                if (!device.WaitIdle() || !renderer.WasLastRenderSuccessful()) return false;
                return ReadbackRGBA8(device, col, RHIResourceLayout::ShaderResource, kW, kH, outPx);
            };

            ok &= Check(captureFrame(res.Intact), std::string(tag) + ": intact capture failed");
            ok &= Check(scene.GetDestructionSystem().ApplyRadialDamage(
                            scene, &phys, { 0.0f, 1.5f, 0.0f }, 1.6f, 180.0f, 25.0f, 1.0f) > 0u,
                        std::string(tag) + ": ApplyRadialDamage detached 0 chunks");
            for (int i = 0; i < 6; ++i) {
                phys.Step(1.0f / 60.0f);
                scene.GetDestructionSystem().Step(scene, &phys, 1.0f / 60.0f);
            }
            // Also switch wall translation to bottom-origin to match FractureGenerator bounds [0..3]
            tc.Translation = { 0.0f, 0.0f, 0.0f };
            scene.UpdateWorldTransforms();

            // Regression check: simulate RenderWorker thread where CanCreateResources() is false during extraction.
            struct DeferGuard {
                ~DeferGuard() { Kite::SetForceDeferDestructionMeshUploadForTest(false); }
            };
            {
                DeferGuard deferGuard;
                Kite::ClearDestructionMeshCacheForTest();
                Kite::SetForceDeferDestructionMeshUploadForTest(true);
                RenderWorld rw = ExtractRenderWorld(scene, opts);
                ok &= Check(rw.PendingProceduralResources != nullptr,
                            std::string(tag) + ": deferred destruction payload missing");
                ok &= Check(!rw.Meshes.empty(),
                            std::string(tag) + ": deferred destruction emitted 0 meshes");
                ok &= Check(ResolveRenderWorldResources(rw) && rw.ErrorMessage.empty(),
                            std::string(tag) + ": ResolveRenderWorldResources failed for deferred chunks: " + rw.ErrorMessage);
                size_t destructibleCount = 0u;
                for (const auto& meshRec : rw.MeshTable) {
                    if (meshRec.MeshURI.rfind("destructible://", 0u) == 0u) {
                        ++destructibleCount;
                        ok &= Check(meshRec.NativeMesh && meshRec.NativeMesh->IsValid() &&
                                    meshRec.NativeView && meshRec.NativeView->IsValid(),
                                    std::string(tag) + ": deferred chunk missing native mesh after resolve");
                    }
                }
                ok &= Check(destructibleCount > 0u,
                            std::string(tag) + ": no destructible:// mesh entries found after deferred resolve");
                renderer.RenderWorldView(rw, cam, &col, &dep, settings, nullptr, vt, true);
                ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful(),
                            std::string(tag) + ": breached deferred render failed");
                ok &= Check(ReadbackRGBA8(device, col, RHIResourceLayout::ShaderResource, kW, kH, res.Breached),
                            std::string(tag) + ": breached capture failed");
            }

            const double intactLuma = MeanLuma(res.Intact);
            const double breachLuma = MeanLuma(res.Breached);
            const double deltaPsnr = ComputePSNR_RGBA8(res.Intact, res.Breached);
            std::cout << "[Metric] " << tag << " intactLuma=" << intactLuma
                      << " breachLuma=" << breachLuma
                      << " intactVsBreachPSNR=" << deltaPsnr << " dB\n";
            ok &= Check(intactLuma > 1.0 && breachLuma > 1.0, std::string(tag) + ": black frame");
            ok &= Check(deltaPsnr < 35.0, std::string(tag) + ": intact vs breached delta too small");

            scene.GetDestructionSystem().Clear(&phys);
        }
        res.Ok = ok;
        return res;
    }

    uint32_t PngCrc32(const uint8_t* data, size_t len) {
        uint32_t crc = 0xFFFFFFFFu;
        for (size_t i = 0; i < len; ++i) {
            crc ^= data[i];
            for (int b = 0; b < 8; ++b) crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
        return crc ^ 0xFFFFFFFFu;
    }

    bool WriteUncompressedPngRGBA8(const std::filesystem::path& path, uint32_t w, uint32_t h, const std::vector<uint32_t>& px) {
        if (w == 0u || h == 0u || px.size() < size_t(w) * h) return false;
        std::vector<uint8_t> raw;
        raw.reserve(size_t(h) * (1u + size_t(w) * 4u));
        for (uint32_t y = 0u; y < h; ++y) {
            raw.push_back(0u);
            for (uint32_t x = 0u; x < w; ++x) {
                const uint32_t c = px[size_t(y) * w + x];
                raw.push_back(static_cast<uint8_t>(c & 0xFFu));
                raw.push_back(static_cast<uint8_t>((c >> 8) & 0xFFu));
                raw.push_back(static_cast<uint8_t>((c >> 16) & 0xFFu));
                raw.push_back(255u);
            }
        }
        uint32_t s1 = 1u, s2 = 0u;
        for (uint8_t b : raw) { s1 = (s1 + b) % 65521u; s2 = (s2 + s1) % 65521u; }
        std::vector<uint8_t> zdata;
        zdata.push_back(0x78u); zdata.push_back(0x01u);
        size_t off = 0u;
        while (off < raw.size()) {
            const size_t n = std::min<size_t>(65535u, raw.size() - off);
            const bool last = (off + n >= raw.size());
            zdata.push_back(last ? 1u : 0u);
            zdata.push_back(static_cast<uint8_t>(n & 0xFFu));
            zdata.push_back(static_cast<uint8_t>((n >> 8) & 0xFFu));
            const uint16_t nn = static_cast<uint16_t>(~n);
            zdata.push_back(static_cast<uint8_t>(nn & 0xFFu));
            zdata.push_back(static_cast<uint8_t>((nn >> 8) & 0xFFu));
            zdata.insert(zdata.end(), raw.begin() + static_cast<std::ptrdiff_t>(off), raw.begin() + static_cast<std::ptrdiff_t>(off + n));
            off += n;
        }
        const uint32_t adler = (s2 << 16) | s1;
        for (int s = 24; s >= 0; s -= 8) zdata.push_back(static_cast<uint8_t>((adler >> s) & 0xFFu));

        std::vector<uint8_t> out{ 0x89u,'P','N','G',0x0Du,0x0Au,0x1Au,0x0Au };
        auto putBE = [&](uint32_t v) {
            for (int s = 24; s >= 0; s -= 8) out.push_back(static_cast<uint8_t>((v >> s) & 0xFFu));
        };
        auto putChunk = [&](const char tag[4], const uint8_t* d, size_t sz) {
            putBE(static_cast<uint32_t>(sz));
            const size_t tOff = out.size();
            out.insert(out.end(), tag, tag + 4);
            if (sz) out.insert(out.end(), d, d + sz);
            putBE(PngCrc32(out.data() + tOff, 4u + sz));
        };
        uint8_t ihdr[13]{
            static_cast<uint8_t>((w >> 24) & 0xFFu), static_cast<uint8_t>((w >> 16) & 0xFFu),
            static_cast<uint8_t>((w >> 8) & 0xFFu), static_cast<uint8_t>(w & 0xFFu),
            static_cast<uint8_t>((h >> 24) & 0xFFu), static_cast<uint8_t>((h >> 16) & 0xFFu),
            static_cast<uint8_t>((h >> 8) & 0xFFu), static_cast<uint8_t>(h & 0xFFu),
            8u, 6u, 0u, 0u, 0u
        };
        putChunk("IHDR", ihdr, 13u);
        putChunk("IDAT", zdata.data(), zdata.size());
        putChunk("IEND", nullptr, 0u);
        std::filesystem::create_directories(path.parent_path());
        std::ofstream f(path, std::ios::binary);
        if (!f) return false;
        f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
        return f.good();
    }

    bool CaptureControlRigWallPreview(const std::filesystem::path& outDir) {
        using namespace Kite;
        using namespace Kite::RHI;
        const std::filesystem::path contentRoot = std::filesystem::path(KITE_SOURCE_DIR) / "Samples" / "ControlRig" / "Content";
        const std::filesystem::path wallDslPath = contentRoot / "destruction" / "DEST_ConcreteWall.kiteasset";
        if (!std::filesystem::exists(wallDslPath)) {
            std::cerr << "[FAIL] Preview missing asset: " << wallDslPath.string() << "\n";
            return false;
        }
        FileSystem::SetAssetDirectory(contentRoot);
        auto wallAsset = std::make_shared<DestructibleMeshData>();
        std::string err;
        const std::string dsl = FileSystem::ReadTextFile(wallDslPath);
        if (!wallAsset->DeserializeAssetDSL(dsl, &err) ||
            !wallAsset->LoadFracBin(wallDslPath.parent_path() / wallAsset->FracBinPath, &err)) {
            std::cerr << "[FAIL] Preview failed loading DEST_ConcreteWall: " << err << "\n";
            return false;
        }

        auto& device = RHIDevice::Get();
        RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = RHIType::Direct3D12;
        devDesc.AllowFallback = true;
        devDesc.Headless = true;
        devDesc.EnableValidation = true;
        if (!device.Init(devDesc)) return false;
        struct DeviceGuard {
            ~DeviceGuard() {
                RHIBindlessRegistry::Get().Shutdown();
                RHIPipelineCache::Get().Clear();
                RHIDevice::Get().Shutdown();
                if (RHIShaderCompiler::Get().IsInitialized()) RHIShaderCompiler::Get().Shutdown();
            }
        } dGuard;

        const uint32_t kW = 512u, kH = 512u;
        RHISceneRenderer renderer;
        if (!renderer.Init(device, false)) return false;
        struct RendererGuard {
            RHIDevice* Dev; RHISceneRenderer* R;
            ~RendererGuard() { if (Dev) Dev->WaitIdle(); if (R) R->Shutdown(); }
        } rGuard{ &device, &renderer };

        RHITexture col, dep;
        auto colDesc = RHITextureDesc::RenderTarget2D(kW, kH, RHITextureFormat::RGBA8_UNORM, "M70_PreviewColor");
        colDesc.Usage = colDesc.Usage | RHITextureUsage::CopySource | RHITextureUsage::ShaderResource;
        auto depDesc = RHITextureDesc::DepthStencil2D(kW, kH, RHITextureFormat::D32_FLOAT, "M70_PreviewDepth");
        if (!col.Init(colDesc) || !dep.Init(depDesc)) return false;
        auto vt = std::make_shared<RHIViewTargets>();
        RHIViewTargetDesc vtDesc{};
        vtDesc.Width = kW; vtDesc.Height = kH;
        vtDesc.ColorFormat = RHITextureFormat::RGBA8_UNORM;
        vtDesc.DepthFormat = RHITextureFormat::D32_FLOAT;
        vtDesc.Samples = 1u; vtDesc.HistoryCount = 2u; vtDesc.OwnPrimary = false;
        if (!vt->Configure(vtDesc, &col, &dep)) return false;

        SceneRenderSettings settings = Kite::TestSupport::MakeMinimalRenderSettings();
        settings.GeometryRouteMode = GeometryVisibilityMode::CPUForward;
        settings.EnableShadows = false;
        settings.EnableSkybox = false;
        settings.EnableToneMapping = false;

        Scene scene;
        PhysicsScene phys;
        scene.GetDestructionSystem().RegisterAsset("destruction/DEST_ConcreteWall.kiteasset", wallAsset);

        // Floor
        auto floorEnt = scene.CreateEntity("Floor");
        floorEnt.GetComponent<TransformComponent>().Translation = { 0.0f, -0.5f, 0.0f };
        floorEnt.GetComponent<TransformComponent>().Scale = { 40.0f, 1.0f, 40.0f };
        auto& fmc = floorEnt.AddComponent<MeshInstance3D>();
        fmc.AssetPath = "builtin://cube";
        fmc.RHIMeshAsset = RHIMesh::CreateCube(1.0f);
        fmc.Color1 = { 0.48f, 0.47f, 0.45f, 1.0f };
        fmc.Color2 = { 0.36f, 0.35f, 0.34f, 1.0f };
        fmc.PatternMode = 1;
        fmc.TileScale = 20.0f;
        floorEnt.AddComponent<RigidBody3D>().MotionType = BodyMotionType::Static;
        auto& fcol = floorEnt.AddComponent<CollisionShape3D>();
        fcol.ShapeType = CollisionShapeType::Box;
        fcol.HalfExtent = { 0.5f, 0.5f, 0.5f };

        // Real DEST_ConcreteWall with matching exterior material
        auto wallEnt = scene.CreateEntity("ConcreteWall");
        wallEnt.GetComponent<TransformComponent>().Translation = { 0.0f, 1.75f, 0.0f };
        wallEnt.GetComponent<TransformComponent>().Scale = { 6.0f, 3.5f, 0.5f };
        auto& wmc = wallEnt.AddComponent<MeshInstance3D>();
        wmc.AssetPath = "builtin://cube";
        wmc.RHIMeshAsset = RHIMesh::CreateCube(1.0f);
        auto& wmat = wallEnt.AddComponent<MaterialComponent>();
        wmat.AssetPath = "materials/M_Concrete_Exterior.kiteasset";
        wmat.AlbedoColor = { 0.92f, 0.91f, 0.89f, 1.0f };
        wmat.Roughness = 1.0f; wmat.Metallic = 1.0f;
        wmat.UVScale = { 3.0f, 1.75f };
        auto& wdc = wallEnt.AddComponent<DestructibleComponent>();
        wdc.DestructibleAssetPath = "destruction/DEST_ConcreteWall.kiteasset";
        wdc.ThresholdL0 = 25.0f; wdc.ThresholdL1 = 45.0f;

        auto lightEnt = scene.CreateEntity("Sun");
        lightEnt.GetComponent<TransformComponent>().Rotation = glm::quat(glm::vec3(-0.48f, 0.85f, 0.0f));
        auto& dl = lightEnt.AddComponent<DirectionalLightComponent>();
        dl.Intensity = 1.05f; dl.Color = { 1.0f, 0.96f, 0.90f };
        scene.UpdateWorldTransforms();
        scene.OnRuntimeStart(&phys);

        // Slight 3/4 view to inspect front exterior AND rough 3D interior fracture thickness!
        PerspectiveCamera cam;
        cam.SetPerspective(48.0f, 1.0f, 0.1f, 100.0f);
        cam.SetPosition({ 3.1f, 2.5f, 7.2f });
        cam.SetRotation({ -7.0f, 23.0f, 0.0f });

        SceneExtractionOptions opts{};
        opts.Settings = &settings;
        opts.CameraOverride = &cam;
        opts.UpdateTransforms = false;

        std::vector<uint32_t> px;
        const uint32_t detached = scene.GetDestructionSystem().ApplyRadialDamage(
            scene, &phys, { 0.0f, 1.95f, 0.15f }, 1.65f, 150.0f, 16.0f, 1.4f);
        std::cout << "[Preview] detached=" << detached
                  << " intactRatio=" << wdc.RuntimeIntactRatio
                  << " isFractured=" << wdc.IsFractured
                  << " activeBodies=" << scene.GetDestructionSystem().GetActiveDebrisBodyCount()
                  << " chunks=" << wallAsset->Chunks.size() << "\n";
        for (int s = 0; s < 35; ++s) {
            phys.Step(1.0f / 60.0f);
            scene.GetDestructionSystem().Step(scene, &phys, 1.0f / 60.0f);
        }
        Kite::ClearDestructionMeshCacheForTest();
        RenderWorld rw = ExtractRenderWorld(scene, opts);
        ResolveRenderWorldResources(rw);
        size_t destMeshCount = 0u;
        size_t validMatCount = 0u;
        for (const auto& mr : rw.MeshTable) {
            if (mr.MeshURI.rfind("destructible://", 0u) == 0u) ++destMeshCount;
        }
        for (const auto& mat : rw.MaterialTable) {
            if (mat.RHIMaterialAsset) ++validMatCount;
        }
        std::cout << "[Preview] meshes=" << rw.Meshes.size()
                  << " destructibleMeshes=" << destMeshCount
                  << " validRHIMats=" << validMatCount << "\n";
        renderer.RenderWorldView(rw, cam, &col, &dep, settings, nullptr, vt, true);
        if (!device.WaitIdle() || !renderer.WasLastRenderSuccessful()) return false;
        if (!ReadbackRGBA8(device, col, RHIResourceLayout::ShaderResource, kW, kH, px)) return false;

        scene.OnRuntimeStop(&phys);
        bool okWall = WriteUncompressedPngRGBA8(outDir / "breach_preview.png", kW, kH, px);

        // Also render CSG-fractured concave windowed concrete bunker arch (bunker_arch_breach.png)
        const std::filesystem::path archDslPath = contentRoot / "destruction" / "DEST_ConcreteArchBunker.kiteasset";
        if (std::filesystem::exists(archDslPath)) {
            auto archAsset = std::make_shared<DestructibleMeshData>();
            std::string archErr;
            const std::string archDsl = FileSystem::ReadTextFile(archDslPath);
            if (archAsset->DeserializeAssetDSL(archDsl, &archErr) &&
                archAsset->LoadFracBin(archDslPath.parent_path() / archAsset->FracBinPath, &archErr)) {
                Scene archScene;
                PhysicsScene archPhys;
                archScene.GetDestructionSystem().RegisterAsset("destruction/DEST_ConcreteArchBunker.kiteasset", archAsset);

                auto aFloor = archScene.CreateEntity("Floor");
                aFloor.GetComponent<TransformComponent>().Translation = { 0.0f, -0.5f, 0.0f };
                aFloor.GetComponent<TransformComponent>().Scale = { 40.0f, 1.0f, 40.0f };
                auto& afmc = aFloor.AddComponent<MeshInstance3D>();
                afmc.AssetPath = "builtin://cube"; afmc.RHIMeshAsset = RHIMesh::CreateCube(1.0f);
                afmc.Color1 = { 0.48f, 0.47f, 0.45f, 1.0f }; afmc.Color2 = { 0.36f, 0.35f, 0.34f, 1.0f };
                afmc.PatternMode = 1; afmc.TileScale = 20.0f;
                aFloor.AddComponent<RigidBody3D>().MotionType = BodyMotionType::Static;
                auto& afcol = aFloor.AddComponent<CollisionShape3D>();
                afcol.ShapeType = CollisionShapeType::Box; afcol.HalfExtent = { 0.5f, 0.5f, 0.5f };

                auto archEnt = archScene.CreateEntity("BunkerArch");
                archEnt.GetComponent<TransformComponent>().Translation = { 0.0f, 1.9f, 0.0f };
                archEnt.GetComponent<TransformComponent>().Scale = { 1.0f, 1.0f, 1.0f };
                auto& amc = archEnt.AddComponent<MeshInstance3D>();
                amc.AssetPath = "models/SM_ConcreteArchBunker.kiteasset";
                auto& amat = archEnt.AddComponent<MaterialComponent>();
                amat.AssetPath = "materials/M_Concrete_Exterior.kiteasset";
                amat.AlbedoColor = { 0.92f, 0.91f, 0.89f, 1.0f };
                amat.Roughness = 1.0f; amat.Metallic = 1.0f;
                amat.UVScale = { 0.5f, 0.5f };
                auto& adc = archEnt.AddComponent<DestructibleComponent>();
                adc.DestructibleAssetPath = "destruction/DEST_ConcreteArchBunker.kiteasset";
                adc.ThresholdL0 = 25.0f; adc.ThresholdL1 = 45.0f;

                auto aSun = archScene.CreateEntity("Sun");
                aSun.GetComponent<TransformComponent>().Rotation = glm::quat(glm::vec3(-0.48f, 0.85f, 0.0f));
                auto& adl = aSun.AddComponent<DirectionalLightComponent>();
                adl.Intensity = 1.05f; adl.Color = { 1.0f, 0.96f, 0.90f };
                archScene.UpdateWorldTransforms();
                archScene.OnRuntimeStart(&archPhys);

                DestructionFieldDesc cut{};
                cut.Kind = DestructionFieldKind::CuttingBeam;
                cut.Origin = { -2.8f, 3.15f, -0.6f };
                cut.TargetOrDirection = { 1.4f, 3.15f, 0.6f };
                cut.Radius = 0.80f;
                cut.StrainMagnitude = 260.0f;
                cut.ForceMagnitude = 16.0f;
                const DestructionFieldResult archFieldRes = archScene.GetDestructionSystem().ApplyField(archScene, &archPhys, cut);
                std::cout << "[PreviewArch] detached=" << archFieldRes.DetachedChunks
                          << " intactRatio=" << adc.RuntimeIntactRatio
                          << " activeBodies=" << archScene.GetDestructionSystem().GetActiveDebrisBodyCount()
                          << "\n";
                for (int s = 0; s < 35; ++s) {
                    archPhys.Step(1.0f / 60.0f);
                    archScene.GetDestructionSystem().Step(archScene, &archPhys, 1.0f / 60.0f);
                }
                PerspectiveCamera archCam;
                archCam.SetPerspective(48.0f, 1.0f, 0.1f, 100.0f);
                archCam.SetPosition({ 3.2f, 2.7f, 8.0f });
                archCam.SetRotation({ -7.0f, 22.0f, 0.0f });
                SceneExtractionOptions archOpts = opts;
                archOpts.CameraOverride = &archCam;
                Kite::ClearDestructionMeshCacheForTest();
                RenderWorld arw = ExtractRenderWorld(archScene, archOpts);
                ResolveRenderWorldResources(arw);
                renderer.RenderWorldView(arw, archCam, &col, &dep, settings, nullptr, vt, true);
                if (device.WaitIdle() && renderer.WasLastRenderSuccessful()) {
                    std::vector<uint32_t> apx;
                    if (ReadbackRGBA8(device, col, RHIResourceLayout::ShaderResource, kW, kH, apx)) {
                        okWall &= WriteUncompressedPngRGBA8(outDir / "bunker_arch_breach.png", kW, kH, apx);
                        std::cout << "[PASS] Saved bunker_arch_breach.png\n";
                    }
                }
                archScene.OnRuntimeStop(&archPhys);
            }
        }
        return okWall;
    }

} // namespace

int main(int argc, char** argv) {
    bool runGpu = false;
    std::string savePngDir;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--gpu") runGpu = true;
        else if (std::string(argv[i]) == "--save-png" && i + 1 < argc) savePngDir = argv[++i];
    }

    if (!runGpu) {
        const bool ok = RunCpuTests();
        std::cout << (ok ? "[PASS] KiteM70PhysicsAndRenderTests (CPU)\n" : "[FAIL] KiteM70PhysicsAndRenderTests (CPU)\n");
        return ok ? 0 : 1;
    }

    Kite::PhysicsEngine::Init();
    struct PhysGuard {
        ~PhysGuard() {
            Kite::PhysicsEngine::Shutdown();
            if (Kite::JobSystem::IsInitialized() && Kite::JobSystem::IsMainThread()) {
                Kite::JobSystem::Shutdown();
            }
        }
    } pGuard;

    if (!savePngDir.empty()) {
        const bool pOk = CaptureControlRigWallPreview(savePngDir);
        std::cout << (pOk ? "[PASS] Saved breach_preview.png\n" : "[FAIL] Failed saving breach_preview.png\n");
        return pOk ? 0 : 1;
    }

    auto wallAsset = MakeTestWallAsset();
    if (!Check(wallAsset != nullptr, "GPU wall asset generation failed")) return 1;

    const GpuResult dx = RunGpuBackend(Kite::RHI::RHIType::Direct3D12, wallAsset);
    const GpuResult vk = RunGpuBackend(Kite::RHI::RHIType::Vulkan, wallAsset);
    bool ok = dx.Ok && vk.Ok;
    if (ok) {
        const double parityPsnr = ComputePSNR_RGBA8(dx.Breached, vk.Breached);
        std::cout << "[Metric] D3D12-vs-Vulkan Breached PSNR = " << parityPsnr << " dB\n";
        ok &= Check(parityPsnr >= 40.0, "D3D12 vs Vulkan breached PSNR < 40 dB");
    }
    std::cout << (ok ? "[PASS] KiteM70PhysicsAndRenderTests (GPU)\n" : "[FAIL] KiteM70PhysicsAndRenderTests (GPU)\n");
    return ok ? 0 : 1;
}
