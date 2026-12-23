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

#pragma once
// Checked native operations for the ImGui renderer bridge. Window presentation
// belongs to RHIPresentationContext and the pinned NRI swapchain.
#if defined(KITE_HAS_VULKAN)
#include <Kite/RHI/RHIFaultInjection.hpp>
#include <algorithm>
#include <limits>
#include <vector>

namespace Kite {
    template<class T> static T WindowVKProc(const char* name) {
        auto& rhi = RHI::RHIDevice::Get();
        const auto& vk = rhi.GetNRIWrapperVK();
        auto loader = reinterpret_cast<PFN_vkGetInstanceProcAddr>(vk.GetInstanceProcAddrVK(*rhi.GetNRIDevice()));
        auto function = reinterpret_cast<T>(loader(static_cast<VkInstance>(vk.GetInstanceVK(*rhi.GetNRIDevice())), name));
        if (!function) throw std::runtime_error(std::string("Missing Vulkan window operation: ") + name);
        return function;
    }
    template<class F> static void CheckedWindowVK(const char* name, F&& call) {
        VkResult native = VK_SUCCESS;
        auto result = RHI::ScopedRHIFault::Invoke(name, [&] {
            native = call();
            if (native == VK_ERROR_DEVICE_LOST) return nri::Result::DEVICE_LOST;
            return native == VK_SUCCESS ? nri::Result::SUCCESS : nri::Result::FAILURE;
        });
        if (result != nri::Result::SUCCESS)
            throw std::runtime_error(std::string(name) + " failed: " + std::to_string(native));
    }

}
#endif
