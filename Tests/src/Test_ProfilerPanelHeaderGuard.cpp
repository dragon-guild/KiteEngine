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

#include <Kite/ProfilerPanel.hpp>

#if defined(JPH_NAMESPACE_BEGIN)
#error "M24-E2.1 violation: ProfilerPanel.hpp must not transitively include Jolt headers"
#endif

#if defined(IMGUI_VERSION)
#error "M24-E2.1 violation: ProfilerPanel.hpp must not transitively include ImGui headers"
#endif

bool VerifyProfilerPanelHeaderIsJoltFree() {
    Kite::ProfilerTelemetryData data{};
    return !data.HasPhysics &&
           data.TotalBodies == 0 &&
           data.PhysicsActiveBroadPhaseQueries == 0 &&
           data.PhysicsTempAllocatorMallocFallbackCount == 0;
}
