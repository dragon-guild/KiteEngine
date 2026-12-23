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
#include <Kite/Export.hpp>
#include <Kite/RHI/RHISwapChain.hpp>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace Kite::RHI {
    class RHICommandBuffer;
    enum class RHIPresentOutcome { Presented, Skipped, RebuildRequired, Failed };
    // Application composition owns this object. UI and views only record through
    // callbacks; they never acquire, submit, or present the window themselves.
    class RHIPresentationContext {
    public:
        using Recorder = std::function<bool(RHICommandBuffer&, nri::Format)>;
        using FrameCaptureCallback = std::function<void(uint32_t width, uint32_t height, const std::vector<uint8_t>& rgba8)>;
        KITE_API RHIPresentationContext();
        KITE_API ~RHIPresentationContext();
        KITE_API bool Init(GLFWwindow* window, const RHISwapChainDesc& desc = {});
        KITE_API bool Shutdown();
        KITE_API void RequestNextFrameCapture(FrameCaptureCallback callback);
        KITE_API RHIPresentOutcome RenderFrame(uint32_t width, uint32_t height, bool vsync,
            const Recorder& prepare = {}, const Recorder& draw = {}, nri::Texture* blitSource = nullptr);
        KITE_API uint64_t GetPresentCount() const;
        KITE_API bool IsVSync() const;
        KITE_API static const char* GetBlitShaderSource();
    private:
        struct Storage;
        std::unique_ptr<Storage> m_Storage;
    };
}
