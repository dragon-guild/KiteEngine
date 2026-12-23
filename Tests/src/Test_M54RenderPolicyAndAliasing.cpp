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
#include <Kite/Log.hpp>
#include <Kite/MemoryTelemetry.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RenderContracts.hpp>
#include <Kite/RenderRollout.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/RenderWorker.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneExtraction.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIDiagnostics.hpp>
#include <Kite/RHI/RHIFaultInjection.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHITexture.hpp>
#include <Kite/RHI/RHIViewTargets.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace Kite;

bool Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
    }
    return cond;
}

void CleanupEngineSubsystems() {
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

void ResetAllTestTelemetry() {
    MemoryTelemetryRegistry::Get().ResetForTests();
    ViewTargetContract::SetTransientAliasingEnabled(true);
}

bool ParseArgs(std::initializer_list<const char*> args, RenderFeatureRequests& req, std::string& err) {
    std::vector<std::string> storage;
    std::vector<char*> ptrs;
    storage.reserve(args.size());
    ptrs.reserve(args.size());
    for (const char* s : args) {
        storage.emplace_back(s);
        ptrs.push_back(storage.back().data());
    }
    return ParseRenderFeatureArguments(static_cast<int>(ptrs.size()), ptrs.data(), req, err);
}

bool TestCpuRenderPolicyAndContracts() {
    bool ok = true;

    // 1. Default product rollout must match live pipelined RenderWorker + transient aliasing
    {
        RenderFeatureRequests req{};
        std::string err;
        ok &= Check(ParseArgs({ "KiteEditor" }, req, err) && err.empty(),
                    "Default CLI args must parse cleanly");
        ok &= Check(req.Worker && req.TransientAliasing,
                    "Default RenderFeatureRequests must enable Worker and TransientAliasing");
        const auto rollout = EvaluateRenderProductRollout(req);
        ok &= Check(rollout.CanStart && !rollout.FellBack && rollout.Reasons.empty(),
                    "Default rollout must start cleanly with zero fallback reasons");
        ok &= Check(rollout.Worker && rollout.TransientAliasing,
                    "Default rollout must keep Worker=true and TransientAliasing=true");
        ok &= Check(rollout.Summary == "RENDER_PRODUCT_POLICY mode=pipelined worker=on transient_aliasing=on fallback=none",
                    "Default summary mismatch: " + rollout.Summary);
    }

    // 2. --sync-render / --render-thread=sync / --render-worker=off opt-outs & aliasing toggle
    {
        RenderFeatureRequests req{};
        std::string err;
        ok &= Check(ParseArgs({ "KiteEditor", "--sync-render", "--render-transient-aliasing=off" }, req, err),
                    "--sync-render + --render-transient-aliasing=off must parse cleanly");
        const auto rollout = EvaluateRenderProductRollout(req);
        ok &= Check(rollout.CanStart && !rollout.FellBack && !rollout.Worker && !rollout.TransientAliasing,
                    "Opt-out flags must disable Worker and TransientAliasing without fallback error");
        ok &= Check(rollout.Summary == "RENDER_PRODUCT_POLICY mode=synchronous worker=off transient_aliasing=off fallback=none",
                    "Sync opt-out summary mismatch: " + rollout.Summary);
    }

    {
        RenderFeatureRequests req{};
        std::string err;
        ok &= Check(ParseArgs({ "KiteRuntime", "--render-thread=sync" }, req, err) && !req.Worker && req.TransientAliasing,
                    "--render-thread=sync must opt out Worker while keeping TransientAliasing enabled");
    }

    {
        RenderFeatureRequests req{};
        std::string err;
        ok &= Check(!ParseArgs({ "KiteEditor", "--render-parallel-recording=on" }, req, err) && !err.empty(),
                    "Retired --render-parallel-recording flag must be rejected as unknown");
    }

    // 3. ViewTargetContract transient aliasing toggle contract
    {
        ViewTargetContract::SetTransientAliasingEnabled(false);
        ok &= Check(!ViewTargetContract::IsTransientAliasingEnabled(),
                    "ViewTargetContract::SetTransientAliasingEnabled(false) must persist");
        SceneRenderSettings s = TestSupport::MakeMinimalRenderSettings();
        s.EnableGTAO = true;
        s.EnableSSR = true;
        s.EnableBloom = true;
        ViewTargetContract::ViewTargetPolicyInput in{};
        in.Width = 1920u;
        in.Height = 1080u;
        const auto descOff = ViewTargetContract::BuildViewTargetDesc(s, in);
        ok &= Check(!descOff.UseTransientIntermediates,
                    "BuildViewTargetDesc must disable UseTransientIntermediates when transient aliasing policy is off");
        ViewTargetContract::SetTransientAliasingEnabled(true);
        ok &= Check(ViewTargetContract::IsTransientAliasingEnabled(),
                    "ViewTargetContract::SetTransientAliasingEnabled(true) must restore default");
    }

    std::cout << (ok ? "[PASS] TestCpuRenderPolicyAndContracts\n" : "[FAIL] TestCpuRenderPolicyAndContracts\n");
    return ok;
}

bool ReadbackRGBA8(RHI::RHIDevice& device,
                   RHI::RHITexture& tex,
                   RHI::RHIResourceLayout currentLayout,
                   uint32_t width,
                   uint32_t height,
                   std::vector<uint8_t>& outBytes) {
    if (!tex.IsValid() || width == 0u || height == 0u) return false;
    const uint32_t rowBytes = width * 4u;
    const uint32_t rowAlign = std::max<uint32_t>(
        1u, device.GetNRICore().GetDeviceDesc(*device.GetNRIDevice()).memoryAlignment.uploadBufferTextureRow);
    const uint32_t rowPitch = (rowBytes + rowAlign - 1u) & ~(rowAlign - 1u);
    const uint32_t sliceAlign = std::max<uint32_t>(
        1u, device.GetNRICore().GetDeviceDesc(*device.GetNRIDevice()).memoryAlignment.uploadBufferTextureSlice);
    const uint32_t slicePitch = (rowPitch * height + sliceAlign - 1u) & ~(sliceAlign - 1u);

    RHI::RHIBuffer rb;
    RHI::RHIBufferDesc bd{};
    bd.Size = slicePitch;
    bd.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
    bd.DebugName = "M54PolicyReadback";
    if (!rb.Init(bd)) return false;

    RHI::RHICommandBuffer cmd;
    if (!cmd.Init() || !cmd.Begin() || !cmd.KeepAlive(tex.AcquireLease()) || !cmd.KeepAlive(rb.AcquireLease())) {
        return false;
    }
    if (currentLayout != RHI::RHIResourceLayout::CopySource) {
        RHI::RHIBarrierGroup b;
        b.AddTexture(RHI::RHITextureBarrier{
            tex.GetNative(), currentLayout, RHI::RHIResourceLayout::CopySource,
            RHI::RHISubresourceRange{ 0u, 1u, 0u, 1u }
        });
        cmd.PipelineBarrier(b);
    }
    nri::TextureDataLayoutDesc dstLayout{};
    dstLayout.rowPitch = rowPitch;
    dstLayout.slicePitch = slicePitch;
    nri::TextureRegionDesc region{};
    region.width = static_cast<uint16_t>(width);
    region.height = static_cast<uint16_t>(height);
    region.depth = 1u;
    cmd.ReadbackTextureToBuffer(*rb.GetNative(), dstLayout, *tex.GetNative(), region);
    if (!cmd.End() || !cmd.Submit() || !device.WaitIdle()) return false;

    const auto* mapped = static_cast<const uint8_t*>(rb.Map());
    if (!mapped) return false;
    outBytes.clear();
    outBytes.reserve(static_cast<size_t>(rowBytes) * height);
    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t* src = mapped + static_cast<size_t>(y) * rowPitch;
        outBytes.insert(outBytes.end(), src, src + rowBytes);
    }
    rb.Unmap();
    return true;
}

double ComputePSNRRGBA8(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    if (a.size() != b.size() || a.empty()) return 0.0;
    double mse = 0.0;
    uint64_t count = 0;
    for (size_t i = 0; i + 3 < a.size(); i += 4) {
        for (size_t c = 0; c < 3; ++c) {
            const double diff = static_cast<double>(a[i + c]) - static_cast<double>(b[i + c]);
            mse += diff * diff;
            ++count;
        }
    }
    mse /= static_cast<double>(std::max<uint64_t>(1ull, count));
    if (mse <= 1e-9) return 120.0;
    return 10.0 * std::log10((255.0 * 255.0) / mse);
}

struct TestSceneAssets {
    std::shared_ptr<RHI::RHIMesh> Plane;
    std::shared_ptr<RHI::RHIMesh> Cube;
    std::shared_ptr<RHI::RHIMaterial> WallMat;
    std::shared_ptr<RHI::RHIMaterial> FloorMat;
    std::shared_ptr<RHI::RHIMaterial> SubsurfaceMat;

    bool Init() {
        Plane = RHI::RHIMesh::CreatePlane(14.0f, 14.0f);
        Cube = RHI::RHIMesh::CreateCube(1.2f);
        RHI::RHIMaterialDesc wall{};
        wall.Name = "M54Wall";
        wall.ShadingModel = RHI::RHIShadingModel::SolidColor;
        wall.BaseColor = { 0.85f, 0.25f, 0.22f, 1.0f };
        wall.Roughness = 0.28f;
        wall.Metallic = 0.10f;
        WallMat = std::make_shared<RHI::RHIMaterial>(wall);

        RHI::RHIMaterialDesc floor{};
        floor.Name = "M54Floor";
        floor.ShadingModel = RHI::RHIShadingModel::SolidColor;
        floor.BaseColor = { 0.35f, 0.40f, 0.46f, 1.0f };
        floor.Roughness = 0.16f;
        floor.Metallic = 0.22f;
        FloorMat = std::make_shared<RHI::RHIMaterial>(floor);

        RHI::RHIMaterialDesc sss{};
        sss.Name = "M54Skin";
        sss.ShadingModel = RHI::RHIShadingModel::SolidColor;
        sss.BaseColor = { 0.90f, 0.55f, 0.45f, 1.0f };
        sss.Roughness = 0.45f;
        sss.SubsurfaceEnabled = true;
        sss.SubsurfaceRadius = 0.8f;
        SubsurfaceMat = std::make_shared<RHI::RHIMaterial>(sss);

        return Plane && Cube && WallMat && FloorMat && SubsurfaceMat;
    }

    void Populate(Scene& scene) const {
        auto addMesh = [&](const char* name, const glm::vec3& pos, const glm::vec3& rotDeg,
                           const std::shared_ptr<RHI::RHIMesh>& mesh,
                           const std::shared_ptr<RHI::RHIMaterial>& mat) {
            Entity e = scene.CreateEntity(name);
            const entt::entity id = static_cast<entt::entity>(e);
            auto& tc = scene.GetRegistry().get<TransformComponent>(id);
            tc.Translation = pos;
            tc.Rotation = glm::quat(glm::radians(rotDeg));
            auto& mr = scene.GetRegistry().emplace<MeshInstance3D>(id);
            mr.RHIMeshAsset = mesh;
            mr.RHIMaterialAsset = mat;
            scene.MarkTransformDirty(id);
        };

        addMesh("Floor", { 0.0f, -1.2f, -3.5f }, { 0.0f, 0.0f, 0.0f }, Plane, FloorMat);
        addMesh("BackWall", { 0.0f, 1.8f, -5.0f }, { 90.0f, 0.0f, 0.0f }, Plane, WallMat);
        addMesh("CornerCube", { -1.2f, -0.4f, -3.2f }, { 0.0f, 25.0f, 0.0f }, Cube, WallMat);
        addMesh("SkinCube", { 1.1f, -0.4f, -2.9f }, { 0.0f, -20.0f, 0.0f }, Cube, SubsurfaceMat);

        Entity sun = scene.CreateEntity("Sun");
        auto& dl = scene.GetRegistry().emplace<DirectionalLightComponent>(static_cast<entt::entity>(sun));
        dl.Color = { 1.0f, 0.96f, 0.90f };
        dl.Intensity = 3.2f;
        dl.AmbientIntensity = 0.35f;
        dl.Azimuth = 32.0f;
        dl.Elevation = 42.0f;
        dl.CastShadows = false;
        scene.UpdateWorldTransforms();
    }

    void Reset() {
        Plane.reset();
        Cube.reset();
        WallMat.reset();
        FloorMat.reset();
        SubsurfaceMat.reset();
    }
};

struct ResolutionAliasingMetrics {
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    uint64_t UnaliasedBytes = 0ull;
    uint64_t AliasedBytes = 0ull;
    double SavingsPct = 0.0;
    uint32_t AliasEvents = 0u;
    double ParityPSNR = 0.0;
};

struct BackendWave3Metrics {
    std::string Backend;
    ResolutionAliasingMetrics Res1080p;
    ResolutionAliasingMetrics Res1440p;
    uint32_t SoakFrames = 0u;
    int64_t SoakSteadyVramDeltaBytes = 0;
    uint64_t Epoch1 = 0ull;
    uint64_t Epoch2 = 0ull;
    uint64_t NRIErrorCount = 0ull;
    bool Passed = false;
};

bool TestResolutionTransientAliasingAndParity(RHI::RHIType backend,
                                              const char* label,
                                              bool enableValidation,
                                              uint32_t width,
                                              uint32_t height,
                                              ResolutionAliasingMetrics& outMetrics) {
    ResetAllTestTelemetry();
    const uint64_t errBefore = RHI::GetRHIValidationErrorCount();

    auto& device = RHI::RHIDevice::Get();
    RHI::RHIDeviceDesc devDesc{};
    devDesc.PreferredBackend = backend;
    devDesc.AllowFallback = false;
    devDesc.Headless = true;
    devDesc.EnableValidation = enableValidation;
    if (!device.Init(devDesc)) {
        std::cerr << "[WARN] Headless " << label << " unavailable; skipping " << width << "x" << height << "\n";
        return true;
    }
    JobSystem::Init();
    auto& svc = RenderService::Get();
    if (!svc.Init()) {
        CleanupEngineSubsystems();
        return false;
    }

    bool ok = true;
    {
        TestSceneAssets assets;
        ok &= Check(assets.Init(), std::string(label) + ": TestSceneAssets::Init failed");
        Scene scene;
        assets.Populate(scene);
        RenderWorld world;
        ExtractRenderWorldInto(scene, world, {});

        RHI::RHITexture colAliased, depAliased, colRef, depRef;
        auto makeColDesc = [&](const char* name) {
            auto d = RHI::RHITextureDesc::RenderTarget2D(width, height, RHI::RHITextureFormat::RGBA8_UNORM, name);
            d.Usage = d.Usage | RHI::RHITextureUsage::CopySource | RHI::RHITextureUsage::ShaderResource;
            return d;
        };
        auto depDesc = RHI::RHITextureDesc::DepthStencil2D(width, height, RHI::RHITextureFormat::D32_FLOAT, "M54Dep");
        ok &= Check(colAliased.Init(makeColDesc("M54ColAliased")) && depAliased.Init(depDesc) &&
                    colRef.Init(makeColDesc("M54ColRef")) && depRef.Init(depDesc),
                    std::string(label) + ": target init failed");

        PerspectiveCamera cam;
        cam.SetPosition({ 0.0f, 0.25f, 1.4f });
        cam.SetRotation({ -8.0f, 0.0f, 0.0f });
        cam.SetPerspective(55.0f, static_cast<float>(width) / static_cast<float>(height), 0.1f, 80.0f);

        ViewRequest req{};
        req.Kind = RenderViewKind::Main;
        req.Width = width;
        req.Height = height;
        req.Camera = cam;
        req.CameraCut = true;
        req.Settings = TestSupport::MakeMinimalRenderSettings();
        req.Settings.GeometryRouteMode = GeometryVisibilityMode::CPUForward;
        req.Settings.EnableToneMapping = true;
        req.Settings.EnableBloom = true;
        req.Settings.EnableGTAO = true;
        req.Settings.EnableSSR = true;
        req.Settings.EnableSubsurfaceScattering = false;
        req.Settings.EnableVolumetricFog = true;
        req.Settings.EnableTAA = true;
        req.Settings.EnableShadows = false;
        req.Settings.EnableSkybox = false;

        // 1. Canonical transient-aliased ViewTargets (UseTransientIntermediates = true)
        ViewTargetContract::SetTransientAliasingEnabled(true);
        req.ViewTargets = nullptr;
        req.ColorTarget = &colAliased;
        req.DepthTarget = &depAliased;
        req.ViewInstanceKey = 0x540100ull + width;
        const auto resAliased = svc.RenderView(world, req);
        ok &= Check(resAliased.Success, std::string(label) + ": aliased render failed");
        const auto diag = svc.GetSceneRendererForTest()->GetTransientDiagnostics();

        // 2. Persistent committed reference (UseTransientIntermediates = false)
        auto vtRef = std::make_shared<RHI::RHIViewTargets>();
        RHI::RHIViewTargetDesc refDesc{};
        refDesc.Width = width;
        refDesc.Height = height;
        refDesc.HDR = true;
        refDesc.OwnPrimary = false;
        refDesc.UseTransientIntermediates = false;
        refDesc.EnableBloom = true;
        refDesc.EnableGTAO = true;
        refDesc.EnableNormal = true;
        refDesc.EnableScreenStorage = true;
        refDesc.EnableReflectionTerms = true;
        refDesc.EnableHiZ = true;
        refDesc.EnableSubsurface = false;
        refDesc.EnableVolumetricFog = true;
        refDesc.HistoryCount = 2u;
        refDesc.EnableVelocity = true;
        refDesc.EnableReactive = true;
        ok &= Check(vtRef->Configure(refDesc, nullptr, nullptr, RHI::FroxelHistoryPolicy::AllowStaticFog),
                    std::string(label) + ": committed reference ViewTargets configure failed");

        req.ViewTargets = vtRef;
        req.ColorTarget = &colRef;
        req.DepthTarget = &depRef;
        req.ViewInstanceKey = 0x540200ull + width;
        const auto resRef = svc.RenderView(world, req);
        ok &= Check(resRef.Success, std::string(label) + ": committed reference render failed");

        std::vector<uint8_t> pxAliased, pxRef;
        ok &= Check(ReadbackRGBA8(device, colAliased, RHI::RHIResourceLayout::ShaderResource, width, height, pxAliased) &&
                    ReadbackRGBA8(device, colRef, RHI::RHIResourceLayout::ShaderResource, width, height, pxRef),
                    std::string(label) + ": color readback failed");

        const double psnr = ComputePSNRRGBA8(pxAliased, pxRef);
        const double savingsPct = (diag.NativeRequestedBytes > 0ull)
            ? (1.0 - static_cast<double>(diag.AllocatedBackingBytes) / static_cast<double>(diag.NativeRequestedBytes)) * 100.0
            : 0.0;

        outMetrics.Width = width;
        outMetrics.Height = height;
        outMetrics.UnaliasedBytes = diag.NativeRequestedBytes;
        outMetrics.AliasedBytes = diag.AllocatedBackingBytes;
        outMetrics.SavingsPct = savingsPct;
        outMetrics.AliasEvents = diag.AliasEventCount;
        outMetrics.ParityPSNR = psnr;

        std::cout << "[INFO] " << label << " " << width << "x" << height
                  << " transient: unaliased=" << (diag.NativeRequestedBytes / (1024.0 * 1024.0)) << " MB"
                  << " aliased=" << (diag.AllocatedBackingBytes / (1024.0 * 1024.0)) << " MB"
                  << " savings=" << std::fixed << std::setprecision(2) << savingsPct << "%"
                  << " aliasEvents=" << diag.AliasEventCount
                  << " parityPSNR=" << psnr << " dB\n";

        ok &= Check(diag.UsesPlacedMemory && diag.UsesAliasing && diag.AliasEventCount > 0u,
                    std::string(label) + ": transient aliasing not active");
        ok &= Check(savingsPct >= 30.0,
                    std::string(label) + " " + std::to_string(width) + "x" + std::to_string(height) +
                    ": expected >= 30% transient VRAM savings, got " + std::to_string(savingsPct) + "%");
        ok &= Check(psnr >= 45.0,
                    std::string(label) + " " + std::to_string(width) + "x" + std::to_string(height) +
                    ": expected PSNR >= 45 dB, got " + std::to_string(psnr));
        ok &= Check(RHI::GetRHIValidationErrorCount() == errBefore,
                    std::string(label) + ": NRI validation errors during transient parity check");

        vtRef.reset();
        assets.Reset();
    }

    svc.Shutdown();
    CleanupEngineSubsystems();
    return ok;
}

bool TestRenderWorkerAliasingSoakAndRecovery(RHI::RHIType backend,
                                             const char* label,
                                             bool enableValidation,
                                             uint32_t soakFrames,
                                             BackendWave3Metrics& outMetrics) {
    ResetAllTestTelemetry();
    const uint64_t errBefore = RHI::GetRHIValidationErrorCount();
    const std::thread::id mainTid = std::this_thread::get_id();
    bool ok = true;

    const uint32_t W = 1280u;
    const uint32_t H = 720u;
    const uint32_t warmupSampleIdx = (soakFrames >= 200u)
        ? 200u
        : std::min<uint32_t>(std::max<uint32_t>(1u, soakFrames / 2u), 8u);
    uint64_t warmupBackingBytes = 0ull;
    uint64_t finalBackingBytes = 0ull;
    uint64_t warmupBlocksBytes = 0ull;
    uint64_t finalBlocksBytes = 0ull;
    uint64_t epoch1 = 0ull;
    uint64_t epoch2 = 0ull;

    // Part A: Live Pipelined RenderWorker + Transient Aliasing Soak + QueueSubmit DEVICE_LOST injection
    {
        RenderWorker worker;
        RenderWorkerConfig wcfg{};
        wcfg.Device.PreferredBackend = backend;
        wcfg.Device.AllowFallback = false;
        wcfg.Device.Headless = true;
        wcfg.Device.EnableValidation = enableValidation;
        wcfg.QueueCapacity = 2u;
        wcfg.InitializeDevice = true;
        wcfg.AdoptExistingDevice = false;

        if (!worker.Start(wcfg) || !worker.WaitUntilReady(30000u)) {
            worker.Stop();
            CleanupEngineSubsystems();
            std::cerr << "[WARN] Headless " << label << " unavailable in RenderWorker soak; skipping.\n";
            return true;
        }

        TestSceneAssets assets;
        ok &= Check(worker.MarshalToOwnerThread([&] {
            epoch1 = RHI::RHIDevice::Get().GetEpoch();
            (void)assets.Init();
        }), std::string(label) + ": worker asset init failed");
        ok &= Check(assets.Plane && assets.Cube, std::string(label) + ": soak mesh init failed");

        auto scene = std::make_unique<Scene>();
        assets.Populate(*scene);
        SceneExtractionOptions extractOpts{};
        extractOpts.ResolveResources = false;

        uint32_t submitted = 0u;
        uint32_t completed = 0u;
        uint32_t succeeded = 0u;
        bool aliasingVerified = false;

        while (completed < soakFrames && ok) {
            RenderWorkerResult res{};
            while (worker.Poll(res)) {
                ++completed;
                if (res.Result.Success && res.DidMainView) ++succeeded;
            }
            if (submitted < soakFrames) {
                if (worker.GetInFlightCount() >= wcfg.QueueCapacity) {
                    (void)worker.WaitForAvailableSlot(5000u);
                    continue;
                }
                RenderWorkerFrame wf{};
                (void)worker.AcquireRecycledWorld(wf.World);
                ExtractRenderWorldInto(*scene, wf.World, extractOpts);
                const float angle = 0.25f * static_cast<float>(submitted) / static_cast<float>(std::max(1u, soakFrames));
                PerspectiveCamera cam;
                cam.SetPosition({ std::sin(angle) * 1.4f, 0.25f, 1.4f });
                cam.SetRotation({ -8.0f, angle * 12.0f, 0.0f });
                cam.SetPerspective(55.0f, static_cast<float>(W) / static_cast<float>(H), 0.1f, 80.0f);

                wf.Request.Kind = RenderViewKind::Main;
                wf.Request.Width = W;
                wf.Request.Height = H;
                wf.Request.Camera = cam;
                wf.Request.CameraCut = (submitted == 0u);
                wf.Request.ViewInstanceKey = 0x540300ull;
                wf.Request.Settings = TestSupport::MakeMinimalRenderSettings();
                wf.Request.Settings.GeometryRouteMode = GeometryVisibilityMode::CPUForward;
                wf.Request.Settings.EnableToneMapping = true;
                wf.Request.Settings.EnableBloom = true;
                wf.Request.Settings.EnableGTAO = true;
                wf.Request.Settings.EnableSSR = true;
                wf.Request.Settings.EnableVolumetricFog = true;
                wf.Request.Settings.EnableTAA = false;
                wf.Request.Settings.EnableShadows = false;
                wf.Request.Settings.EnableSkybox = false;
                wf.RequestId = static_cast<uint64_t>(submitted) + 1ull;

                const uint32_t frameIdx = submitted;
                wf.PostRenderCallback = [&, frameIdx](RenderService& svc, const RenderResult&, std::string&) {
                    const auto* renderer = svc.GetSceneRendererForTest();
                    const auto diag = renderer ? renderer->GetTransientDiagnostics()
                                               : decltype(renderer->GetTransientDiagnostics()){};
                    const uint64_t blocks = MemoryTelemetryRegistry::Get().GetDomainStats(MemoryDomain::RHI_MemoryBlocks).CurrentBytes;
                    if (diag.UsesPlacedMemory && diag.UsesAliasing) aliasingVerified = true;
                    if (frameIdx == warmupSampleIdx) {
                        warmupBackingBytes = diag.AllocatedBackingBytes;
                        warmupBlocksBytes = blocks;
                    }
                    if (frameIdx + 1u == soakFrames) {
                        finalBackingBytes = diag.AllocatedBackingBytes;
                        finalBlocksBytes = blocks;
                    }
                    return true;
                };
                if (worker.Submit(std::move(wf))) ++submitted;
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }

        ok &= Check(worker.DrainAndWait(10000u, false), std::string(label) + ": soak DrainAndWait failed");
        RenderWorkerResult tail{};
        while (worker.Poll(tail)) {
            ++completed;
            if (tail.Result.Success && tail.DidMainView) ++succeeded;
        }

        const int64_t steadyTransientDelta = static_cast<int64_t>(finalBackingBytes) - static_cast<int64_t>(warmupBackingBytes);
        const int64_t steadyBlockDelta = static_cast<int64_t>(finalBlocksBytes) - static_cast<int64_t>(warmupBlocksBytes);
        outMetrics.SoakFrames = soakFrames;
        outMetrics.SoakSteadyVramDeltaBytes = steadyBlockDelta;
        outMetrics.Epoch1 = epoch1;

        std::cout << "[INFO] " << label << " Soak(" << soakFrames << "f, worker=ON, aliasing=ON): succeeded="
                  << succeeded << "/" << soakFrames << " transientDelta=" << steadyTransientDelta
                  << " B blockDelta=" << steadyBlockDelta << " B\n";

        ok &= Check(succeeded == soakFrames && aliasingVerified,
                    std::string(label) + ": soak failed or aliasing inactive");
        ok &= Check(steadyTransientDelta == 0 && steadyBlockDelta == 0,
                    std::string(label) + ": non-zero steady-state VRAM delta during soak");

        // Inject QueueSubmit DEVICE_LOST on owner thread and verify device enters Lost state cleanly
        bool lostObserved = false;
        RenderWorkerFrame lostFrame{};
        ExtractRenderWorldInto(*scene, lostFrame.World, extractOpts);
        ok &= Check(worker.MarshalToOwnerThread([&] {
            auto& svc = RenderService::Get();
            auto& dev = RHI::RHIDevice::Get();
            (void)dev.WaitIdle();
            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = W;
            req.Height = H;
            req.ViewInstanceKey = 0x540300ull;
            req.Camera.SetPosition({ 0.0f, 0.25f, 1.4f });
            req.Camera.SetRotation({ -8.0f, 0.0f, 0.0f });
            req.Camera.SetPerspective(55.0f, static_cast<float>(W) / static_cast<float>(H), 0.1f, 80.0f);
            req.Settings = TestSupport::MakeMinimalRenderSettings();
            req.Settings.EnableToneMapping = true;
            req.Settings.EnableGTAO = true;
            req.Settings.EnableBloom = true;
            RHI::ScopedRHIFault fault([](std::string_view op) -> std::optional<nri::Result> {
                if (op == "QueueSubmit") return nri::Result::DEVICE_LOST;
                return std::nullopt;
            });
            const auto failRes = svc.RenderView(lostFrame.World, req);
            lostObserved = (!failRes.Success && dev.GetState() == RHI::RHIDeviceState::Lost);
            lostFrame = RenderWorkerFrame{};
            scene->GetRegistry().clear<MeshInstance3D>();
            assets.Reset();
        }), std::string(label) + ": DEVICE_LOST marshal failed");
        ok &= Check(lostObserved, std::string(label) + ": expected RHIDeviceState::Lost after QueueSubmit DEVICE_LOST");

        scene.reset();
        worker.Stop();
        CleanupEngineSubsystems();
        (void)mainTid;
    }

    // Part B: Recovery on new Epoch under live RenderWorker + Transient Aliasing
    {
        RenderWorker recWorker;
        RenderWorkerConfig recCfg{};
        recCfg.Device.PreferredBackend = backend;
        recCfg.Device.AllowFallback = false;
        recCfg.Device.Headless = true;
        recCfg.Device.EnableValidation = enableValidation;
        recCfg.QueueCapacity = 2u;
        recCfg.InitializeDevice = true;
        recCfg.AdoptExistingDevice = false;

        ok &= Check(recWorker.Start(recCfg) && recWorker.WaitUntilReady(30000u),
                    std::string(label) + ": Epoch recovery worker Start failed");
        TestSceneAssets assets;
        ok &= Check(recWorker.MarshalToOwnerThread([&] {
            epoch2 = RHI::RHIDevice::Get().GetEpoch();
            (void)assets.Init();
        }), std::string(label) + ": Epoch recovery asset init failed");
        outMetrics.Epoch2 = epoch2;
        ok &= Check(epoch2 > epoch1 && epoch2 >= 2ull,
                    std::string(label) + ": expected incremented DeviceEpoch after DEVICE_LOST recovery");

        auto scene = std::make_unique<Scene>();
        assets.Populate(*scene);
        SceneExtractionOptions extractOpts{};
        extractOpts.ResolveResources = false;
        bool postRecAliasing = false;
        uint32_t postSucceeded = 0u;
        std::vector<uint8_t> recoveredPixels;

        RenderWorkerResult res{};
        for (uint32_t f = 0; f < 4u; ++f) {
            while (recWorker.GetInFlightCount() >= recCfg.QueueCapacity) {
                (void)recWorker.WaitForAvailableSlot(5000u);
                while (recWorker.Poll(res)) {
                    if (res.Result.Success && res.DidMainView) ++postSucceeded;
                    if (res.RequestId == 4ull) recoveredPixels = std::move(res.Image.Rgba8);
                }
            }
            RenderWorkerFrame wf{};
            ExtractRenderWorldInto(*scene, wf.World, extractOpts);
            PerspectiveCamera cam;
            cam.SetPosition({ 0.0f, 0.25f, 1.4f });
            cam.SetRotation({ -8.0f, 0.0f, 0.0f });
            cam.SetPerspective(55.0f, static_cast<float>(W) / static_cast<float>(H), 0.1f, 80.0f);
            wf.Request.Kind = RenderViewKind::Main;
            wf.Request.Width = W;
            wf.Request.Height = H;
            wf.Request.Camera = cam;
            wf.Request.CameraCut = (f == 0u);
            wf.Request.ViewInstanceKey = 0x540400ull;
            wf.Request.Settings = TestSupport::MakeMinimalRenderSettings();
            wf.Request.Settings.GeometryRouteMode = GeometryVisibilityMode::CPUForward;
            wf.Request.Settings.EnableToneMapping = true;
            wf.Request.Settings.EnableBloom = true;
            wf.Request.Settings.EnableGTAO = true;
            wf.Request.Settings.EnableSSR = true;
            wf.Request.Settings.EnableTAA = false;
            wf.Request.Settings.EnableShadows = false;
            wf.Request.Settings.EnableSkybox = false;
            wf.RequestId = f + 1ull;
            wf.CaptureRgba8 = (f == 3u);
            wf.PostRenderCallback = [&](RenderService& svc, const RenderResult&, std::string&) {
                if (const auto* r = svc.GetSceneRendererForTest(); r && r->GetTransientDiagnostics().UsesAliasing) {
                    postRecAliasing = true;
                }
                return true;
            };
            ok &= Check(recWorker.Submit(std::move(wf)), std::string(label) + ": post-recovery Submit failed");
        }
        ok &= Check(recWorker.DrainAndWait(10000u, false), std::string(label) + ": post-recovery DrainAndWait failed");
        while (recWorker.Poll(res)) {
            if (res.Result.Success && res.DidMainView) ++postSucceeded;
            if (res.RequestId == 4ull) recoveredPixels = std::move(res.Image.Rgba8);
        }

        uint32_t nonBlack = 0u;
        for (size_t i = 0; i + 3 < recoveredPixels.size(); i += 4) {
            if (recoveredPixels[i] || recoveredPixels[i + 1] || recoveredPixels[i + 2]) ++nonBlack;
        }
        std::cout << "[INFO] " << label << " DEVICE_LOST Recovery: epoch1=" << epoch1
                  << " -> epoch2=" << epoch2 << " postRecFrames=" << postSucceeded << "/4"
                  << " aliasing=" << (postRecAliasing ? 1 : 0) << " nonBlack=" << nonBlack << "\n";

        ok &= Check(postSucceeded == 4u && postRecAliasing && nonBlack > 1000u,
                    std::string(label) + ": post-recovery rendering or aliasing failed");
        outMetrics.NRIErrorCount = RHI::GetRHIValidationErrorCount() - errBefore;
        ok &= Check(outMetrics.NRIErrorCount == 0ull,
                    std::string(label) + ": unexpected NRI validation errors after recovery");

        ok &= Check(recWorker.MarshalToOwnerThread([&] {
            scene->GetRegistry().clear<MeshInstance3D>();
            assets.Reset();
        }), std::string(label) + ": post-recovery asset reset failed");
        scene.reset();
        recWorker.Stop();
        CleanupEngineSubsystems();
    }

    return ok;
}

bool WriteScorecardJson(const std::filesystem::path& outPath, const std::vector<BackendWave3Metrics>& results) {
    if (outPath.empty()) return true;
    std::error_code ec;
    if (outPath.has_parent_path()) {
        std::filesystem::create_directories(outPath.parent_path(), ec);
    }
    std::ofstream ofs(outPath, std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs << std::fixed << std::setprecision(4);
    ofs << "{\n  \"milestone\": 54,\n  \"wave\": 3,\n  \"checkpoint\": \"P18\",\n  \"backends\": [\n";
    for (size_t i = 0; i < results.size(); ++i) {
        const auto& m = results[i];
        ofs << "    {\n"
            << "      \"backend\": \"" << m.Backend << "\",\n"
            << "      \"passed\": " << (m.Passed ? "true" : "false") << ",\n"
            << "      \"res1080p\": { \"unaliasedBytes\": " << m.Res1080p.UnaliasedBytes
            << ", \"aliasedBytes\": " << m.Res1080p.AliasedBytes
            << ", \"savingsPct\": " << m.Res1080p.SavingsPct
            << ", \"aliasEvents\": " << m.Res1080p.AliasEvents
            << ", \"parityPsnrDb\": " << m.Res1080p.ParityPSNR << " },\n"
            << "      \"res1440p\": { \"unaliasedBytes\": " << m.Res1440p.UnaliasedBytes
            << ", \"aliasedBytes\": " << m.Res1440p.AliasedBytes
            << ", \"savingsPct\": " << m.Res1440p.SavingsPct
            << ", \"aliasEvents\": " << m.Res1440p.AliasEvents
            << ", \"parityPsnrDb\": " << m.Res1440p.ParityPSNR << " },\n"
            << "      \"soakFrames\": " << m.SoakFrames << ",\n"
            << "      \"soakSteadyVramDeltaBytes\": " << m.SoakSteadyVramDeltaBytes << ",\n"
            << "      \"deviceLostRecoveryEpoch1\": " << m.Epoch1 << ",\n"
            << "      \"deviceLostRecoveryEpoch2\": " << m.Epoch2 << ",\n"
            << "      \"nriErrorCount\": " << m.NRIErrorCount << "\n"
            << "    }" << (i + 1 < results.size() ? "," : "") << "\n";
    }
    ofs << "  ]\n}\n";
    return ofs.good();
}

} // namespace

int main(int argc, char** argv) {
    bool runGpu = false;
    bool enableValidation = true;
    uint32_t soakFrames = 16u;
    std::filesystem::path outJson;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--gpu") runGpu = true;
        else if (arg == "--cpu-only") runGpu = false;
        else if (arg == "--no-validation") enableValidation = false;
        else if (arg == "--soak-frames" && i + 1 < argc) {
            soakFrames = static_cast<uint32_t>(std::max<unsigned long>(1ul, std::strtoul(argv[++i], nullptr, 10)));
        } else if (arg == "--out" && i + 1 < argc) {
            outJson = argv[++i];
        }
    }

    bool ok = TestCpuRenderPolicyAndContracts();

    if (runGpu) {
        std::vector<BackendWave3Metrics> allMetrics;
        const struct { RHI::RHIType Type; const char* Name; } backends[] = {
            { RHI::RHIType::Direct3D12, "Direct3D12" },
            { RHI::RHIType::Vulkan, "Vulkan" }
        };
        for (const auto& b : backends) {
            BackendWave3Metrics bm{};
            bm.Backend = b.Name;
            bool bok = true;
            bok &= TestResolutionTransientAliasingAndParity(b.Type, b.Name, enableValidation, 1920u, 1080u, bm.Res1080p);
            bok &= TestResolutionTransientAliasingAndParity(b.Type, b.Name, enableValidation, 2560u, 1440u, bm.Res1440p);
            bok &= TestRenderWorkerAliasingSoakAndRecovery(b.Type, b.Name, enableValidation, soakFrames, bm);
            bm.Passed = bok;
            allMetrics.push_back(bm);
            ok &= bok;
        }
        ok &= Check(WriteScorecardJson(outJson, allMetrics), "Failed to write Wave 3 scorecard JSON");
    }

    MemoryTelemetryRegistry::Get().Shutdown();
    Log::Shutdown();
    std::cout << (ok ? "[PASS] KiteM54RenderPolicyAndAliasingTests\n"
                     : "[FAIL] KiteM54RenderPolicyAndAliasingTests\n");
    return ok ? 0 : 1;
}
