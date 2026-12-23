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

#include <Kite/RHI/RHIResource.hpp>
#include <imgui.h>
#include <functional>
#include <memory>
#include <vector>

namespace Kite {

    // Thread-safe deep copy of Dear ImGui draw data recorded on the Main Thread
    // and executed on the dedicated RenderWorker thread without touching live
    // ImGui context or ImGuiPlatformIO::Textures storage.
    struct ImGuiDrawDataSnapshot {
        ImDrawData DrawData{};
        std::vector<ImDrawList*> ClonedLists;
        std::vector<RHI::RHIResourceLease> PendingPins;
        RHI::RHIRecordingLease PinnedUses;
        std::vector<std::function<void()>> DeferredReleases;

        ImGuiDrawDataSnapshot() = default;
        ~ImGuiDrawDataSnapshot();

        ImGuiDrawDataSnapshot(const ImGuiDrawDataSnapshot&) = delete;
        ImGuiDrawDataSnapshot& operator=(const ImGuiDrawDataSnapshot&) = delete;

        ImGuiDrawDataSnapshot(ImGuiDrawDataSnapshot&& other) noexcept;
        ImGuiDrawDataSnapshot& operator=(ImGuiDrawDataSnapshot&& other) noexcept;

        void Capture(const ImDrawData& source,
                     std::vector<RHI::RHIResourceLease> pendingPins = {},
                     RHI::RHIRecordingLease pinnedUses = {},
                     std::vector<std::function<void()>> deferredReleases = {});
        void Clear() noexcept;

        bool IsValid() const noexcept { return DrawData.Valid; }
        const ImDrawData* GetDrawData() const noexcept { return DrawData.Valid ? &DrawData : nullptr; }
        ImDrawData* GetDrawData() noexcept { return DrawData.Valid ? &DrawData : nullptr; }
    };

} // namespace Kite
