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
#include <Kite/EngineSubsystem.hpp>
#include <Kite/EngineSubsystems.hpp>
#include <Kite/Entity.hpp>
#include <Kite/LightingComponents.hpp>
#include <Kite/MemoryTelemetry.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/PluginRuntime.hpp>
#include <Kite/PluginSDK.hpp>
#include <Kite/PluginServices.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneExtraction.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/ShaderPrewarmer.hpp>
#include <Kite/TerrainRVTPagePool.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIDiagnostics.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <KiteTerrain/NativeTerrain.hpp>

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
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#ifndef KITE_SOURCE_DIR
#define KITE_SOURCE_DIR "."
#endif

namespace {

using namespace Kite;
using namespace Kite::RHI;

bool Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
    }
    return cond;
}

RHIResourceLayout FromNRILayout(nri::Layout layout) {
    switch (layout) {
        case nri::Layout::COLOR_ATTACHMENT:         return RHIResourceLayout::ColorAttachment;
        case nri::Layout::DEPTH_STENCIL_ATTACHMENT: return RHIResourceLayout::DepthStencilWrite;
        case nri::Layout::DEPTH_STENCIL_READONLY:   return RHIResourceLayout::DepthStencilRead;
        case nri::Layout::SHADER_RESOURCE:          return RHIResourceLayout::ShaderResource;
        case nri::Layout::SHADER_RESOURCE_STORAGE:  return RHIResourceLayout::ShaderResourceStorage;
        case nri::Layout::COPY_SOURCE:              return RHIResourceLayout::CopySource;
        case nri::Layout::COPY_DESTINATION:         return RHIResourceLayout::CopyDest;
        case nri::Layout::PRESENT:                  return RHIResourceLayout::Present;
        case nri::Layout::UNDEFINED:
        default:                                    return RHIResourceLayout::Undefined;
    }
}

bool ReadbackRGBA8(RHIDevice& device, RHITexture& tex, uint32_t w, uint32_t h, std::vector<uint32_t>& outPixels) {
    if (!tex.IsValid() || tex.GetWidth() != w || tex.GetHeight() != h) return false;
    const uint32_t rowAlign = (std::max)(1u, device.GetNRICore().GetDeviceDesc(*device.GetNRIDevice()).memoryAlignment.uploadBufferTextureRow);
    const uint32_t rowPitch = ((w * 4u) + rowAlign - 1u) & ~(rowAlign - 1u);
    const uint64_t bufSize = static_cast<uint64_t>(rowPitch) * h;

    RHIBuffer rb;
    RHIBufferDesc rbDesc{};
    rbDesc.Size = bufSize;
    rbDesc.MemoryLocation = RHIMemoryLocation::HostReadback;
    rbDesc.DebugName = "M54RVTReadback";
    if (!rb.Init(rbDesc)) return false;

    const auto lease = device.GetResources().AcquireNative(tex.GetNative());
    const auto state = lease
        ? device.GetResources().GetTextureState(lease.GetHandle(), 0, 0, nri::PlaneBits::COLOR)
        : std::nullopt;
    const auto curLayout = state.has_value() ? FromNRILayout(state->layout) : RHIResourceLayout::ShaderResource;

    RHICommandBuffer cmd;
    if (!cmd.Init(device.GetGraphicsQueue()) || !cmd.Begin()) return false;
    cmd.KeepAlive(tex.AcquireLease());
    cmd.KeepAlive(rb.AcquireLease());
    cmd.TransitionTexture(tex.GetNative(), curLayout, RHIResourceLayout::CopySource);

    nri::TextureRegionDesc region{};
    region.width = static_cast<nri::Dim_t>(w);
    region.height = static_cast<nri::Dim_t>(h);
    region.depth = 1u;
    nri::TextureDataLayoutDesc dstLayout{};
    dstLayout.rowPitch = rowPitch;
    dstLayout.slicePitch = bufSize;
    cmd.ReadbackTextureToBuffer(*rb.GetNative(), dstLayout, *tex.GetNative(), region);
    cmd.TransitionTexture(tex.GetNative(), RHIResourceLayout::CopySource, curLayout);
    if (!cmd.End() || !cmd.Submit() || !device.WaitIdle()) return false;

    const void* mapped = rb.Map();
    if (!mapped) return false;
    outPixels.resize(static_cast<size_t>(w) * h);
    const auto* src = static_cast<const uint8_t*>(mapped);
    for (uint32_t y = 0u; y < h; ++y) {
        std::memcpy(outPixels.data() + static_cast<size_t>(y) * w,
                    src + static_cast<size_t>(y) * rowPitch,
                    static_cast<size_t>(w) * 4u);
    }
    rb.Unmap();
    return true;
}

double ComputePSNRRGBA8(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b, uint32_t w, uint32_t h) {
    const size_t count = static_cast<size_t>(w) * h;
    if (a.size() < count || b.size() < count || count == 0u) return 0.0;
    double sse = 0.0;
    for (size_t i = 0; i < count; ++i) {
        const uint32_t pa = a[i];
        const uint32_t pb = b[i];
        const double dr = static_cast<double>(pa & 0xFFu) - static_cast<double>(pb & 0xFFu);
        const double dg = static_cast<double>((pa >> 8u) & 0xFFu) - static_cast<double>((pb >> 8u) & 0xFFu);
        const double db = static_cast<double>((pa >> 16u) & 0xFFu) - static_cast<double>((pb >> 16u) & 0xFFu);
        sse += dr * dr + dg * dg + db * db;
    }
    if (sse <= 0.0) return 99.0;
    const double mse = sse / static_cast<double>(count * 3u);
    return 10.0 * std::log10((255.0 * 255.0) / mse);
}

std::string HexEncode(std::string_view bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2u);
    for (unsigned char b : bytes) {
        out.push_back(kHex[b >> 4u]);
        out.push_back(kHex[b & 0x0Fu]);
    }
    return out;
}

std::vector<std::string> MakePluginSectionLines(std::uint32_t schema, bool required, bool entityRefs, const std::string& payload) {
    return {
        "      Schema: " + std::to_string(schema),
        std::string("      Required: ") + (required ? "true" : "false"),
        std::string("      EntityReferences: ") + (entityRefs ? "true" : "false"),
        "      Payload: " + HexEncode(payload)
    };
}

struct LoadedTerrainDll {
#if defined(_WIN32)
    HMODULE Handle = nullptr;
    PluginRuntime::NativePlugin Plugin;
    std::uint64_t Owner = 0ull;

    using FnDescriptor = const PluginRuntime::PluginDescriptor* (*)() noexcept;
    using FnStart = bool (*)(const PluginRuntime::PluginHostApi*) noexcept;
    using FnStop = void (*)() noexcept;

    static inline FnDescriptor s_Desc = nullptr;
    static inline FnStart s_Start = nullptr;
    static inline FnStop s_Stop = nullptr;

    static const char* CurrentBuildConfig() noexcept {
#if defined(_DEBUG)
        return "Debug";
#else
        return "Release";
#endif
    }

    bool Load(const char* utf8Path, const char* sdkFp, PluginServiceSession& session, PluginRuntime::RegistrationRegistry& reg) {
        const int wLen = MultiByteToWideChar(CP_UTF8, 0, utf8Path, -1, nullptr, 0);
        if (wLen <= 0) return false;
        std::wstring wPath(static_cast<std::size_t>(wLen), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8Path, -1, wPath.data(), wLen);
        Handle = LoadLibraryExW(wPath.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!Handle) return false;
        s_Desc = reinterpret_cast<FnDescriptor>(GetProcAddress(Handle, "kite_plugin_get_descriptor"));
        s_Start = reinterpret_cast<FnStart>(GetProcAddress(Handle, "kite_plugin_start"));
        s_Stop = reinterpret_cast<FnStop>(GetProcAddress(Handle, "kite_plugin_stop"));
        if (!s_Desc || !s_Start || !s_Stop) return false;

        PluginRuntime::StaticModule mod{};
        mod.Descriptor = []() noexcept -> const PluginRuntime::PluginDescriptor* { return s_Desc(); };
        mod.Start = [](const PluginRuntime::PluginHostApi* h) noexcept -> bool { return s_Start(h); };
        mod.Stop = []() noexcept { s_Stop(); };

        PluginRuntime::LoadRequest req{};
        req.Expected.PluginId = "kite.terrain";
        req.Expected.ModuleName = "TerrainRuntime";
        req.Expected.Kind = Plugin::ModuleKind::Runtime;
        req.Expected.Product = Plugin::ProductKind::Runtime;
        req.Expected.Configuration = CurrentBuildConfig();
        req.Expected.SdkFingerprint = sdkFp;
        req.Expected.ToolchainFingerprint = KiteRuntimeHost_ToolchainFingerprint();
        session.Attach(req);

        std::string diag;
        if (!Plugin.LoadStatic(req, mod, reg, diag)) {
            std::cerr << "[FAIL] Load TerrainRuntime static plugin failed: " << diag << "\n";
            return false;
        }
        Owner = Plugin.GetHostApi()->owner_id;
        return true;
    }

    template <typename Fn>
    Fn Resolve(const char* sym) const noexcept {
        return Handle ? reinterpret_cast<Fn>(GetProcAddress(Handle, sym)) : nullptr;
    }

    void Unload() {
        if (Owner != 0ull) {
            Plugin.Stop();
            Owner = 0ull;
        }
        if (Handle) {
            FreeLibrary(Handle);
            Handle = nullptr;
        }
    }
    ~LoadedTerrainDll() { Unload(); }
#endif
};

bool TestTerrainRVTPagePoolCPU() {
    bool ok = true;

    // 1. Page allocation + LRU eviction under tight physical slot capacity (4x4 = 16 slots)
    {
        TerrainRVTPagePool pool;
        TerrainRVTPagePoolDesc desc{};
        desc.IndirectionDim = 16u;
        desc.PhysicalSlotsPerAxis = 4u; // 16 slots max
        desc.PageResolution = 64u;
        desc.BorderTexels = 2u;
        desc.TileWorldSizeMeters = 16.0f;
        desc.MaxBakesPerFrame = 8u;
        ok &= Check(pool.Init(desc), "TerrainRVTPagePool::Init failed");

        pool.UpdateCameraWindow(glm::dvec3(0.0), glm::vec3(8.0f, 0.0f, 8.0f), 1ull);

        std::vector<TerrainRVTBakeJob> jobs;
        for (int pass = 0; pass < 2; ++pass) {
            pool.PlanFrameBakes(-32.0, -32.0, 32.0, 32.0, 8u, static_cast<uint64_t>(2 + pass), jobs);
        }
        auto stats = pool.GetStats();
        ok &= Check(stats.PhysicalSlotCapacity == 16u, "Expected 16 physical slots");
        ok &= Check(stats.ResidentPageCount == 16u, "Expected 16 resident tiles before eviction");
        ok &= Check(stats.EvictionCount == 0ull, "Expected 0 evictions while capacity <= 16");

        pool.UpdateCameraWindow(glm::dvec3(0.0), glm::vec3(500.0f, 0.0f, 500.0f), 10ull);
        pool.PlanFrameBakes(400.0, 400.0, 600.0, 600.0, 8u, 11ull, jobs);
        stats = pool.GetStats();
        ok &= Check(jobs.size() == 8u, "Expected 8 bake jobs after teleport");
        ok &= Check(stats.ResidentPageCount == 16u, "Resident count must stay capped at physical capacity 16");
        ok &= Check(stats.EvictionCount == 8ull, "Expected 8 LRU evictions");
    }

    // 2. LWC +/- 50 km origin rebase precision & tile stability
    {
        TerrainRVTPagePool pool;
        TerrainRVTPagePoolDesc desc{};
        desc.IndirectionDim = 32u;
        desc.PhysicalSlotsPerAxis = 16u;
        desc.PageResolution = 128u;
        desc.BorderTexels = 2u;
        desc.TileWorldSizeMeters = 16.0f;
        pool.Init(desc);

        const glm::dvec3 originPos(50000.0, 0.0, -50000.0);
        const glm::vec3 relCamA(4.0f, 10.0f, 8.0f);
        pool.UpdateCameraWindow(originPos, relCamA, 100ull);
        const auto winA = pool.GetWindowState();
        ok &= Check(winA.OriginTileX == 3109 && winA.OriginTileZ == -3141,
                    "Unexpected LWC origin tile coordinates");
        const double expectedRelX = static_cast<double>(winA.OriginTileX) * 16.0 - originPos.x;
        const double expectedRelZ = static_cast<double>(winA.OriginTileZ) * 16.0 - originPos.z;
        ok &= Check(std::abs(static_cast<double>(winA.OriginRelXZ.x) - expectedRelX) < 1e-4 &&
                    std::abs(static_cast<double>(winA.OriginRelXZ.y) - expectedRelZ) < 1e-4,
                    "LWC OriginRelXZ precision drift >= 1e-4m at +50km/-50km");

        std::vector<TerrainRVTBakeJob> jobs;
        pool.PlanFrameBakes(49900.0, -50100.0, 50100.0, -49900.0, 8u, 101ull, jobs);
        ok &= Check(jobs.size() == 8u, "LWC bake planning must schedule tiles at +/-50km");
        uint32_t sx = 0u, sy = 0u;
        bool dirty = true;
        ok &= Check(pool.LookupTile(3125, -3125, sx, sy, &dirty) && !dirty,
                    "Camera center tile (3125, -3125) must be resident and clean");

        const glm::dvec3 originNeg(-50000.0, 0.0, 50000.0);
        const glm::vec3 relCamNeg(4.0f, 10.0f, 8.0f);
        pool.UpdateCameraWindow(originNeg, relCamNeg, 102ull);
        const auto winNeg = pool.GetWindowState();
        ok &= Check(winNeg.OriginTileX == -3141 && winNeg.OriginTileZ == 3109,
                    "Negative 50km LWC origin tile mismatch");
    }

    // 3. InvalidateWorldRect dirties exact overlapping tiles & leaves non-overlapping tiles clean
    {
        TerrainRVTPagePool pool;
        TerrainRVTPagePoolDesc desc{};
        desc.IndirectionDim = 16u;
        desc.PhysicalSlotsPerAxis = 8u;
        desc.TileWorldSizeMeters = 16.0f;
        pool.Init(desc);
        pool.UpdateCameraWindow(glm::dvec3(0.0), glm::vec3(16.0f, 0.0f, 16.0f), 1ull);

        std::vector<TerrainRVTBakeJob> jobs;
        for (int i = 0; i < 4; ++i) {
            pool.PlanFrameBakes(0.0, 0.0, 64.0, 64.0, 8u, static_cast<uint64_t>(2 + i), jobs);
        }
        const auto statsBefore = pool.GetStats();
        ok &= Check(statsBefore.ResidentPageCount == 16u && statsBefore.DirtyPageCount == 0u,
                    "Expected 16 clean tiles covering [0..64]^2");

        pool.InvalidateWorldRect(18.0, 18.0, 30.0, 30.0);
        const auto statsAfter = pool.GetStats();
        ok &= Check(statsAfter.DirtyPageCount == 1u,
                    "Single-tile sculpt stroke must dirty exactly 1 tile");
        uint32_t sx = 0u, sy = 0u;
        bool d11 = false, d00 = true;
        ok &= Check(pool.LookupTile(1, 1, sx, sy, &d11) && d11, "Tile (1,1) must be marked dirty");
        ok &= Check(pool.LookupTile(0, 0, sx, sy, &d00) && !d00, "Tile (0,0) must remain clean");

        pool.PlanFrameBakes(0.0, 0.0, 64.0, 64.0, 8u, 10ull, jobs);
        ok &= Check(jobs.size() == 1u && jobs[0].TileX == 1 && jobs[0].TileZ == 1,
                    "Incremental re-bake must target only invalidated tile (1,1)");

        // Unrecorded bake rollback must mark reverted tile dirty again so next frame re-plans it.
        const uint64_t bakedBeforeRevert = pool.GetStats().BakedPageCount;
        pool.RevertPlannedBakes(jobs);
        ok &= Check(pool.LookupTile(1, 1, sx, sy, &d11) && d11, "RevertPlannedBakes must re-dirty tile (1,1)");
        ok &= Check(pool.GetStats().BakedPageCount + 1ull == bakedBeforeRevert, "RevertPlannedBakes must decrement BakedPageCount");
        jobs.clear();
        pool.PlanFrameBakes(0.0, 0.0, 64.0, 64.0, 8u, 11ull, jobs);
        ok &= Check(jobs.size() == 1u && jobs[0].TileX == 1 && jobs[0].TileZ == 1,
                    "Reverted tile (1,1) must be re-planned on next frame");
    }

    // 4. P20 Scene sculpt/carve dirty rect tracking round-trip
    {
        Scene scene;
        scene.NotifyTerrainSurfaceModified(10.0, -5.0, 26.0, 11.0);
        scene.NotifyTerrainSurfaceModified(-4.0, -4.0, 4.0, 4.0);
        std::vector<Scene::TerrainDirtyWorldRect> out;
        scene.ConsumePendingTerrainDirtyRects(out);
        ok &= Check(out.size() == 2u, "Expected 2 pending terrain dirty rects");
        ok &= Check(out[0].MinX == 10.0 && out[0].MaxZ == 11.0, "First dirty rect mismatch");
        std::vector<Scene::TerrainDirtyWorldRect> emptyCheck;
        scene.ConsumePendingTerrainDirtyRects(emptyCheck);
        ok &= Check(emptyCheck.empty(), "ConsumePendingTerrainDirtyRects must drain queue");
    }

    // 5. P23 ShaderPrewarmer::AuditM54HardeningShaders (TerrainRVTBake.hlsl + M_TerrainSplat bindless/RVT DXIL & SPIR-V)
    {
        const std::filesystem::path shaderDir = std::filesystem::path(KITE_SOURCE_DIR) / "Engine/Resources/Shaders";
        std::vector<M37ShaderAuditIssue> auditIssues;
        const bool auditOk = ShaderPrewarmer::AuditM54HardeningShaders(shaderDir, auditIssues);
        for (const auto& issue : auditIssues) {
            std::cerr << "[M54-AUDIT] " << issue.Filename << ":" << issue.EntryPoint
                      << " [" << issue.ReasonCode << "] " << issue.Message << "\n";
        }
        ok &= Check(auditOk && auditIssues.empty(), "ShaderPrewarmer::AuditM54HardeningShaders reported issues");
    }

    return ok;
}

struct BackendRVTMetrics {
    std::string Backend;
    double Parity8Layer1440pPsnr = 0.0;
    double TeleportFrame0Psnr = 0.0;
    double SculptRefreshPsnr = 0.0;
    double SculptDeltaPsnr = 0.0;
    uint64_t OrbitVramGrowthBytes = 0ull;
    double TeleportBakeGpuMs = 0.0;
    double SteadyOpaqueGpuMs = 0.0;
    double SteadyBakeGpuMs = 0.0;
    double DirectSplatOpaqueGpuMs = 0.0;
    uint32_t BatchedDraws = 0u;
    uint32_t CollapsedDraws = 0u;
};

bool TestTerrainRVTOnBackend(RHIType backend, bool enableValidation, bool benchmarkMode, BackendRVTMetrics* outMetrics) {
    const char* backendName = (backend == RHIType::Vulkan) ? "Vulkan" : "D3D12";
    RHIShaderLibrary::Get().SetShaderRootDirectory(std::filesystem::path(KITE_SOURCE_DIR) / "Engine/Resources/Shaders");

    RHIDeviceDesc devDesc{};
    devDesc.PreferredBackend = backend;
    devDesc.EnableValidation = enableValidation;
    devDesc.Headless = true;
    devDesc.AllowFallback = false;

    auto& device = RHIDevice::Get();
    if (!device.Init(devDesc)) {
        std::cerr << "[FAIL] RHIDevice::Init failed for " << backendName << "\n";
        return false;
    }

    bool ok = true;
    BackendRVTMetrics metrics{};
    metrics.Backend = backendName;
    const uint64_t valStart = GetRHIValidationErrorCount();
    const uint64_t epoch = device.GetEpoch();

    // Part A: P19 Pool Residency + 0 VRAM growth
    if (!benchmarkMode) {
        auto& pool = TerrainRVTPagePool::Get();
        TerrainRVTPagePoolDesc desc{};
        desc.IndirectionDim = 32u;
        desc.PhysicalSlotsPerAxis = 16u;
        desc.PageResolution = 128u;
        desc.BorderTexels = 2u;
        desc.TileWorldSizeMeters = 16.0f;
        ok &= Check(pool.Init(desc), "TerrainRVTPagePool::Init GPU failed");

        pool.UpdateCameraWindow(glm::dvec3(0.0), glm::vec3(0.0f, 20.0f, 0.0f), 1ull);
        std::vector<TerrainRVTBakeJob> jobs;
        pool.PlanFrameBakes(-256.0, -256.0, 256.0, 256.0, 8u, 2ull, jobs);
        ok &= Check(pool.EnsureGPUResources(true, epoch), "EnsureGPUResources initial failed");

        const uint64_t baseRhiTexBytes =
            MemoryTelemetryRegistry::Get().GetDomainStats(MemoryDomain::RHI_Textures).CurrentBytes;
        const uint64_t basePoolBytes = pool.GetStats().BackingBytes;
        ok &= Check(basePoolBytes >= 32ull * 1024ull * 1024ull, "Expected >= 32MB physical atlas bytes");

        for (uint32_t step = 0u; step < 64u; ++step) {
            const float angle = static_cast<float>(step) * (6.2831853f / 64.0f);
            const glm::vec3 camPos(std::cos(angle) * 180.0f, 25.0f, std::sin(angle) * 180.0f);
            pool.UpdateCameraWindow(glm::dvec3(0.0), camPos, 10ull + step);
            pool.PlanFrameBakes(-256.0, -256.0, 256.0, 256.0, 8u, 10ull + step, jobs);
            ok &= Check(pool.EnsureGPUResources(true, epoch), "EnsureGPUResources orbit step failed");
        }
        device.WaitIdle();

        ok &= Check(MemoryTelemetryRegistry::Get().GetDomainStats(MemoryDomain::RHI_Textures).CurrentBytes == baseRhiTexBytes,
                    std::string(backendName) + ": RHI_Textures grew during camera orbit");
        ok &= Check(pool.GetStats().BackingBytes == basePoolBytes,
                    std::string(backendName) + ": TerrainRVTPagePool backing grew during camera orbit");
        pool.Shutdown();
    }

    // Part B (P20/P21) & Part C (P22 8-layer 1440p parity, teleport, invalidation, orbit, benchmark)
    RegisterCoreEngineSubsystems();
    std::string subErr;
    ok &= Check(EngineSubsystemRegistry::Get().InitAll(&subErr), std::string(backendName) + " InitAll: " + subErr);
    if (ok) {
        PluginRuntime::RegistrationRegistry reg;
        PluginServiceSession session(reg);
        std::string bindErr;
        ok &= Check(session.Bind(bindErr), std::string(backendName) + " session.Bind: " + bindErr);
        LoadedTerrainDll terrainDll;
        ok &= Check(terrainDll.Load(KITE_TEST_TERRAIN_RUNTIME_DLL_PATH, KiteRuntimeHost_SdkFingerprint(), session, reg),
                    std::string(backendName) + " load TerrainRuntime");
        auto fnSetSplat = terrainDll.Resolve<bool (*)(void*, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint8_t) noexcept>("kite_terrain_set_splat_weight");
        auto fnCommitDirty = terrainDll.Resolve<bool (*)(void*, std::uint32_t) noexcept>("kite_terrain_commit_dirty");
        ok &= Check(fnSetSplat != nullptr && fnCommitDirty != nullptr, std::string(backendName) + ": resolve terrain splat/commit exports");
        {
            RHISceneRenderer renderer;
            ok &= Check(renderer.Init(device, true), std::string(backendName) + " RHISceneRenderer::Init failed");

            // Part B: 256x256 P20 budgeted convergence + P21 RVT parity + dirty invalidation
            if (!benchmarkMode) {
                RHITexture col, dep;
                auto colDesc = RHITextureDesc::RenderTarget2D(256u, 256u, RHITextureFormat::RGBA8_UNORM, "M54RVTCol");
                colDesc.Usage = colDesc.Usage | RHITextureUsage::ShaderResource | RHITextureUsage::CopySource;
                ok &= Check(col.Init(colDesc) && dep.Init(RHITextureDesc::DepthStencil2D(256u, 256u, RHITextureFormat::D32_FLOAT, "M54RVTDep")),
                            "Create RVT 256 targets failed");
                PhysicsScene phys{}; Scene scene;
                auto& sc = scene.CreateEntity("Sun").AddComponent<DirectionalLightComponent>();
                sc.DirectionMode = SunDirectionMode::AzimuthElevation;
                sc.Azimuth = 45.0f; sc.Elevation = 58.0f; sc.Intensity = 3.2f; sc.AmbientIntensity = 0.25f; sc.CastShadows = false;
                Entity terrEnt = scene.CreateEntity("Terrain");
                KiteTerrain::NativeTerrain init{};
                init.Width = 129u; init.Depth = 129u; init.ChunkSize = 33u; init.Spacing = 0.5f;
                const float halfSpan = 0.5f * static_cast<float>(init.Width - 1u) * init.Spacing;
                terrEnt.GetComponent<TransformComponent>().Translation = { -halfSpan, 0.0f, -halfSpan };
                init.MaterialPath = BuiltinMasterMaterials::kTerrainSplat;
                init.RenderMode = KiteTerrain::TerrainRenderMode::MeshLODOrNanite;
                init.EnsureRuntimeStorage(true);
                ok &= Check(scene.DeserializeExtension(terrEnt, "KitePlugin_6b6974652e7465727261696e2f5465727261696e",
                                                       MakePluginSectionLines(2u, true, false, init.Write())), "Attach Terrain failed");
                scene.OnRuntimeStart(&phys); session.Drain();
                scene.OnUpdateRuntime(0.016f, &phys); session.Drain();

                PerspectiveCamera cam(52.0f, 1.0f, 0.1f, 300.0f);
                cam.SetViewMatrix(glm::lookAt(glm::vec3(0.0f, 38.0f, 52.0f), glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(0.0f, 38.0f, 52.0f));
                SceneRenderSettings settings = TestSupport::MakeMinimalRenderSettings();
                settings.GeometryRouteMode = GeometryVisibilityMode::CPUForward;
                settings.EnableBindlessMaterials = true; settings.EnableTerrainRVT = true;
                settings.TerrainRVTMaxBakesPerFrame = 4u; settings.TerrainRVTTileWorldSizeMeters = 16.0f;
                settings.EnableGTAO = true; settings.EnableShadows = false;

                auto& rvtPool = TerrainRVTPagePool::Get(); rvtPool.Shutdown();
                for (int f = 0; f < 5; ++f) {
                    RenderWorld rw = ExtractRenderWorld(scene);
                    ok &= Check(ResolveRenderWorldResources(rw), "ResolveRenderWorldResources failed");
                    renderer.RenderWorldView(rw, cam, &col, &dep, settings, nullptr, {}, f == 0);
                    ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful(), std::string(backendName) + ": TerrainRVTBake frame failed");
                }
                const auto statsWarm = rvtPool.GetStats();
                ok &= Check(statsWarm.ResidentPageCount == 16u && statsWarm.BakedPageCount == 16ull && statsWarm.DirtyPageCount == 0u,
                            std::string(backendName) + ": Expected 16 baked RVT tiles");
                const auto rvtOnStats = renderer.GetLastDrawBatchStats();
                ok &= Check(rvtOnStats.BindlessCustomBatchedDrawCalls >= 1u && rvtOnStats.BindlessCustomCollapsedDraws >= 15u,
                            std::string(backendName) + ": RVT fast path must preserve 1-draw batching");
                std::vector<uint32_t> rvtOnPx, rvtOffPx;
                ok &= Check(ReadbackRGBA8(device, col, 256u, 256u, rvtOnPx), "Readback RVT ON failed");
                SceneRenderSettings offSettings = settings; offSettings.EnableTerrainRVT = false;
                RenderWorld rwOff = ExtractRenderWorld(scene);
                ok &= Check(ResolveRenderWorldResources(rwOff), "Resolve RVT OFF failed");
                renderer.RenderWorldView(rwOff, cam, &col, &dep, offSettings, nullptr, {}, true);
                ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful() && ReadbackRGBA8(device, col, 256u, 256u, rvtOffPx),
                            "Render/readback RVT OFF failed");
                const double p21Psnr = ComputePSNRRGBA8(rvtOnPx, rvtOffPx, 256u, 256u);
                std::cout << "[PARITY] " << backendName << " Terrain RVT ON vs OFF PSNR=" << p21Psnr
                          << " dB BatchedDraws=" << rvtOnStats.BindlessCustomBatchedDrawCalls << " Collapsed=" << rvtOnStats.BindlessCustomCollapsedDraws << "\n";
                ok &= Check(p21Psnr >= 40.0, std::string(backendName) + ": P21 RVT parity < 40 dB");

                const uint64_t bakesBefore = statsWarm.BakedPageCount;
                scene.NotifyTerrainSurfaceModified(-4.0, -4.0, 4.0, 4.0);
                RenderWorld rwDirty = ExtractRenderWorld(scene);
                ok &= Check(ResolveRenderWorldResources(rwDirty) && !rwDirty.TerrainDirtyRects.empty(), "Extract dirty failed");
                renderer.RenderWorldView(rwDirty, cam, &col, &dep, settings, nullptr, {}, false);
                ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful(), "Dirty re-bake failed");
                const auto statsRebaked = rvtPool.GetStats();
                ok &= Check(statsRebaked.BakedPageCount > bakesBefore && statsRebaked.DirtyPageCount == 0u, "Sculpt invalidation failed");
                scene.OnRuntimeStop(); rvtPool.Shutdown();
            }

            // Part C: P22 8-Layer 1440p (2560x1440) Parity, Camera-Cut Teleport, Splat Invalidation, Orbit 0B, & Release Benchmark
            {
                constexpr uint32_t kW = 2560u, kH = 1440u;
                RHITexture col1440, dep1440;
                auto colDesc = RHITextureDesc::RenderTarget2D(kW, kH, RHITextureFormat::RGBA8_UNORM, "M54RVT1440Col");
                colDesc.Usage = colDesc.Usage | RHITextureUsage::ShaderResource | RHITextureUsage::CopySource;
                ok &= Check(col1440.Init(colDesc) && dep1440.Init(RHITextureDesc::DepthStencil2D(kW, kH, RHITextureFormat::D32_FLOAT, "M54RVT1440Dep")),
                            std::string(backendName) + ": Create 1440p RVT render targets failed");

                PhysicsScene phys{}; Scene scene;
                auto& sc = scene.CreateEntity("Sun8L").AddComponent<DirectionalLightComponent>();
                sc.DirectionMode = SunDirectionMode::AzimuthElevation;
                sc.Azimuth = 42.0f; sc.Elevation = 56.0f; sc.Intensity = 3.2f; sc.AmbientIntensity = 0.25f; sc.CastShadows = false;
                Entity terrEnt = scene.CreateEntity("Terrain8L");
                KiteTerrain::NativeTerrain init{};
                init.Width = 129u; init.Depth = 129u; init.ChunkSize = 33u; init.Spacing = 2.0f; // 256m x 256m = 256 RVT tiles
                const float halfSpan = 0.5f * static_cast<float>(init.Width - 1u) * init.Spacing;
                terrEnt.GetComponent<TransformComponent>().Translation = { -halfSpan, 0.0f, -halfSpan };
                init.MaterialPath = BuiltinMasterMaterials::kTerrainSplat;
                init.RenderMode = KiteTerrain::TerrainRenderMode::MeshLODOrNanite;
                struct LayerDef { const char* name; float r, g, b, rgh, met, tile; };
                static constexpr LayerDef kLayers[8] = {
                    { "Grass",  0.22f, 0.45f, 0.16f, 0.78f, 0.00f, 0.28f },
                    { "Rock",   0.38f, 0.37f, 0.35f, 0.65f, 0.00f, 0.24f },
                    { "Dirt",   0.36f, 0.26f, 0.18f, 0.88f, 0.00f, 0.32f },
                    { "Sand",   0.88f, 0.76f, 0.38f, 0.72f, 0.00f, 0.36f },
                    { "Snow",   0.86f, 0.89f, 0.94f, 0.35f, 0.00f, 0.22f },
                    { "Moss",   0.18f, 0.38f, 0.22f, 0.82f, 0.00f, 0.40f },
                    { "Clay",   0.54f, 0.30f, 0.22f, 0.70f, 0.00f, 0.30f },
                    { "Slate",  0.24f, 0.28f, 0.34f, 0.42f, 0.12f, 0.26f }
                };
                init.Layers.resize(8u);
                for (uint32_t li = 0u; li < 8u; ++li) {
                    init.Layers[li].Name = kLayers[li].name;
                    init.Layers[li].SurfaceTag = kLayers[li].name;
                    init.Layers[li].GroundAlbedoRGB = { kLayers[li].r, kLayers[li].g, kLayers[li].b };
                    init.Layers[li].RoughnessScale = kLayers[li].rgh;
                    init.Layers[li].MetallicScale = kLayers[li].met;
                    init.Layers[li].TilingScale = kLayers[li].tile;
                }
                init.EnsureRuntimeStorage(true);
                ok &= Check(scene.DeserializeExtension(terrEnt, "KitePlugin_6b6974652e7465727261696e2f5465727261696e",
                                                       MakePluginSectionLines(2u, true, false, init.Write())),
                            std::string(backendName) + ": Attach 8-layer Terrain failed");

                void* comp = KiteRuntimeHost_GetV1()->GetComponent(
                    KiteRuntimeHost_GetV1()->User, terrainDll.Owner,
                    { scene.GetInstanceId(), static_cast<uint64_t>(terrEnt.GetUUID()) }, "kite.terrain/Terrain");
                ok &= Check(comp != nullptr && fnSetSplat, std::string(backendName) + ": Resolve 8L Terrain component failed");
                if (comp && fnSetSplat) {
                    for (uint32_t ci = 0u; ci < 16u; ++ci) {
                        for (uint32_t py = 0u; py < 32u; ++py) {
                            for (uint32_t px = 0u; px < 32u; ++px) {
                                const uint32_t lA = (ci + (px / 16u) + (py / 16u) * 2u) % 8u;
                                const uint32_t lB = (lA + 3u) % 8u;
                                fnSetSplat(comp, ci, px, py, lA, 195u);
                                fnSetSplat(comp, ci, px, py, lB, 60u);
                            }
                        }
                    }
                }
                scene.OnRuntimeStart(&phys); session.Drain();
                scene.OnUpdateRuntime(0.016f, &phys); session.Drain();

                PerspectiveCamera camA(52.0f, static_cast<float>(kW) / static_cast<float>(kH), 0.1f, 500.0f);
                camA.SetViewMatrix(glm::lookAt(glm::vec3(-64.0f, 24.0f, -38.0f), glm::vec3(-64.0f, 0.0f, -64.0f), glm::vec3(0.0f, 1.0f, 0.0f)),
                                   glm::vec3(-64.0f, 24.0f, -38.0f));
                PerspectiveCamera camB(52.0f, static_cast<float>(kW) / static_cast<float>(kH), 0.1f, 500.0f);
                camB.SetViewMatrix(glm::lookAt(glm::vec3(80.0f, 24.0f, 106.0f), glm::vec3(80.0f, 0.0f, 80.0f), glm::vec3(0.0f, 1.0f, 0.0f)),
                                   glm::vec3(80.0f, 24.0f, 106.0f));

                SceneRenderSettings settings = TestSupport::MakeMinimalRenderSettings();
                settings.GeometryRouteMode = GeometryVisibilityMode::CPUForward;
                settings.EnableBindlessMaterials = true;
                settings.EnableTerrainRVT = true;
                settings.TerrainRVTMaxBakesPerFrame = 8u;
                settings.TerrainRVTTileWorldSizeMeters = 16.0f;
                settings.EnableGTAO = true;
                settings.EnableShadows = false;
                SceneRenderSettings offSettings = settings;
                offSettings.EnableTerrainRVT = false;

                auto& rvtPool = TerrainRVTPagePool::Get();
                rvtPool.Shutdown();

                auto extractGpuPassMs = [&](const char* passName) -> double {
                    if (!renderer.IsLastGPUTimestampValid()) return 0.0;
                    for (const auto& p : renderer.GetLastGPUTimingFrame().Passes) {
                        if (p.Name == passName) return p.Milliseconds;
                    }
                    return 0.0;
                };

                // 1. Warm Corner A (6 frames * 8 = 48 tiles centered around camA) -> leave Corner B uncached!
                for (int f = 0; f < 6; ++f) {
                    RenderWorld rw = ExtractRenderWorld(scene);
                    ok &= Check(ResolveRenderWorldResources(rw), "Resolve 8L CornerA failed");
                    renderer.RenderWorldView(rw, camA, &col1440, &dep1440, settings, nullptr, {}, f == 0);
                    ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful(),
                                std::string(backendName) + ": 8L CornerA warmup failed");
                }
                const auto bStats = renderer.GetLastDrawBatchStats();
                metrics.BatchedDraws = bStats.BindlessCustomBatchedDrawCalls;
                metrics.CollapsedDraws = bStats.BindlessCustomCollapsedDraws;
                ok &= Check(metrics.BatchedDraws == 1u && metrics.CollapsedDraws >= 1u,
                            std::string(backendName) + ": 8L 1440p must keep 1-draw batching");

                std::vector<uint32_t> pxAOn, pxAOff;
                ok &= Check(ReadbackRGBA8(device, col1440, kW, kH, pxAOn), "Readback 8L CornerA RVT ON failed");
                RenderWorld rwAOff = ExtractRenderWorld(scene);
                ok &= Check(ResolveRenderWorldResources(rwAOff), "Resolve 8L CornerA OFF failed");
                renderer.RenderWorldView(rwAOff, camA, &col1440, &dep1440, offSettings, nullptr, {}, true);
                ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful() &&
                            ReadbackRGBA8(device, col1440, kW, kH, pxAOff), "Render/readback 8L CornerA OFF failed");
                metrics.Parity8Layer1440pPsnr = ComputePSNRRGBA8(pxAOn, pxAOff, kW, kH);
                ok &= Check(metrics.Parity8Layer1440pPsnr >= 40.0,
                            std::string(backendName) + ": 8L 1440p RVT parity PSNR < 40 dB (got " +
                            std::to_string(metrics.Parity8Layer1440pPsnr) + ")");

                // 2. Camera-cut teleport to uncached Corner B (+80, +80): frame-0 parity & bake spike
                RenderWorld rwTeleOn = ExtractRenderWorld(scene);
                ok &= Check(ResolveRenderWorldResources(rwTeleOn), "Resolve teleport failed");
                renderer.RenderWorldView(rwTeleOn, camB, &col1440, &dep1440, settings, nullptr, {}, false);
                ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful(), "Teleport frame 0 failed");
                renderer.ConsumeReadyGPUTimestamps();
                metrics.TeleportBakeGpuMs = extractGpuPassMs("TerrainRVTBake");

                std::vector<uint32_t> pxTeleOn, pxTeleOff;
                ok &= Check(ReadbackRGBA8(device, col1440, kW, kH, pxTeleOn), "Readback teleport frame 0 failed");
                renderer.RenderWorldView(rwTeleOn, camB, &col1440, &dep1440, offSettings, nullptr, {}, true);
                ok &= Check(device.WaitIdle() && ReadbackRGBA8(device, col1440, kW, kH, pxTeleOff),
                            "Readback teleport direct splat failed");
                metrics.TeleportFrame0Psnr = ComputePSNRRGBA8(pxTeleOn, pxTeleOff, kW, kH);
                ok &= Check(metrics.TeleportFrame0Psnr >= 40.0,
                            std::string(backendName) + ": Camera-cut frame-0 PSNR < 40 dB (got " +
                            std::to_string(metrics.TeleportFrame0Psnr) + ")");

                // 3. Warm Corner B, sculpt/splat-paint high-contrast GoldSand patch under camB, verify re-bake & visual update
                for (int f = 0; f < 6; ++f) {
                    RenderWorld rw = ExtractRenderWorld(scene);
                    ok &= Check(ResolveRenderWorldResources(rw), "Warm CornerB failed");
                    renderer.RenderWorldView(rw, camB, &col1440, &dep1440, settings, nullptr, {}, false);
                    ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful(), "Warm CornerB render failed");
                }
                std::vector<uint32_t> preSculptPx, postSculptPx, postOffPx;
                ok &= Check(ReadbackRGBA8(device, col1440, kW, kH, preSculptPx), "Readback pre-sculpt failed");
                const uint64_t bakedPreSculpt = rvtPool.GetStats().BakedPageCount;

                if (comp && fnSetSplat && fnCommitDirty) {
                    for (uint32_t py = 0u; py < 32u; ++py) {
                        for (uint32_t px = 0u; px < 32u; ++px) {
                            for (uint32_t l = 0u; l < 8u; ++l) {
                                fnSetSplat(comp, 15u, px, py, l, (l == 3u) ? 255u : 0u); // Layer 3 Sand over chunk (3,3) [+64..+128]^2
                            }
                        }
                    }
                    ok &= Check(fnCommitDirty(comp, 0x4u), std::string(backendName) + ": kite_terrain_commit_dirty failed");
                    scene.OnUpdateRuntime(0.016f, &phys);
                    session.Drain();
                    scene.NotifyTerrainSurfaceModified(64.0, 64.0, 128.0, 128.0);
                }
                SceneRenderSettings rebakeSet = settings;
                rebakeSet.TerrainRVTMaxBakesPerFrame = 16u;
                for (int f = 0; f < 2; ++f) {
                    RenderWorld rw = ExtractRenderWorld(scene);
                    ok &= Check(ResolveRenderWorldResources(rw), "Resolve post-sculpt failed");
                    renderer.RenderWorldView(rw, camB, &col1440, &dep1440, rebakeSet, nullptr, {}, false);
                    ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful(), "Render post-sculpt failed");
                }
                ok &= Check(rvtPool.GetStats().BakedPageCount > bakedPreSculpt,
                            std::string(backendName) + ": Sculpt/splat edit must re-bake RVT pages");
                ok &= Check(ReadbackRGBA8(device, col1440, kW, kH, postSculptPx), "Readback post-sculpt failed");
                RenderWorld rwPostOff = ExtractRenderWorld(scene);
                ok &= Check(ResolveRenderWorldResources(rwPostOff), "Resolve post-sculpt OFF failed");
                renderer.RenderWorldView(rwPostOff, camB, &col1440, &dep1440, offSettings, nullptr, {}, true);
                ok &= Check(device.WaitIdle() && ReadbackRGBA8(device, col1440, kW, kH, postOffPx),
                            "Readback post-sculpt OFF failed");
                metrics.SculptRefreshPsnr = ComputePSNRRGBA8(postSculptPx, postOffPx, kW, kH);
                metrics.SculptDeltaPsnr = ComputePSNRRGBA8(preSculptPx, postSculptPx, kW, kH);
                ok &= Check(metrics.SculptRefreshPsnr >= 40.0 && metrics.SculptDeltaPsnr < 35.0,
                            std::string(backendName) + ": Sculpt invalidation refresh check failed");

                // 4. 64-step live orbit -> 0 B VRAM growth
                const uint64_t orbitStartTex =
                    MemoryTelemetryRegistry::Get().GetDomainStats(MemoryDomain::RHI_Textures).CurrentBytes;
                const uint64_t orbitStartPool = rvtPool.GetStats().BackingBytes;
                for (uint32_t s = 0u; s < 64u; ++s) {
                    const float a = static_cast<float>(s) * (6.2831853f / 64.0f);
                    const glm::vec3 p(std::cos(a) * 60.0f, 32.0f, std::sin(a) * 60.0f);
                    camA.SetViewMatrix(glm::lookAt(p, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f)), p);
                    RenderWorld rw = ExtractRenderWorld(scene);
                    ok &= Check(ResolveRenderWorldResources(rw), "Orbit resolve failed");
                    renderer.RenderWorldView(rw, camA, &col1440, &dep1440, settings, nullptr, {}, false);
                    ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful(), "Orbit render failed");
                }
                const uint64_t orbitEndTex =
                    MemoryTelemetryRegistry::Get().GetDomainStats(MemoryDomain::RHI_Textures).CurrentBytes;
                const uint64_t orbitEndPool = rvtPool.GetStats().BackingBytes;
                metrics.OrbitVramGrowthBytes = (orbitEndTex - orbitStartTex) + (orbitEndPool - orbitStartPool);
                ok &= Check(metrics.OrbitVramGrowthBytes == 0ull,
                            std::string(backendName) + ": Live 64-step orbit grew VRAM");

                // 4b. Pipelined multi-frame overview convergence (no WaitIdle between frames):
                // Verifies GPU-timeline indirection uploads succeed under in-flight frames with 0 black outer tiles.
                if (!benchmarkMode) {
                    rvtPool.Shutdown();
                    PerspectiveCamera overviewCam(55.0f, static_cast<float>(kW) / static_cast<float>(kH), 0.1f, 800.0f);
                    const glm::vec3 overviewEye(0.0f, 180.0f, 120.0f);
                    overviewCam.SetViewMatrix(
                        glm::lookAt(overviewEye, glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f)),
                        overviewEye);
                    RenderWorld rwOverview = ExtractRenderWorld(scene);
                    ok &= Check(ResolveRenderWorldResources(rwOverview), "Resolve pipelined overview world failed");

                    for (int f = 0; f < 36; ++f) {
                        renderer.RenderWorldView(rwOverview, overviewCam, &col1440, &dep1440, settings, nullptr, {}, f == 0);
                        ok &= Check(renderer.WasLastRenderSuccessful(),
                                    std::string(backendName) + ": Pipelined overview frame failed");
                    }
                    ok &= Check(device.WaitIdle(), std::string(backendName) + ": WaitIdle after pipelined overview failed");

                    const auto overviewStats = rvtPool.GetStats();
                    ok &= Check(overviewStats.ResidentPageCount == 256u && overviewStats.DirtyPageCount == 0u &&
                                overviewStats.BakedPageCount >= 256ull,
                                std::string(backendName) + ": Pipelined overview did not converge all 256 tiles");

                    std::vector<uint32_t> pxOverviewOn, pxOverviewOff;
                    ok &= Check(ReadbackRGBA8(device, col1440, kW, kH, pxOverviewOn),
                                "Readback pipelined overview RVT ON failed");
                    renderer.RenderWorldView(rwOverview, overviewCam, &col1440, &dep1440, offSettings, nullptr, {}, true);
                    ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful() &&
                                ReadbackRGBA8(device, col1440, kW, kH, pxOverviewOff),
                                "Render/readback pipelined overview RVT OFF failed");

                    const double overviewPsnr = ComputePSNRRGBA8(pxOverviewOn, pxOverviewOff, kW, kH);
                    size_t blackUnbakedPx = 0u;
                    const size_t totalPx = static_cast<size_t>(kW) * kH;
                    for (size_t pi = 0u; pi < totalPx; ++pi) {
                        const uint32_t on = pxOverviewOn[pi];
                        const uint32_t off = pxOverviewOff[pi];
                        const uint32_t onMax = (std::max)({ on & 0xFFu, (on >> 8u) & 0xFFu, (on >> 16u) & 0xFFu });
                        const uint32_t offMax = (std::max)({ off & 0xFFu, (off >> 8u) & 0xFFu, (off >> 16u) & 0xFFu });
                        if (onMax < 8u && offMax > 30u) {
                            ++blackUnbakedPx;
                        }
                    }
                    std::cout << "[PIPELINED-OVERVIEW] " << backendName
                              << " Resident=" << overviewStats.ResidentPageCount
                              << " Dirty=" << overviewStats.DirtyPageCount
                              << " PSNR=" << overviewPsnr
                              << "dB BlackUnbakedPx=" << blackUnbakedPx << "\n";
                    ok &= Check(overviewPsnr >= 40.0 && blackUnbakedPx == 0u,
                                std::string(backendName) + ": Pipelined overview parity PSNR=" +
                                std::to_string(overviewPsnr) + " dB, blackUnbakedPx=" +
                                std::to_string(blackUnbakedPx));
                }

                // 5. Opt-in --benchmark --no-validation scorecard @ 2560x1440 (saturate all 256 tiles cleanly first)
                if (benchmarkMode) {
                    camA.SetViewMatrix(glm::lookAt(glm::vec3(0.0f, 32.0f, 64.0f), glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f)),
                                       glm::vec3(0.0f, 32.0f, 64.0f));
                    for (int w = 0; w < 24; ++w) {
                        RenderWorld rw = ExtractRenderWorld(scene);
                        (void)ResolveRenderWorldResources(rw);
                        renderer.RenderWorldView(rw, camA, &col1440, &dep1440, rebakeSet, nullptr, {}, w == 0);
                        device.WaitIdle();
                        renderer.ConsumeReadyGPUTimestamps();
                    }
                    RenderWorld rwSteady = ExtractRenderWorld(scene);
                    ok &= Check(ResolveRenderWorldResources(rwSteady), "Resolve steady benchmark world failed");

                    SceneRenderSettings benchOn = settings;
                    benchOn.EnableGTAO = false;
                    SceneRenderSettings benchOff = offSettings;
                    benchOff.EnableGTAO = false;

                    double sumOpaque = 0.0, sumBake = 0.0, sumDirect = 0.0;
                    uint32_t gpuSamples = 0u, directSamples = 0u;
                    for (int w = 0; w < 16; ++w) {
                        renderer.RenderWorldView(rwSteady, camA, &col1440, &dep1440, benchOn, nullptr, {}, w == 0);
                        renderer.ConsumeReadyGPUTimestamps();
                    }
                    device.WaitIdle();
                    renderer.ConsumeReadyGPUTimestamps();
                    for (int f = 0; f < 120; ++f) {
                        renderer.RenderWorldView(rwSteady, camA, &col1440, &dep1440, benchOn, nullptr, {}, false);
                        renderer.ConsumeReadyGPUTimestamps();
                        if (renderer.IsLastGPUTimestampValid()) {
                            sumOpaque += extractGpuPassMs("OpaqueAndSky");
                            sumBake += extractGpuPassMs("TerrainRVTBake");
                            ++gpuSamples;
                        }
                    }
                    device.WaitIdle();
                    renderer.ConsumeReadyGPUTimestamps();
                    for (int w = 0; w < 8; ++w) {
                        renderer.RenderWorldView(rwSteady, camA, &col1440, &dep1440, benchOff, nullptr, {}, w == 0);
                        renderer.ConsumeReadyGPUTimestamps();
                    }
                    device.WaitIdle();
                    renderer.ConsumeReadyGPUTimestamps();
                    for (int f = 0; f < 40; ++f) {
                        renderer.RenderWorldView(rwSteady, camA, &col1440, &dep1440, benchOff, nullptr, {}, false);
                        renderer.ConsumeReadyGPUTimestamps();
                        if (renderer.IsLastGPUTimestampValid()) {
                            sumDirect += extractGpuPassMs("OpaqueAndSky");
                            ++directSamples;
                        }
                    }
                    device.WaitIdle();
                    renderer.ConsumeReadyGPUTimestamps();
                    if (gpuSamples > 0u) {
                        metrics.SteadyOpaqueGpuMs = sumOpaque / static_cast<double>(gpuSamples);
                        metrics.SteadyBakeGpuMs = sumBake / static_cast<double>(gpuSamples);
                    }
                    if (directSamples > 0u) {
                        metrics.DirectSplatOpaqueGpuMs = sumDirect / static_cast<double>(directSamples);
                    }
                    ok &= Check(gpuSamples > 0u && metrics.SteadyOpaqueGpuMs <= 1.0,
                                std::string(backendName) + ": 1440p 8L OpaqueAndSky GPU exceeded 1.0 ms");
                    ok &= Check(metrics.TeleportBakeGpuMs <= 1.5,
                                std::string(backendName) + ": Camera-cut TerrainRVTBake GPU exceeded 1.5 ms");
                }

                std::cout << "[M54-RVT] " << backendName
                          << " 8L_1440p_PSNR=" << metrics.Parity8Layer1440pPsnr
                          << "dB TeleF0_PSNR=" << metrics.TeleportFrame0Psnr
                          << "dB SculptRefresh_PSNR=" << metrics.SculptRefreshPsnr
                          << "dB SculptDelta_PSNR=" << metrics.SculptDeltaPsnr
                          << "dB TeleBakeMs=" << metrics.TeleportBakeGpuMs
                          << " SteadyOpaqueMs=" << metrics.SteadyOpaqueGpuMs
                          << " DirectOpaqueMs=" << metrics.DirectSplatOpaqueGpuMs
                          << " OrbitVRAMDelta=" << metrics.OrbitVramGrowthBytes << "B\n";

                scene.OnRuntimeStop();
                rvtPool.Shutdown();
            }
            device.WaitIdle();
            renderer.Shutdown();
        }
        terrainDll.Unload();
        session.Stop();
    }
    EngineSubsystemRegistry::Get().ShutdownAll();

    const uint64_t valErrors = GetRHIValidationErrorCount() - valStart;
    ok &= Check(valErrors == 0ull, std::string(backendName) + ": expected 0 NRI validation errors");
    if (outMetrics) *outMetrics = metrics;

    RHIBindlessRegistry::Get().Shutdown();
    RHIPipelineCache::Get().Clear();
    device.Shutdown();
    if (RHIShaderCompiler::Get().IsInitialized()) {
        RHIShaderCompiler::Get().Shutdown();
    }
    return ok;
}

bool WriteRVTJson(const std::filesystem::path& outPath, const BackendRVTMetrics& dx, const BackendRVTMetrics& vk) {
    std::error_code ec;
    std::filesystem::create_directories(outPath.parent_path(), ec);
    std::ofstream f(outPath, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) return false;
    auto emitBackend = [&](const BackendRVTMetrics& m, bool comma) {
        f << "    \"" << m.Backend << "\": {\n"
          << "      \"parity_8layer_1440p_psnr_db\": " << m.Parity8Layer1440pPsnr << ",\n"
          << "      \"teleport_frame0_psnr_db\": " << m.TeleportFrame0Psnr << ",\n"
          << "      \"sculpt_refresh_psnr_db\": " << m.SculptRefreshPsnr << ",\n"
          << "      \"sculpt_delta_psnr_db\": " << m.SculptDeltaPsnr << ",\n"
          << "      \"orbit_vram_growth_bytes\": " << m.OrbitVramGrowthBytes << ",\n"
          << "      \"teleport_bake_gpu_ms\": " << m.TeleportBakeGpuMs << ",\n"
          << "      \"steady_opaque_and_sky_gpu_ms\": " << m.SteadyOpaqueGpuMs << ",\n"
          << "      \"steady_bake_gpu_ms\": " << m.SteadyBakeGpuMs << ",\n"
          << "      \"direct_splat_opaque_and_sky_gpu_ms\": " << m.DirectSplatOpaqueGpuMs << ",\n"
          << "      \"batched_draws\": " << m.BatchedDraws << ",\n"
          << "      \"collapsed_draws\": " << m.CollapsedDraws << "\n"
          << "    }" << (comma ? "," : "") << "\n";
    };
    f << "{\n  \"resolution\": \"2560x1440\",\n  \"terrain_layers\": 8,\n  \"gtao_enabled\": false,\n  \"backends\": {\n";
    emitBackend(dx, true);
    emitBackend(vk, false);
    f << "  }\n}\n";
    return f.good();
}

bool TestTerrainRVTGPU(bool enableValidation, bool benchmarkMode, const std::filesystem::path& jsonOut) {
    BackendRVTMetrics dx{}, vk{};
    bool ok = true;
    ok &= TestTerrainRVTOnBackend(RHIType::Direct3D12, enableValidation, benchmarkMode, &dx);
    ok &= TestTerrainRVTOnBackend(RHIType::Vulkan, enableValidation, benchmarkMode, &vk);
    if (ok && !jsonOut.empty()) {
        ok &= Check(WriteRVTJson(jsonOut, dx, vk), "WriteRVTJson failed: " + jsonOut.string());
    }
    return ok;
}

} // namespace

int main(int argc, char** argv) {
    bool runGpu = false;
    bool benchmarkMode = false;
    bool enableValidation = true;
    std::filesystem::path jsonOut;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--gpu") runGpu = true;
        else if (arg == "--benchmark") { benchmarkMode = true; runGpu = true; }
        else if (arg == "--no-validation") enableValidation = false;
        else if (arg == "--json-out" && i + 1 < argc) jsonOut = argv[++i];
    }

    bool ok = true;
    if (runGpu) {
        ok &= TestTerrainRVTGPU(enableValidation, benchmarkMode, jsonOut);
    } else {
        ok &= TestTerrainRVTPagePoolCPU();
    }

    std::cout << (ok ? "[PASS]" : "[FAIL]") << " KiteM54TerrainRVTTests\n";
    return ok ? 0 : 1;
}
