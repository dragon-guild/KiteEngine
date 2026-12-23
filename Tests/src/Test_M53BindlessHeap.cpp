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
#include <Kite/MaterialGraph.hpp>
#include <Kite/MemoryTelemetry.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneExtraction.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIDiagnostics.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <new>
#include <string>
#include <vector>

namespace {

    std::atomic<bool> g_TrackNew{ false };
    std::atomic<uint64_t> g_NewCount{ 0ull };

} // namespace

void* operator new(std::size_t sz) {
    if (g_TrackNew.load(std::memory_order_relaxed)) {
        g_NewCount.fetch_add(1ull, std::memory_order_relaxed);
    }
    void* p = std::malloc(sz ? sz : 1u);
    if (!p) throw std::bad_alloc();
    return p;
}

void operator delete(void* p) noexcept {
    std::free(p);
}

void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}

using namespace Kite;

namespace {

    bool Check(bool cond, const std::string& msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
        }
        return cond;
    }

    std::string ReadRepoFile(const char* rel) {
        std::ifstream f(std::filesystem::path(KITE_SOURCE_DIR) / rel, std::ios::binary);
        if (!f.is_open()) return {};
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    }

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

    bool ReadbackRGBA8(RHI::RHIDevice& device,
                       RHI::RHITexture& tex,
                       RHI::RHIResourceLayout currentLayout,
                       uint32_t width,
                       uint32_t height,
                       std::vector<uint8_t>& outBytes) {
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
        bd.DebugName = "S03BReadback";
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

    bool TestCpuBindlessHeapContracts() {
        bool ok = true;
        const std::string matSrc = ReadRepoFile("Engine/RHI/src/RHIBindless_Materials.cpp");
        const std::string rhiSrc = ReadRepoFile("Engine/RHI/src/RHIBindless.cpp");
        ok &= Check(!matSrc.empty() && !rhiSrc.empty(), "Failed to read RHIBindless sources");
        ok &= Check(matSrc.find("std::vector<GPUBindlessMaterialRecord>") == std::string::npos &&
                        matSrc.find("std::vector<GPUMaterialReliefRecord>") == std::string::npos,
                    "Legacy temp vector allocations must be removed from RHIBindless_Materials.cpp");
        ok &= Check(matSrc.find("RecordMaterialHeapUploadsLocked") != std::string::npos,
                    "Expected RecordMaterialHeapUploadsLocked in RHIBindless_Materials.cpp");
        ok &= Check(rhiSrc.find("HeapsDeviceLocal = true") != std::string::npos,
                    "Expected HeapsDeviceLocal = true in RHIBindless.cpp");
        std::cout << (ok ? "[PASS] TestCpuBindlessHeapContracts\n" : "[FAIL] TestCpuBindlessHeapContracts\n");
        return ok;
    }

    bool TestGpuBackendBindlessHeap(RHI::RHIType backend,
                                    const char* label,
                                    std::vector<uint8_t>& outRenderedPixels) {
        outRenderedPixels.clear();
        MemoryTelemetryRegistry::Get().ResetForTests();
        const uint64_t errBefore = RHI::GetRHIValidationErrorCount();

        auto& device = RHI::RHIDevice::Get();
        RHI::RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = backend;
        devDesc.AllowFallback = false;
        devDesc.Headless = true;
        devDesc.EnableValidation = true;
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
            auto& bindless = RHI::RHIBindlessRegistry::Get();
            if (!bindless.IsInitialized()) {
                ok &= Check(bindless.InitWithDesc({}), std::string(label) + ": RHIBindlessRegistry::InitWithDesc failed");
            }

            // 1. Verify all 3 heaps live in DeviceLocal memory and never change handles
            const auto initialDiag = bindless.GetDiagnostics();
            ok &= Check(initialDiag.HeapsDeviceLocal, std::string(label) + ": expected HeapsDeviceLocal == true");
            ok &= Check(bindless.GetMaterialHeapBuffer().GetMemoryLocation() == RHI::RHIMemoryLocation::Device,
                        std::string(label) + ": MaterialHeap must be DeviceLocal");
            ok &= Check(bindless.GetMaterialReliefHeapBuffer().GetMemoryLocation() == RHI::RHIMemoryLocation::Device,
                        std::string(label) + ": MaterialReliefHeap must be DeviceLocal");
            ok &= Check(bindless.GetMaterialGraphParamHeapBuffer().GetMemoryLocation() == RHI::RHIMemoryLocation::Device,
                        std::string(label) + ": MaterialGraphParamHeap must be DeviceLocal");

            const auto matHeapHandle0 = bindless.GetMaterialHeapBuffer().GetHandle();
            const auto relHeapHandle0 = bindless.GetMaterialReliefHeapBuffer().GetHandle();
            const auto paramHeapHandle0 = bindless.GetMaterialGraphParamHeapBuffer().GetHandle();

            // 2. Single material mutation + single param mutation must upload < 1 KB (160 B and 64 B)
            RHI::GPUBindlessMaterialRecord rec{};
            rec.BaseColor = { 0.25f, 0.75f, 0.40f, 1.0f };
            RHI::GPUMaterialReliefRecord rel{};
            const auto matHandle = bindless.RegisterMaterialRecord(rec, rel);
            std::array<float, 16> paramPayload{};
            paramPayload[0] = 1.0f;
            paramPayload[15] = 42.0f;
            const auto paramHandle = bindless.AllocateMaterialGraphParamBlock(paramPayload.data(), 64u);
            ok &= Check(matHandle.IsValid() && paramHandle.IsValid(), std::string(label) + ": handle alloc failed");
            ok &= Check(bindless.FlushMaterialHeap(), std::string(label) + ": initial FlushMaterialHeap failed");

            // Warmup command buffer for zero-alloc RecordMaterialHeapUploads check
            std::array<RHI::RHICommandBuffer, 4> cmds;
            for (auto& c : cmds) {
                ok &= Check(c.Init(device.GetGraphicsQueue()), std::string(label) + ": cmd init failed");
            }

            // Mutate single material and single param block -> measure dirty byte counts
            rec.BaseColor = { 0.85f, 0.30f, 0.20f, 1.0f };
            paramPayload[0] = 2.0f;
            ok &= Check(bindless.UpdateMaterialRecord(matHandle, rec, rel), std::string(label) + ": UpdateMaterialRecord failed");
            ok &= Check(bindless.UpdateMaterialGraphParamBlock(paramHandle, paramPayload.data(), 64u),
                        std::string(label) + ": UpdateMaterialGraphParamBlock failed");
            ok &= Check(bindless.FlushMaterialHeap(), std::string(label) + ": dirty FlushMaterialHeap failed");

            const auto dirtyDiag = bindless.GetDiagnostics();
            ok &= Check(dirtyDiag.LastMaterialUploadBytes == 160ull,
                        std::string(label) + ": expected 160 B material+relief dirty copy, got " +
                            std::to_string(dirtyDiag.LastMaterialUploadBytes));
            ok &= Check(dirtyDiag.LastParamUploadBytes == 64ull,
                        std::string(label) + ": expected 64 B param dirty copy, got " +
                            std::to_string(dirtyDiag.LastParamUploadBytes));

            // 3. Steady-state zero-alloc check on RecordMaterialHeapUploads
            {
                ok &= Check(cmds[0].Begin(), std::string(label) + ": warmup cmd Begin failed");
                rec.BaseColor.x = 0.45f;
                bindless.UpdateMaterialRecord(matHandle, rec, rel);
                bindless.UpdateMaterialGraphParamBlock(paramHandle, paramPayload.data(), 64u);
                ok &= Check(bindless.RecordMaterialHeapUploads(cmds[0]), std::string(label) + ": warmup Record failed");
                ok &= Check(cmds[0].End(), std::string(label) + ": warmup cmd End failed");
                RHI::RHICompletionToken tok{};
                ok &= Check(cmds[0].SubmitAsync(tok, device.GetGraphicsQueue()), std::string(label) + ": warmup SubmitAsync failed");
                ok &= Check(device.WaitForCompletion(tok, 2000u), std::string(label) + ": WaitForCompletion failed");
            }

            // Note: RHICommandBuffer::TransitionBuffer/KeepAlive only uses pre-reserved scratch inside RHICommandBuffer
            // and steady-state RHIBindlessRegistry::RecordMaterialHeapUploads must perform 0 temp heap/RHI buffer allocs.
            ok &= Check(cmds[1].Begin(), std::string(label) + ": alloc-check cmd Begin failed");
            const auto& telemetry = MemoryTelemetryRegistry::Get();
            const uint64_t rhiBufAllocsBefore = telemetry.GetDomainStats(MemoryDomain::RHI_Buffers).AllocationCount;
            const uint64_t rhiMemAllocsBefore = telemetry.GetDomainStats(MemoryDomain::RHI_MemoryBlocks).AllocationCount;
            const uint64_t dirtyBatchesBefore = bindless.GetDiagnostics().DirtyCopyBatches;
            g_NewCount.store(0ull, std::memory_order_relaxed);
            g_TrackNew.store(true, std::memory_order_relaxed);
            rec.BaseColor.x = 0.55f;
            paramPayload[0] = 3.0f;
            const bool u1 = bindless.UpdateMaterialRecord(matHandle, rec, rel);
            const bool u2 = bindless.UpdateMaterialGraphParamBlock(paramHandle, paramPayload.data(), 64u);
            const bool r1 = bindless.RecordMaterialHeapUploads(cmds[1]);
            g_TrackNew.store(false, std::memory_order_relaxed);
            const uint64_t allocsObserved = g_NewCount.load(std::memory_order_relaxed);
            const uint64_t rhiBufAllocsAfter = telemetry.GetDomainStats(MemoryDomain::RHI_Buffers).AllocationCount;
            const uint64_t rhiMemAllocsAfter = telemetry.GetDomainStats(MemoryDomain::RHI_MemoryBlocks).AllocationCount;
            const auto steadyDiag = bindless.GetDiagnostics();
            ok &= Check(u1 && u2 && r1, std::string(label) + ": steady-state update/record failed");
            ok &= Check(allocsObserved == 0ull,
                        std::string(label) + ": expected 0 heap allocations in steady-state bindless upload, got " +
                            std::to_string(allocsObserved));
            ok &= Check(rhiBufAllocsAfter == rhiBufAllocsBefore && rhiMemAllocsAfter == rhiMemAllocsBefore,
                        std::string(label) + ": expected 0 RHI buffer/memory block allocations during steady-state upload");
            ok &= Check(steadyDiag.DirtyCopyBatches == dirtyBatchesBefore + 1ull &&
                            steadyDiag.LastMaterialUploadBytes == 160ull &&
                            steadyDiag.LastParamUploadBytes == 64ull,
                        std::string(label) + ": unexpected dirty copy batch metrics in steady-state upload");
            ok &= Check(cmds[1].End(), std::string(label) + ": alloc-check cmd End failed");
            RHI::RHICompletionToken tok2{};
            ok &= Check(cmds[1].SubmitAsync(tok2, device.GetGraphicsQueue()), std::string(label) + ": SubmitAsync 2 failed");
            ok &= Check(device.WaitForCompletion(tok2, 2000u), std::string(label) + ": WaitForCompletion 2 failed");

            ok &= Check(bindless.UnregisterMaterialRecord(matHandle), std::string(label) + ": UnregisterMaterialRecord failed");
            ok &= Check(bindless.FreeMaterialGraphParamBlock(paramHandle), std::string(label) + ": FreeMaterialGraphParamBlock failed");
            ok &= Check(bindless.FlushMaterialHeap(), std::string(label) + ": cleanup FlushMaterialHeap failed");

            // 4. 1,000-frame create/update/retire soak + live render parity
            auto cube = RHI::RHIMesh::CreateCube(1.2f);
            RHI::RHIMaterialDesc matDesc{};
            matDesc.Name = "S03BSoakMat";
            matDesc.ShadingModel = RHI::RHIShadingModel::SolidColor;
            matDesc.BaseColor = { 0.85f, 0.35f, 0.20f, 1.0f };
            matDesc.Roughness = 0.35f;
            auto mat = std::make_shared<RHI::RHIMaterial>(matDesc);

            Scene scene;
            Entity e = scene.CreateEntity("Cube");
            const entt::entity id = static_cast<entt::entity>(e);
            scene.GetRegistry().get<TransformComponent>(id).Translation = { 0.0f, 0.0f, -3.0f };
            auto& mr = scene.GetRegistry().emplace<MeshInstance3D>(id);
            mr.RHIMeshAsset = cube;
            mr.RHIMaterialAsset = mat;
            scene.MarkTransformDirty(id);

            Entity sun = scene.CreateEntity("Sun");
            auto& dl = scene.GetRegistry().emplace<DirectionalLightComponent>(static_cast<entt::entity>(sun));
            dl.Color = { 1.0f, 0.96f, 0.90f };
            dl.Intensity = 3.0f;
            scene.UpdateWorldTransforms();

            constexpr uint32_t kW = 256u;
            constexpr uint32_t kH = 256u;
            RHI::RHITexture colorTex, depthTex;
            auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S03BCol");
            colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::CopySource | RHI::RHITextureUsage::ShaderResource;
            auto depDesc = RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S03BDep");
            ok &= Check(colorTex.Init(colDesc) && depthTex.Init(depDesc), std::string(label) + ": target init failed");

            PerspectiveCamera cam;
            cam.SetPosition({ 0.0f, 0.2f, 0.5f });
            cam.SetPerspective(55.0f, 1.0f, 0.1f, 60.0f);

            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = TestSupport::MakeMinimalRenderSettings();
            req.Settings.EnableShadows = false;
            req.Settings.EnableSkybox = false;
            req.Settings.EnableToneMapping = true;
            req.ColorTarget = &colorTex;
            req.DepthTarget = &depthTex;
            req.ViewInstanceKey = 0x5303B0ull;

            for (uint32_t f = 0u; f < 1000u && ok; ++f) {
                RHI::GPUBindlessMaterialRecord churnRec{};
                churnRec.BaseColor = { 0.1f + 0.0005f * static_cast<float>(f), 0.6f, 0.3f, 1.0f };
                const auto h = bindless.RegisterMaterialRecord(churnRec);
                std::array<float, 16> churnParam{ static_cast<float>(f) };
                const auto ph = bindless.AllocateMaterialGraphParamBlock(churnParam.data(), 64u);
                ok &= Check(h.IsValid() && ph.IsValid(), std::string(label) + ": soak handle alloc failed");
                churnRec.BaseColor.y = 0.8f;
                bindless.UpdateMaterialRecord(h, churnRec);
                churnParam[1] = 1.0f;
                bindless.UpdateMaterialGraphParamBlock(ph, churnParam.data(), 64u);

                if (f % 100u == 0u || f == 999u) {
                    RenderWorld world;
                    ExtractRenderWorldInto(scene, world, {});
                    req.CameraCut = (f == 0u);
                    req.ProfilerFrameIndex = f + 1ull;
                    const auto res = svc.RenderView(world, req);
                    ok &= Check(res.Success, std::string(label) + ": RenderView failed during soak");
                }
                const auto token = device.GetLastSubmittedToken();
                bindless.UnregisterMaterialRecord(h, token);
                bindless.FreeMaterialGraphParamBlock(ph, token);
            }

            ok &= Check(device.WaitIdle(), std::string(label) + ": final WaitIdle failed");
            ok &= Check(bindless.FlushMaterialHeap(), std::string(label) + ": final FlushMaterialHeap failed");
            ok &= Check(bindless.GetMaterialHeapBuffer().GetHandle() == matHeapHandle0 &&
                            bindless.GetMaterialReliefHeapBuffer().GetHandle() == relHeapHandle0 &&
                            bindless.GetMaterialGraphParamHeapBuffer().GetHandle() == paramHeapHandle0,
                        std::string(label) + ": DeviceLocal heap handles changed during 1000-frame soak");

            const auto finalDiag = bindless.GetDiagnostics();
            ok &= Check(finalDiag.StaleHandleLookups == 0u && finalDiag.MissingHandleLookups == 0u,
                        std::string(label) + ": stale or missing handle lookups detected");
            ok &= Check(RHI::GetRHIValidationErrorCount() == errBefore,
                        std::string(label) + ": NRI validation errors observed");

            ok &= Check(ReadbackRGBA8(device, colorTex, RHI::RHIResourceLayout::ShaderResource, kW, kH, outRenderedPixels),
                        std::string(label) + ": readback failed");

            std::cout << "[INFO] " << label << " S03B soak: batches=" << finalDiag.DirtyCopyBatches
                      << " matBytes=" << finalDiag.TotalMaterialUploadBytes
                      << " paramBytes=" << finalDiag.TotalParamUploadBytes
                      << " pendingRetire=" << finalDiag.DeferredPendingRetirements
                      << " stale=" << finalDiag.StaleHandleLookups << "\n";
        }
        svc.Shutdown();
        CleanupSubsystems();
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    bool gpu = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--gpu") gpu = true;
    }
    if (!TestCpuBindlessHeapContracts()) {
        return 1;
    }
    if (!gpu) {
        std::cout << "[PASS] KiteM53BindlessHeapTests (CPU)\n";
        return 0;
    }

    std::vector<uint8_t> dx12Px, vkPx;
    bool ok = true;
    ok &= TestGpuBackendBindlessHeap(RHI::RHIType::Direct3D12, "d3d12", dx12Px);
    ok &= TestGpuBackendBindlessHeap(RHI::RHIType::Vulkan, "vulkan", vkPx);
    if (ok && !dx12Px.empty() && !vkPx.empty()) {
        const double psnr = ComputePSNRRGBA8(dx12Px, vkPx);
        std::cout << "[INFO] S03B D3D12 vs Vulkan PSNR=" << psnr << " dB\n";
        ok &= Check(psnr >= 60.0, "Expected D3D12/Vulkan parity >= 60 dB");
    }
    if (!ok) {
        return 1;
    }
    std::cout << "[PASS] KiteM53BindlessHeapTests_GPU\n";
    return 0;
}
