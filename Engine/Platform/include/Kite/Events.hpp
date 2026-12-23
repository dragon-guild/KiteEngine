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
#include <Kite/Types.hpp>
#include <Kite/KeyCodes.hpp>

namespace Kite {

    // Window events
    struct WindowResizeEvent {
        u32 Width;
        u32 Height;
    };

    struct WindowCloseEvent {};

    // Keyboard events
    struct KeyPressedEvent {
        KeyCode Key;
        bool IsRepeat;
    };

    struct KeyReleasedEvent {
        KeyCode Key;
    };

    // Mouse events
    struct MouseMovedEvent {
        f32 X;
        f32 Y;
    };

    struct MouseScrolledEvent {
        f32 XOffset;
        f32 YOffset;
    };

    struct MouseButtonPressedEvent {
        MouseCode Button;
    };

    struct MouseButtonReleasedEvent {
        MouseCode Button;
    };

}