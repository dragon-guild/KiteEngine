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
#include <memory>
#include <functional>

namespace Kite {
    namespace RHI { class RHITexture; }
    struct GuiTextureRegistration;
    // GetID acquires the current draw-list pin before publishing the image ID.
    // Registration cleanup owns its arena and never calls a panel or UI layer.
    class GuiTextureLease {
    public:
        GuiTextureLease() = default;
        uint64_t GetID() const;
        bool IsValid() const;
        void Reset() { m_Registration.reset(); }
    private:
        friend class ImGuiLayer;
        std::shared_ptr<GuiTextureRegistration> m_Registration;
    };
    using GuiTextureRegistrar = std::function<GuiTextureLease(const RHI::RHITexture&)>;
    using GuiDeferredReleaser = std::function<void(std::function<void()>)>;
}
