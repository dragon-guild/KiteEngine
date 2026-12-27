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

#include <Kite/Input.hpp>
#include <Kite/KeyCodes.hpp>
#include <Kite/Log.hpp>

#include <cstdint>

enum class ActiveVehicleRole : uint8_t {
    Abrams = 0,
    Mech = 1
};

namespace VehicleControlHub {

    inline ActiveVehicleRole g_ActiveRole = ActiveVehicleRole::Abrams;
    inline bool g_PrevTab = false;
    inline uint64_t g_LastPollTick = 0ull;
    inline bool g_SessionInitialized = false;

    inline void ResetToDefault() {
        g_ActiveRole = ActiveVehicleRole::Abrams;
        g_PrevTab = false;
        g_LastPollTick = 0ull;
        g_SessionInitialized = true;
    }

    inline ActiveVehicleRole GetActiveRole() {
        return g_ActiveRole;
    }

    inline bool IsActive(ActiveVehicleRole role) {
        return g_ActiveRole == role;
    }

    inline void TickSwitchOnce(uint64_t tickId) {
        if (!g_SessionInitialized) {
            ResetToDefault();
        }
        if (tickId == g_LastPollTick) {
            return;
        }
        g_LastPollTick = tickId;

        const bool blocked = Kite::Input::IsGameplayInputBlocked();
        const bool tabDown = !blocked && Kite::Input::IsKeyPressed(Kite::KeyCode::Tab);
        if (tabDown && !g_PrevTab) {
            g_ActiveRole = (g_ActiveRole == ActiveVehicleRole::Abrams)
                ? ActiveVehicleRole::Mech
                : ActiveVehicleRole::Abrams;
            KITE_INFO("VehicleControlHub: Switched active vehicle to {0} (press TAB to toggle).",
                      g_ActiveRole == ActiveVehicleRole::Abrams ? "M1A1 Abrams" : "Mech");
        }
        g_PrevTab = tabDown;
    }

} // namespace VehicleControlHub
