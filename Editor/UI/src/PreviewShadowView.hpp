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

#include <Kite/ImGuiLayer.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/ViewRequest.hpp>

namespace Kite {
    // Reserve a separate view key for each live panel. Key zero belongs to the main scene.
    inline uint64_t PreviewShadowKey(const void* panel) {
        return uint64_t(reinterpret_cast<uintptr_t>(panel)) | (1ull << 63);
    }

    inline void ConfigurePreviewShadows(ViewRequest& request, const void* panel, bool physical) {
        if (physical && request.Settings.EnableShadows && request.Settings.EnableVirtualShadowMaps) {
            request.ViewInstanceKey = PreviewShadowKey(panel);
            request.Settings.VSMPhysicalPoolBudgetMB = 16;
        }
    }

    inline void RetirePreviewShadows(const void* panel) {
        if (!RenderService::Get().IsInitialized()) return;
        auto release = [key = PreviewShadowKey(panel)] {
            auto& service = RenderService::Get();
            service.RetireView(key);
            service.RetireView(key ^ (uint64_t(RenderViewKind::AssetPreview) << 56));
        };
        if (!ImGuiLayer::ExecuteOnActiveOwnerThread(release)) release();
    }
}
