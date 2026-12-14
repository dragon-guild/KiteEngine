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
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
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

    // 5. P20 TerrainRVTBake.hlsl DXIL + SPIR-V compilation & <= 64 DWORD root signature check
    {
        const std::filesystem::path shaderDir = std::filesystem::path(KITE_SOURCE_DIR) / "Engine/Resources/Shaders";
        RHIShaderLibrary::Get().SetShaderRootDirectory(shaderDir);
        if (!RHIShaderCompiler::Get().IsInitialized() && !RHIShaderCompiler::Get().Init()) {
            ok &= Check(false, "RHIShaderCompiler::Init failed");
        } else {
            RHI::LoadedShaderSource loaded{};
            std::string loadErr;
            ok &= Check(RHIShaderLibrary::Get().LoadShader("TerrainRVTBake.hlsl", loaded, &loadErr),
                        "LoadShader TerrainRVTBake.hlsl failed: " + loadErr);
            if (ok) {
                for (const RHIShaderFormat fmt : { RHIShaderFormat::DXIL, RHIShaderFormat::SPIRV }) {
                    RHIShaderCompileDesc cd{};
                    cd.Source = loaded.Source;
                    cd.SourcePath = "TerrainRVTBake.hlsl";
                    cd.EntryPoint = "CSTerrainRVTBake";
                    cd.Stage = RHIShaderStage::Compute;
                    cd.Format = fmt;
                    cd.ShaderModel = "6_0";
                    cd.HLSLVersion = "2021";
                    cd.Optimization = true;
                    cd.EnableVulkanDXLayout = true;
                    cd.IncludeDirs = loaded.IncludeDirs;
                    const auto res = RHIShaderCompiler::Get().Compile(cd);
                    ok &= Check(res.Success && res.Bytecode.IsValid(),
                                "TerrainRVTBake.hlsl compile failed: " + res.ErrorMessage);
                    if (res.Success && fmt == RHIShaderFormat::DXIL) {
                        const uint32_t dwords = ShaderPrewarmer::EstimateD3D12RootSignatureDwords(res.Reflection);
                        ok &= Check(dwords <= 64u, "TerrainRVTBake root signature exceeded 64 DWORDs");
                    }
                }
            }
            RHIShaderCompiler::Get().Shutdown();
        }
    }

    return ok;
}

bool TestTerrainRVTResidencyAndBakeOnBackend(RHIType backend) {
    const char* backendName = (backend == RHIType::Vulkan) ? "Vulkan" : "D3D12";
    RHIShaderLibrary::Get().SetShaderRootDirectory(std::filesystem::path(KITE_SOURCE_DIR) / "Engine/Resources/Shaders");

    RHIDeviceDesc devDesc{};
    devDesc.PreferredBackend = backend;
    devDesc.EnableValidation = true;
    devDesc.Headless = true;
    devDesc.AllowFallback = false;

    auto& device = RHIDevice::Get();
    if (!device.Init(devDesc)) {
        std::cerr << "[FAIL] RHIDevice::Init failed for " << backendName << "\n";
        return false;
    }

    bool ok = true;
    const uint64_t valStart = GetRHIValidationErrorCount();
    const uint64_t epoch = device.GetEpoch();

    // Part A: P19 Pool Residency + 0 VRAM growth
    {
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

    // Part B: P20 TerrainRVTBakePass + Sculpt/Carve Invalidation through RHISceneRenderer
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
        {
            RHITexture col, dep;
            auto colDesc = RHITextureDesc::RenderTarget2D(256u, 256u, RHITextureFormat::RGBA8_UNORM, "M54RVTCol");
            colDesc.Usage = colDesc.Usage | RHITextureUsage::ShaderResource | RHITextureUsage::CopySource;
            ok &= Check(col.Init(colDesc) && dep.Init(RHITextureDesc::DepthStencil2D(256u, 256u, RHITextureFormat::D32_FLOAT, "M54RVTDep")),
                        "Create RVT test render targets failed");

            RHISceneRenderer renderer;
            ok &= Check(renderer.Init(device, true), std::string(backendName) + " RHISceneRenderer::Init failed");
            {
                PhysicsScene phys{};
                Scene scene;
                Entity sunEnt = scene.CreateEntity("Sun");
                auto& sc = sunEnt.AddComponent<DirectionalLightComponent>();
                sc.DirectionMode = SunDirectionMode::AzimuthElevation;
                sc.Azimuth = 45.0f;
                sc.Elevation = 58.0f;
                sc.Intensity = 3.2f;
                sc.AmbientIntensity = 0.25f;
                sc.CastShadows = false;

                Entity terrEnt = scene.CreateEntity("Terrain");
                auto& tc = terrEnt.GetComponent<TransformComponent>();
                KiteTerrain::NativeTerrain init{};
                init.Width = 129u;
                init.Depth = 129u;
                init.ChunkSize = 33u;
                init.Spacing = 0.5f; // 64m x 64m = 16 tiles @ 16m
                const float halfSpan = 0.5f * static_cast<float>(init.Width - 1u) * init.Spacing;
                tc.Translation = { -halfSpan, 0.0f, -halfSpan };
                init.MaterialPath = BuiltinMasterMaterials::kTerrainSplat;
                init.RenderMode = KiteTerrain::TerrainRenderMode::MeshLODOrNanite;
                init.EnsureRuntimeStorage(true);
                ok &= Check(scene.DeserializeExtension(terrEnt, "KitePlugin_6b6974652e7465727261696e2f5465727261696e",
                                                       MakePluginSectionLines(2u, true, false, init.Write())),
                            "Attach Terrain failed");

                scene.OnRuntimeStart(&phys);
                session.Drain();
                scene.OnUpdateRuntime(0.016f, &phys);
                session.Drain();

                PerspectiveCamera cam(52.0f, 1.0f, 0.1f, 300.0f);
                cam.SetViewMatrix(glm::lookAt(glm::vec3(0.0f, 38.0f, 52.0f), glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f)),
                                  glm::vec3(0.0f, 38.0f, 52.0f));
                SceneRenderSettings settings = TestSupport::MakeMinimalRenderSettings();
                settings.GeometryRouteMode = GeometryVisibilityMode::CPUForward;
                settings.EnableBindlessMaterials = true;
                settings.EnableTerrainRVT = true;
                settings.TerrainRVTMaxBakesPerFrame = 4u;
                settings.TerrainRVTTileWorldSizeMeters = 16.0f;
                settings.EnableGTAO = true;
                settings.EnableShadows = false;

                auto& rvtPool = TerrainRVTPagePool::Get();
                rvtPool.Shutdown();

                // 64m x 64m terrain @ 16m/tile = 16 tiles; capped at 4 bakes/frame -> 4 frames to saturate cleanly
                for (int f = 0; f < 5; ++f) {
                    RenderWorld rw = ExtractRenderWorld(scene);
                    ok &= Check(ResolveRenderWorldResources(rw), "ResolveRenderWorldResources failed");
                    renderer.RenderWorldView(rw, cam, &col, &dep, settings, nullptr, {}, f == 0);
                    ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful(),
                                std::string(backendName) + ": TerrainRVTBake render frame failed");
                }
                const auto statsWarm = rvtPool.GetStats();
                ok &= Check(statsWarm.ResidentPageCount == 16u && statsWarm.BakedPageCount == 16ull && statsWarm.DirtyPageCount == 0u,
                            std::string(backendName) + ": Expected 16 baked resident RVT tiles after budgeted warmup");

                // P21 O(1) RVT fast path parity vs direct splat (EnableTerrainRVT=false) + 1-draw batching
                const auto rvtOnStats = renderer.GetLastDrawBatchStats();
                ok &= Check(rvtOnStats.BindlessCustomBatchedDrawCalls >= 1u && rvtOnStats.BindlessCustomCollapsedDraws >= 15u,
                            std::string(backendName) + ": RVT fast path must preserve 1-draw instanced terrain batching");
                std::vector<uint32_t> rvtOnPx, rvtOffPx;
                ok &= Check(ReadbackRGBA8(device, col, 256u, 256u, rvtOnPx),
                            std::string(backendName) + ": Readback RVT ON failed");

                SceneRenderSettings offSettings = settings;
                offSettings.EnableTerrainRVT = false;
                RenderWorld rwOff = ExtractRenderWorld(scene);
                ok &= Check(ResolveRenderWorldResources(rwOff), "Resolve RVT OFF RenderWorld failed");
                renderer.RenderWorldView(rwOff, cam, &col, &dep, offSettings, nullptr, {}, true);
                ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful() &&
                            ReadbackRGBA8(device, col, 256u, 256u, rvtOffPx),
                            std::string(backendName) + ": Render/readback RVT OFF failed");
                const double rvtParityPsnr = ComputePSNRRGBA8(rvtOnPx, rvtOffPx, 256u, 256u);
                std::cout << "[PARITY] " << backendName << " Terrain RVT ON vs OFF PSNR=" << rvtParityPsnr
                          << " dB BatchedDraws=" << rvtOnStats.BindlessCustomBatchedDrawCalls
                          << " Collapsed=" << rvtOnStats.BindlessCustomCollapsedDraws << "\n";
                ok &= Check(rvtParityPsnr >= 40.0,
                            std::string(backendName) + ": Terrain RVT ON vs OFF parity PSNR must be >= 40 dB (got " +
                            std::to_string(rvtParityPsnr) + " dB)");

                // Simulate sculpt stroke dirtying [-4..4]^2 (crosses center 4 tiles around origin)
                const uint64_t bakesBeforeDirty = statsWarm.BakedPageCount;
                scene.NotifyTerrainSurfaceModified(-4.0, -4.0, 4.0, 4.0);
                RenderWorld rwDirty = ExtractRenderWorld(scene);
                ok &= Check(ResolveRenderWorldResources(rwDirty), "Resolve dirty RenderWorld failed");
                ok &= Check(!rwDirty.TerrainDirtyRects.empty(), "ExtractRenderWorld must drain TerrainDirtyRects");
                renderer.RenderWorldView(rwDirty, cam, &col, &dep, settings, nullptr, {}, false);
                ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful(),
                            std::string(backendName) + ": TerrainRVTBake dirty re-bake failed");

                const auto statsRebaked = rvtPool.GetStats();
                ok &= Check(statsRebaked.BakedPageCount > bakesBeforeDirty && statsRebaked.DirtyPageCount == 0u,
                            std::string(backendName) + ": Sculpt invalidation must trigger clean RVT re-bake");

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

    RHIBindlessRegistry::Get().Shutdown();
    RHIPipelineCache::Get().Clear();
    device.Shutdown();
    if (RHIShaderCompiler::Get().IsInitialized()) {
        RHIShaderCompiler::Get().Shutdown();
    }
    return ok;
}

bool TestTerrainRVTGPU() {
    bool ok = true;
    ok &= TestTerrainRVTResidencyAndBakeOnBackend(RHIType::Direct3D12);
    ok &= TestTerrainRVTResidencyAndBakeOnBackend(RHIType::Vulkan);
    return ok;
}

} // namespace

int main(int argc, char** argv) {
    bool runGpu = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--gpu") {
            runGpu = true;
        }
    }

    bool ok = true;
    if (runGpu) {
        ok &= TestTerrainRVTGPU();
    } else {
        ok &= TestTerrainRVTPagePoolCPU();
    }

    std::cout << (ok ? "[PASS]" : "[FAIL]") << " KiteM54TerrainRVTTests\n";
    return ok ? 0 : 1;
}
