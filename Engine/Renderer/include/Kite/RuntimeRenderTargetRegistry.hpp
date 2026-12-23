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

#include <Kite/RHI/RHITexture.hpp>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace Kite {

    /**
     * Central registry of offscreen render targets addressed by symbolic ID
     * ("SecurityCam") or URI ("rt://SecurityCam").
     *
     * Targets are allocated lazily and automatically reclaimed across RHI
     * DeviceEpoch resets, BeforeDeviceClose callbacks, GL context changes,
     * and explicit Release/PruneUnused calls.
     */
    class RuntimeRenderTargetRegistry {
    public:
        struct NativeTargetPair {
            std::shared_ptr<RHI::RHITexture> Color;
            std::shared_ptr<RHI::RHITexture> Depth;
            uint64_t DeviceEpoch = 0;
            uint32_t Width = 0;
            uint32_t Height = 0;
            RHI::RHITextureFormat ColorFormat = RHI::RHITextureFormat::RGBA8_UNORM;
            RHI::RHITextureFormat DepthFormat = RHI::RHITextureFormat::D32_FLOAT;
        };

        static RuntimeRenderTargetRegistry& Get();

        static bool IsRuntimeTargetPath(std::string_view path);
        static std::string NormalizeTargetId(std::string_view raw);
        static std::string MakeTargetPath(std::string_view id);

        NativeTargetPair AcquireNative(
            std::string_view rawId,
            uint32_t width,
            uint32_t height,
            RHI::RHITextureFormat colorFormat = RHI::RHITextureFormat::RGBA8_UNORM,
            bool enableDepth = true,
            RHI::RHITextureFormat depthFormat = RHI::RHITextureFormat::D32_FLOAT);

        std::shared_ptr<RHI::RHITexture> FindNativeColor(std::string_view rawId) const;

        void Release(std::string_view rawId);
        void ReleaseAllNative();
        void ReleaseAll();
        void PruneUnused(const std::unordered_set<std::string>& activeNormalizedIds);

        size_t GetNativeTargetCount() const;

    private:
        RuntimeRenderTargetRegistry() = default;
        ~RuntimeRenderTargetRegistry();

        RuntimeRenderTargetRegistry(const RuntimeRenderTargetRegistry&) = delete;
        RuntimeRenderTargetRegistry& operator=(const RuntimeRenderTargetRegistry&) = delete;

        struct NativeEntry {
            NativeTargetPair Targets;
            bool EnableDepth = true;
        };

        mutable std::mutex m_Mutex;
        uint64_t m_NativeDeviceEpoch = 0;
        uint64_t m_RegisteredCloseEpoch = 0;
        std::shared_ptr<int> m_Lifetime = std::make_shared<int>(0);
        std::unordered_map<std::string, NativeEntry> m_NativeTargets;
    };

}
