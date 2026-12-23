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
#include <cstdint>
#include <functional>
#include <vector>

struct GLFWwindow;

namespace Kite {
    class Window;
    class ApplicationRenderContext {
    public:
        using FrameCaptureCallback = std::function<void(uint32_t width, uint32_t height, const std::vector<uint8_t>& rgba8)>;
        virtual ~ApplicationRenderContext() = default;
        virtual bool Present(const Window& window) = 0;
        virtual void RequestNextFrameCapture(FrameCaptureCallback) {}
        virtual bool Flush() { return true; }
        virtual void OnWindowResize(uint32_t /*width*/, uint32_t /*height*/) {}
        virtual void Shutdown() = 0;
    };

    class ApplicationUIContext {
    public:
        virtual ~ApplicationUIContext() = default;
        virtual void Init(GLFWwindow* window) = 0;
        virtual void Shutdown() = 0;
        virtual void Begin() = 0;
        virtual void End() = 0;
        virtual bool IsOperational() const { return true; }
    };

}
