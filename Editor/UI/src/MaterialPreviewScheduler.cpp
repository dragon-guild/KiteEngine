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

#include <Kite/MaterialPreviewScheduler.hpp>

namespace Kite {

    bool MaterialPreviewScheduler::ShouldRender(const MaterialPreviewScheduleInput& input) {
        // Always allow initial render or explicit resize/device recreation when main viewport is idle.
        const bool mustRender = !input.HasValidFrame || input.SizeChanged || input.DeviceChanged;
        if (input.MainViewportInteracting && !mustRender) {
            ++m_DeferredByMainViewportCount;
            return false;
        }
        if (mustRender || input.Dirty) {
            return true;
        }
        if (input.OrbitingOrTurntable || input.MatchSceneActive) {
            return (input.NowSeconds - m_LastRenderSeconds) >= input.OrbitMinIntervalSeconds;
        }
        return false;
    }

} // namespace Kite
