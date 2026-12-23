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

namespace Kite {

    struct MaterialPreviewScheduleInput {
        bool Dirty = false;
        bool HasValidFrame = false;
        bool SizeChanged = false;
        bool DeviceChanged = false;
        bool OrbitingOrTurntable = false;
        bool MatchSceneActive = false;
        bool MainViewportInteracting = false;
        bool HasDisplacementOutput = false;
        double NowSeconds = 0.0;
        double OrbitMinIntervalSeconds = 0.05; // 20 Hz max while orbiting / MatchScene
    };

    class MaterialPreviewScheduler {
    public:
        bool ShouldRender(const MaterialPreviewScheduleInput& input);
        bool ShouldEnableTessellation(bool userRequested, bool hasDisplacementOutput) const noexcept {
            return userRequested && hasDisplacementOutput;
        }
        void MarkRendered(double nowSeconds) noexcept { m_LastRenderSeconds = nowSeconds; }
        void Reset() noexcept { m_LastRenderSeconds = -1e9; m_DeferredByMainViewportCount = 0; }
        uint64_t DeferredByMainViewportCount() const noexcept { return m_DeferredByMainViewportCount; }
        double LastRenderSeconds() const noexcept { return m_LastRenderSeconds; }

    private:
        double m_LastRenderSeconds = -1e9;
        uint64_t m_DeferredByMainViewportCount = 0;
    };

} // namespace Kite
