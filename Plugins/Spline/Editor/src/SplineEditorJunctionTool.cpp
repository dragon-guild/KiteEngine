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

#include "SplineEditorInternal.hpp"

namespace KiteSpline::Editor {

bool IsJunctionToolActive(std::uint64_t sceneId, std::uint64_t selectedEntityUUID) {
    return FindSelectedJunctionComponent(sceneId, selectedEntityUUID) != nullptr;
}

bool JunctionToolWantsCapture(std::uint64_t, const Kite::SDK::ViewportMouseStatePOD*) {
    return false;
}

bool JunctionToolOnViewportEvent(std::uint64_t,
                                 std::uint64_t,
                                 const Kite::SDK::ViewportMouseStatePOD*) {
    return false;
}

void JunctionToolOnDrawOverlay(std::uint64_t,
                               std::uint64_t,
                               const Kite::SDK::ViewportMouseStatePOD*) {
    // Full Junction radius/arm/fillet viewport handles are implemented in M60-A1.1.
}

void JunctionToolOnDeactivated(const Kite::SDK::EditorPanelContextPOD*) {
}

} // namespace KiteSpline::Editor
