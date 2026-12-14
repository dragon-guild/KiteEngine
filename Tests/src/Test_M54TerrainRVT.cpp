#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

#include <Kite/MemoryTelemetry.hpp>
#include <Kite/TerrainRVTPagePool.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIDiagnostics.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace Kite;
using namespace Kite::RHI;

bool Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
    }
    return cond;
}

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
        // Fill exact 16 slots (4x4 tiles = 64m x 64m) across 2 ticks of 8 bakes
        for (int pass = 0; pass < 2; ++pass) {
            pool.PlanFrameBakes(-32.0, -32.0, 32.0, 32.0, 8u, static_cast<uint64_t>(2 + pass), jobs);
        }
        auto stats = pool.GetStats();
        ok &= Check(stats.PhysicalSlotCapacity == 16u, "Expected 16 physical slots");
        ok &= Check(stats.ResidentPageCount == 16u, "Expected 16 resident tiles before eviction");
        ok &= Check(stats.EvictionCount == 0ull, "Expected 0 evictions while capacity <= 16");

        // Move camera far away to force LRU eviction when new tiles enter window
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

        // Camera physically at (+50004.0, 0, -49992.0) represented via +/-50km ViewOriginD
        const glm::dvec3 originPos(50000.0, 0.0, -50000.0);
        const glm::vec3 relCamA(4.0f, 10.0f, 8.0f);
        pool.UpdateCameraWindow(originPos, relCamA, 100ull);
        const auto winA = pool.GetWindowState();
        // floor(50004 / 16) = 3125, minus halfDim(16) = 3109
        // floor(-49992 / 16) = -3125, minus halfDim(16) = -3141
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

        // Rebase ViewOriginD to (-50000, 0, +50000) while staying on same physical world point?
        // Here test moving origin by +100000 in opposite direction while keeping world point fixed:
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

        // Sculpt stroke at [18..30] x [18..30] lies purely inside tile (1, 1)
        pool.InvalidateWorldRect(18.0, 18.0, 30.0, 30.0);
        const auto statsAfter = pool.GetStats();
        ok &= Check(statsAfter.DirtyPageCount == 1u,
                    "Single-tile sculpt stroke must dirty exactly 1 tile");
        uint32_t sx = 0u, sy = 0u;
        bool d11 = false, d00 = true;
        ok &= Check(pool.LookupTile(1, 1, sx, sy, &d11) && d11, "Tile (1,1) must be marked dirty");
        ok &= Check(pool.LookupTile(0, 0, sx, sy, &d00) && !d00, "Tile (0,0) must remain clean");

        // Re-baking only schedules dirty tile (1,1)
        pool.PlanFrameBakes(0.0, 0.0, 64.0, 64.0, 8u, 10ull, jobs);
        ok &= Check(jobs.size() == 1u && jobs[0].TileX == 1 && jobs[0].TileZ == 1,
                    "Incremental re-bake must target only invalidated tile (1,1)");
    }

    return ok;
}

bool TestTerrainRVTResidencyOnBackend(RHIType backend) {
    const char* backendName = (backend == RHIType::Vulkan) ? "Vulkan" : "D3D12";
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
    ok &= Check(pool.GetAlbedoRoughAtlasTexture() && pool.GetAlbedoRoughAtlasTexture()->IsValid(),
                "RVT AlbedoRough atlas texture invalid");
    ok &= Check(pool.GetNormalORMAtlasTexture() && pool.GetNormalORMAtlasTexture()->IsValid(),
                "RVT NormalORM atlas texture invalid");
    ok &= Check(pool.GetIndirectionTexture() && pool.GetIndirectionTexture()->IsValid(),
                "RVT Indirection texture invalid");

    const uint64_t baseRhiTexBytes =
        MemoryTelemetryRegistry::Get().GetDomainStats(MemoryDomain::RHI_Textures).CurrentBytes;
    const uint64_t basePoolBytes = pool.GetStats().BackingBytes;
    ok &= Check(basePoolBytes >= 32ull * 1024ull * 1024ull,
                "Expected >= 32MB physical atlas backing bytes");

    // 64-step 360-degree camera orbit across +/-200m terrain: 0 VRAM growth allowed
    for (uint32_t step = 0u; step < 64u; ++step) {
        const float angle = static_cast<float>(step) * (6.2831853f / 64.0f);
        const glm::vec3 camPos(std::cos(angle) * 180.0f, 25.0f, std::sin(angle) * 180.0f);
        pool.UpdateCameraWindow(glm::dvec3(0.0), camPos, 10ull + step);
        pool.PlanFrameBakes(-256.0, -256.0, 256.0, 256.0, 8u, 10ull + step, jobs);
        ok &= Check(pool.EnsureGPUResources(true, epoch), "EnsureGPUResources orbit step failed");
    }
    device.WaitIdle();

    const uint64_t endRhiTexBytes =
        MemoryTelemetryRegistry::Get().GetDomainStats(MemoryDomain::RHI_Textures).CurrentBytes;
    const uint64_t endPoolBytes = pool.GetStats().BackingBytes;
    ok &= Check(endRhiTexBytes == baseRhiTexBytes,
                std::string(backendName) + ": RHI_Textures grew during camera orbit");
    ok &= Check(endPoolBytes == basePoolBytes,
                std::string(backendName) + ": TerrainRVTPagePool backing grew during camera orbit");

    const uint64_t valErrors = GetRHIValidationErrorCount() - valStart;
    ok &= Check(valErrors == 0ull, std::string(backendName) + ": expected 0 NRI validation errors");

    pool.Shutdown();
    RHIPipelineCache::Get().Clear();
    device.Shutdown();
    if (RHIShaderCompiler::Get().IsInitialized()) {
        RHIShaderCompiler::Get().Shutdown();
    }
    return ok;
}

bool TestTerrainRVTGPU() {
    bool ok = true;
    ok &= TestTerrainRVTResidencyOnBackend(RHIType::Direct3D12);
    ok &= TestTerrainRVTResidencyOnBackend(RHIType::Vulkan);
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
