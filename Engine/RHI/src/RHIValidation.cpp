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

#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIQueueTiming.hpp>
#include <Kite/Log.hpp>
#include <vector>
#include <cstring>
#include <sstream>
#include <iomanip>
#include <algorithm>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#undef ERROR
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_3.h>
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#endif

namespace Kite::RHI {
    bool SupportsComputePassTimestamps(const RHIDevice& device) {
        if (!device.IsNativeReady() || !device.HasHardwareComputeQueue() ||
            !device.GetCapabilities().SupportsTimestampQueries) return false;
#if defined(_WIN32)
        const auto query = [&]() {
            auto* queue = device.GetComputeQueue();
            if (device.GetBackend() == RHIType::Direct3D12) {
                auto* native = static_cast<ID3D12CommandQueue*>(device.GetNRICore().GetQueueNativeObject(queue));
                UINT64 hz = 0;
                return native && SUCCEEDED(native->GetTimestampFrequency(&hz)) && hz != 0 &&
                       hz == device.GetCapabilities().TimestampFrequencyHz;
            }
            if (device.GetBackend() != RHIType::Vulkan) return false;
            const auto& vk = device.GetNRIWrapperVK();
            if (!vk.GetInstanceProcAddrVK || !vk.GetInstanceVK || !vk.GetPhysicalDeviceVK ||
                !vk.GetQueueFamilyIndexVK) return false;
            auto& dev = *device.GetNRIDevice();
            auto loader = reinterpret_cast<PFN_vkGetInstanceProcAddr>(vk.GetInstanceProcAddrVK(dev));
            if (!loader) return false;
            auto props = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(
                loader(static_cast<VkInstance>(vk.GetInstanceVK(dev)), "vkGetPhysicalDeviceQueueFamilyProperties"));
            if (!props) return false;
            auto physical = static_cast<VkPhysicalDevice>(vk.GetPhysicalDeviceVK(dev));
            uint32_t count = 0;
            props(physical, &count, nullptr);
            std::vector<VkQueueFamilyProperties> families(count);
            props(physical, &count, families.data());
            const auto index = vk.GetQueueFamilyIndexVK(*queue);
            // Narrow counters can wrap during a frame. Do not report them as 64-bit timings.
            return index < count && families[index].timestampValidBits == 64;
        };
        thread_local uint64_t cachedEpoch = 0;
        thread_local bool supported = false;
        if (cachedEpoch != device.GetEpoch()) {
            supported = query();
            cachedEpoch = device.GetEpoch();
        }
        return supported;
#else
        return false;
#endif
    }

    nri::FormatSupportBits RHIDevice::GetTextureFormatSupport(nri::Format format) const {
        if (!IsNativeReady()) return nri::FormatSupportBits::UNSUPPORTED;
        auto support = m_NRI.Core.GetFormatSupport(*m_Device, format);
#if defined(_WIN32)
        // Pinned NRI queries the typed DSV format, while DescriptorD3D12 patches
        // depth SRVs to the corresponding sampled format. Query that view too.
        if (GetBackend() == RHIType::Direct3D12 &&
            (format == nri::Format::D32_SFLOAT || format == nri::Format::D24_UNORM_S8_UINT)) {
            auto* native = static_cast<ID3D12Device*>(m_NRI.Core.GetDeviceNativeObject(m_Device));
            D3D12_FEATURE_DATA_FORMAT_SUPPORT sampled{};
            sampled.Format = format == nri::Format::D32_SFLOAT ? DXGI_FORMAT_R32_FLOAT : DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
            if (native && SUCCEEDED(native->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &sampled, sizeof(sampled))) &&
                (sampled.Support1 & (D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE | D3D12_FORMAT_SUPPORT1_SHADER_LOAD)))
                support |= nri::FormatSupportBits::TEXTURE;
        }
#endif
        return support;
    }

    bool RHIDevice::IsGraphicsAPIValidationAvailable(RHIType backend) {
#if defined(_WIN32)
        if (backend == RHIType::Vulkan) {
            const auto library = LoadLibraryW(L"vulkan-1.dll");
            if (!library) return false;
            const auto enumerate = reinterpret_cast<PFN_vkEnumerateInstanceLayerProperties>(GetProcAddress(library, "vkEnumerateInstanceLayerProperties"));
            uint32_t count = 0;
            bool found = false;
            if (enumerate && enumerate(&count, nullptr) == VK_SUCCESS) {
                std::vector<VkLayerProperties> layers(count);
                if (enumerate(&count, layers.data()) == VK_SUCCESS)
                    for (const auto& layer : layers)
                        if (std::strcmp(layer.layerName, "VK_LAYER_KHRONOS_validation") == 0) found = true;
            }
            FreeLibrary(library);
            return found;
        }
        if (backend == RHIType::Direct3D12) {
            const auto d3d = LoadLibraryW(L"d3d12.dll");
            const auto dxgi = LoadLibraryW(L"dxgi.dll");
            auto debugInterface = d3d ? reinterpret_cast<decltype(&D3D12GetDebugInterface)>(GetProcAddress(d3d, "D3D12GetDebugInterface")) : nullptr;
            auto createFactory = dxgi ? reinterpret_cast<decltype(&CreateDXGIFactory2)>(GetProcAddress(dxgi, "CreateDXGIFactory2")) : nullptr;
            ID3D12Debug* debug = nullptr;
            IDXGIFactory2* factory = nullptr;
            const bool available = debugInterface && createFactory &&
                SUCCEEDED(debugInterface(IID_PPV_ARGS(&debug))) &&
                SUCCEEDED(createFactory(DXGI_CREATE_FACTORY_DEBUG, IID_PPV_ARGS(&factory)));
            if (factory) factory->Release();
            if (debug) debug->Release();
            if (dxgi) FreeLibrary(dxgi);
            if (d3d) FreeLibrary(d3d);
            return available;
        }
#endif
        return false;
    }

    void EnableD3D12DREDIfRequested() {
#if defined(_WIN32)
        char envBuf[16]{};
        const DWORD dredLen = GetEnvironmentVariableA("KITE_D3D12_DRED", envBuf, static_cast<DWORD>(sizeof(envBuf)));
        const bool enableDred = (dredLen > 0 && std::strcmp(envBuf, "1") == 0);

        char gbvBuf[16]{};
        const DWORD gbvLen = GetEnvironmentVariableA("KITE_D3D12_GBV", gbvBuf, static_cast<DWORD>(sizeof(gbvBuf)));
        const bool enableGbv = (gbvLen > 0 && std::strcmp(gbvBuf, "1") == 0);

        if (!enableDred && !enableGbv) return;

        HMODULE d3d = GetModuleHandleW(L"d3d12.dll");
        if (!d3d) d3d = LoadLibraryW(L"d3d12.dll"); // Keep loaded so D3D12 process settings persist into nriCreateDevice.
        if (!d3d) return;
        auto debugInterface = reinterpret_cast<decltype(&D3D12GetDebugInterface)>(
            GetProcAddress(d3d, "D3D12GetDebugInterface"));
        if (!debugInterface) return;

        if (enableGbv) {
            ID3D12Debug1* debug1 = nullptr;
            if (SUCCEEDED(debugInterface(IID_PPV_ARGS(&debug1))) && debug1) {
                debug1->EnableDebugLayer();
                debug1->SetEnableGPUBasedValidation(TRUE);
                debug1->Release();
                KITE_CORE_INFO("RHIDevice: Enabled D3D12 GPU-Based Validation (KITE_D3D12_GBV=1)");
            } else {
                KITE_CORE_WARN("RHIDevice: D3D12 ID3D12Debug1 interface unavailable for KITE_D3D12_GBV=1");
            }
        }

        if (enableDred) {
            ID3D12DeviceRemovedExtendedDataSettings* dredSettings = nullptr;
            if (SUCCEEDED(debugInterface(IID_PPV_ARGS(&dredSettings))) && dredSettings) {
                dredSettings->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
                dredSettings->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
                dredSettings->Release();
                KITE_CORE_INFO("RHIDevice: Enabled D3D12 DRED (AutoBreadcrumbs + PageFault)");
            } else {
                KITE_CORE_WARN("RHIDevice: D3D12 DRED settings interface unavailable");
            }
        }
#endif
    }

    void LogD3D12DeviceRemovedDiagnostics(const nri::CoreInterface& core, nri::Device* device) {
#if defined(_WIN32)
        if (!device || !core.GetDeviceNativeObject) return;
        auto* native = static_cast<ID3D12Device*>(core.GetDeviceNativeObject(device));
        if (!native) return;

        const HRESULT reason = native->GetDeviceRemovedReason();
        auto reasonName = [](HRESULT hr) -> const char* {
            switch (hr) {
                case S_OK: return "S_OK";
                case DXGI_ERROR_DEVICE_HUNG: return "DXGI_ERROR_DEVICE_HUNG";
                case DXGI_ERROR_DEVICE_RESET: return "DXGI_ERROR_DEVICE_RESET";
                case DXGI_ERROR_DEVICE_REMOVED: return "DXGI_ERROR_DEVICE_REMOVED";
                case DXGI_ERROR_DRIVER_INTERNAL_ERROR: return "DXGI_ERROR_DRIVER_INTERNAL_ERROR";
                case DXGI_ERROR_INVALID_CALL: return "DXGI_ERROR_INVALID_CALL";
                case E_OUTOFMEMORY: return "E_OUTOFMEMORY";
                default: return "UNKNOWN";
            }
        };
        KITE_CORE_ERROR("D3D12 GetDeviceRemovedReason: 0x{:08X} ({})",
                        static_cast<uint32_t>(reason), reasonName(reason));

        auto narrowUtf16 = [](const wchar_t* wstr, const char* astr) -> std::string {
            if (wstr && wstr[0] != L'\0') {
                const int bytes = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
                if (bytes > 1) {
                    std::string out(static_cast<size_t>(bytes - 1), '\0');
                    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), bytes, nullptr, nullptr);
                    return out;
                }
            }
            return (astr && astr[0] != '\0') ? std::string(astr) : std::string("<unnamed>");
        };

        auto breadcrumbOpName = [](D3D12_AUTO_BREADCRUMB_OP op) -> const char* {
            switch (static_cast<uint32_t>(op)) {
                case 0: return "SetMarker";
                case 1: return "BeginEvent";
                case 2: return "EndEvent";
                case 3: return "DrawInstanced";
                case 4: return "DrawIndexedInstanced";
                case 5: return "ExecuteIndirect";
                case 6: return "Dispatch";
                case 7: return "CopyBufferRegion";
                case 8: return "CopyTextureRegion";
                case 9: return "CopyResource";
                case 15: return "ClearDepthStencilView";
                case 16: return "ClearRenderTargetView";
                case 17: return "ClearUnorderedAccessViewUint";
                case 18: return "ClearUnorderedAccessViewFloat";
                case 21: return "ResolveSubresource";
                case 23: return "ResourceBarrier";
                case 24: return "ExecuteBundle";
                case 31: return "BeginRenderPass";
                case 32: return "EndRenderPass";
                case 33: return "DispatchRays";
                case 35: return "DispatchMesh";
                default: return nullptr;
            }
        };

        ID3D12DeviceRemovedExtendedData* dred = nullptr;
        if (FAILED(native->QueryInterface(IID_PPV_ARGS(&dred))) || !dred) {
            return;
        }

        D3D12_DRED_PAGE_FAULT_OUTPUT pf{};
        const HRESULT pfHr = dred->GetPageFaultAllocationOutput(&pf);
        if (SUCCEEDED(pfHr)) {
            KITE_CORE_ERROR("D3D12 DRED PageFault VA=0x{:016X}", static_cast<uint64_t>(pf.PageFaultVA));
            auto logAllocList = [&](const char* label, const D3D12_DRED_ALLOCATION_NODE* head) {
                uint32_t idx = 0;
                for (const auto* node = head; node && idx < 16u; node = node->pNext, ++idx) {
                    const std::string name = narrowUtf16(node->ObjectNameW, node->ObjectNameA);
                    KITE_CORE_ERROR("D3D12 DRED PageFault {}[{}]: type={}, name='{}'",
                                    label, idx, static_cast<int>(node->AllocationType), name);
                }
            };
            logAllocList("Existing", pf.pHeadExistingAllocationNode);
            logAllocList("RecentFreed", pf.pHeadRecentFreedAllocationNode);
        } else {
            KITE_CORE_ERROR("D3D12 DRED GetPageFaultAllocationOutput failed: 0x{:08X}",
                            static_cast<uint32_t>(pfHr));
        }

        auto logOpsWindow = [&](std::ostringstream& ops, const D3D12_AUTO_BREADCRUMB_OP* history,
                                UINT32 completed, UINT32 total) {
            if (!history || total == 0u) return;
            const UINT32 clampedCompleted = (std::min)(completed, total);
            const UINT32 lo = clampedCompleted > 4u ? (clampedCompleted - 4u) : 0u;
            const UINT32 hi = (std::min)(total, clampedCompleted + 5u);
            for (UINT32 i = lo; i < hi; ++i) {
                if (i > lo) ops << ' ';
                if (i == completed) ops << '>';
                ops << i << ':';
                if (const char* name = breadcrumbOpName(history[i])) {
                    ops << name;
                } else {
                    ops << static_cast<uint32_t>(history[i]);
                }
            }
        };

        uint32_t totalNodes = 0u;
        uint32_t completedNodes = 0u;
        uint32_t incompleteNodes = 0u;
        uint32_t loggedIncomplete = 0u;

        ID3D12DeviceRemovedExtendedData1* dred1 = nullptr;
        if (SUCCEEDED(native->QueryInterface(IID_PPV_ARGS(&dred1))) && dred1) {
            D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT1 ab1{};
            const HRESULT ab1Hr = dred1->GetAutoBreadcrumbsOutput1(&ab1);
            if (SUCCEEDED(ab1Hr)) {
                for (const auto* node = ab1.pHeadAutoBreadcrumbNode;
                     node && totalNodes < 4096u;
                     node = node->pNext, ++totalNodes) {
                    const UINT32 total = node->BreadcrumbCount;
                    const UINT32 completed = node->pLastBreadcrumbValue ? *node->pLastBreadcrumbValue : 0u;
                    if (total == 0u || (completed == total && node->pLastBreadcrumbValue != nullptr)) {
                        ++completedNodes;
                        continue;
                    }
                    ++incompleteNodes;
                    if (loggedIncomplete < 32u) {
                        const std::string cmdName = narrowUtf16(node->pCommandListDebugNameW, node->pCommandListDebugNameA);
                        const std::string qName = narrowUtf16(node->pCommandQueueDebugNameW, node->pCommandQueueDebugNameA);
                        std::ostringstream ops;
                        logOpsWindow(ops, node->pCommandHistory, completed, total);
                        std::ostringstream ctxStr;
                        if (node->pBreadcrumbContexts && node->BreadcrumbContextsCount > 0u) {
                            const UINT32 lo = completed > 4u ? (completed - 4u) : 0u;
                            const UINT32 hi = (std::min)(total, completed + 5u);
                            bool firstCtx = true;
                            for (UINT32 c = 0; c < node->BreadcrumbContextsCount; ++c) {
                                const auto& bc = node->pBreadcrumbContexts[c];
                                if (bc.BreadcrumbIndex >= lo && bc.BreadcrumbIndex < hi && bc.pContextString) {
                                    if (!firstCtx) ctxStr << ", ";
                                    firstCtx = false;
                                    ctxStr << bc.BreadcrumbIndex << "='" << narrowUtf16(bc.pContextString, nullptr) << "'";
                                }
                            }
                        }
                        KITE_CORE_ERROR(
                            "D3D12 DRED AutoBreadcrumb[node={}]: queue='{}', cmd='{}', completed={}/{}, ops=[{}], contexts=[{}]",
                            totalNodes, qName, cmdName, completed, total, ops.str(), ctxStr.str());
                        ++loggedIncomplete;
                    }
                }
                KITE_CORE_ERROR("D3D12 DRED AutoBreadcrumbs summary: totalNodes={}, completedNodes={}, incompleteNodes={}",
                                totalNodes, completedNodes, incompleteNodes);
            } else {
                KITE_CORE_ERROR("D3D12 DRED GetAutoBreadcrumbsOutput1 failed: 0x{:08X}",
                                static_cast<uint32_t>(ab1Hr));
            }
            dred1->Release();
        } else {
            D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT ab{};
            const HRESULT abHr = dred->GetAutoBreadcrumbsOutput(&ab);
            if (SUCCEEDED(abHr)) {
                for (const auto* node = ab.pHeadAutoBreadcrumbNode;
                     node && totalNodes < 4096u;
                     node = node->pNext, ++totalNodes) {
                    const UINT32 total = node->BreadcrumbCount;
                    const UINT32 completed = node->pLastBreadcrumbValue ? *node->pLastBreadcrumbValue : 0u;
                    if (total == 0u || (completed == total && node->pLastBreadcrumbValue != nullptr)) {
                        ++completedNodes;
                        continue;
                    }
                    ++incompleteNodes;
                    if (loggedIncomplete < 32u) {
                        const std::string cmdName = narrowUtf16(node->pCommandListDebugNameW, node->pCommandListDebugNameA);
                        const std::string qName = narrowUtf16(node->pCommandQueueDebugNameW, node->pCommandQueueDebugNameA);
                        std::ostringstream ops;
                        logOpsWindow(ops, node->pCommandHistory, completed, total);
                        KITE_CORE_ERROR("D3D12 DRED AutoBreadcrumb[node={}]: queue='{}', cmd='{}', completed={}/{}, ops=[{}]",
                                        totalNodes, qName, cmdName, completed, total, ops.str());
                        ++loggedIncomplete;
                    }
                }
                KITE_CORE_ERROR("D3D12 DRED AutoBreadcrumbs summary: totalNodes={}, completedNodes={}, incompleteNodes={}",
                                totalNodes, completedNodes, incompleteNodes);
            } else {
                KITE_CORE_ERROR("D3D12 DRED GetAutoBreadcrumbsOutput failed: 0x{:08X}",
                                static_cast<uint32_t>(abHr));
            }
        }

        dred->Release();
#else
        (void)core;
        (void)device;
#endif
    }
}
