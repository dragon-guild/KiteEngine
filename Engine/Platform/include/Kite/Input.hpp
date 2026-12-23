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
#include <Kite/Export.hpp>
#include <Kite/KeyCodes.hpp>
#include <Kite/InputActionMap.hpp>
#include <string_view>
#include <utility>

struct GLFWwindow;

namespace Kite {

    struct InputContext {
        GLFWwindow* Window = nullptr;
        bool (*IsKeyPressedFn)(KeyCode key) = nullptr;
        bool (*IsMouseButtonPressedFn)(MouseCode button) = nullptr;
        std::pair<f32, f32> (*GetMousePositionFn)() = nullptr;
        f32 (*GetMouseScrollYFn)() = nullptr;
        void (*SetCursorModeFn)(CursorMode mode) = nullptr;
        CursorMode (*GetCursorModeFn)() = nullptr;
        void (*SetCursorPositionFn)(f32 x, f32 y) = nullptr;
        bool (*IsViewportHoveredFn)() = nullptr;
        void (*SetViewportHoveredFn)(bool) = nullptr;
        bool (*IsKeyJustPressedFn)(KeyCode key) = nullptr;
        bool (*IsKeyJustReleasedFn)(KeyCode key) = nullptr;
        bool (*IsMouseButtonJustPressedFn)(MouseCode button) = nullptr;
        bool (*IsMouseButtonJustReleasedFn)(MouseCode button) = nullptr;
        std::pair<f32, f32> (*GetMouseDeltaFn)() = nullptr;
        bool (*IsActionPressedFn)(const char* actionName, u8 playerIndex) = nullptr;
        bool (*IsActionJustPressedFn)(const char* actionName, u8 playerIndex) = nullptr;
        bool (*IsActionJustReleasedFn)(const char* actionName, u8 playerIndex) = nullptr;
        f32 (*GetAxis1DFn)(const char* axisName, u8 playerIndex) = nullptr;
        std::pair<f32, f32> (*GetAxis2DFn)(const char* axisName, u8 playerIndex) = nullptr;
        bool (*IsGameplayInputBlockedFn)() = nullptr;
        void (*SetGameplayInputBlockedFn)(bool blocked) = nullptr;
    };

    class Input {
    public:
        KITE_API static void SetContext(GLFWwindow* window);
        KITE_API static void SetInputContext(const InputContext* context);
        KITE_API static const InputContext* GetInputContext();
        KITE_API static GLFWwindow* GetContext();

        KITE_API static bool IsKeyPressed(KeyCode key);
        KITE_API static bool IsMouseButtonPressed(MouseCode button);
        KITE_API static bool IsKeyJustPressed(KeyCode key);
        KITE_API static bool IsKeyJustReleased(KeyCode key);
        KITE_API static bool IsMouseButtonJustPressed(MouseCode button);
        KITE_API static bool IsMouseButtonJustReleased(MouseCode button);

        KITE_API static std::pair<f32, f32> GetMousePosition();
        KITE_API static f32 GetMouseX();
        KITE_API static f32 GetMouseY();
        KITE_API static std::pair<f32, f32> GetMouseDelta();
        KITE_API static void SetMouseDelta(f32 dx, f32 dy);
        KITE_API static void UpdateMousePositionForDelta(f32 x, f32 y);
        KITE_API static void ResetMouseDeltaSuppression();

        KITE_API static f32 GetMouseScrollY();
        KITE_API static void SetMouseScrollY(f32 scrollY);

        KITE_API static void SetCursorMode(CursorMode mode);
        KITE_API static CursorMode GetCursorMode();
        KITE_API static void SetCursorPosition(f32 x, f32 y);

        KITE_API static bool IsViewportHovered();
        KITE_API static void SetViewportHovered(bool hovered);

        KITE_API static void SetGameplayInputBlocked(bool blocked);
        KITE_API static bool IsGameplayInputBlocked();
        KITE_API static void SetLocalGameplayInputBlocked(bool blocked);
        KITE_API static bool GetLocalGameplayInputBlocked();

        KITE_API static InputActionMap& GetActionMap();
        KITE_API static bool IsActionPressed(std::string_view actionName, u8 playerIndex = 0);
        KITE_API static bool IsActionJustPressed(std::string_view actionName, u8 playerIndex = 0);
        KITE_API static bool IsActionJustReleased(std::string_view actionName, u8 playerIndex = 0);
        KITE_API static f32 GetAxis1D(std::string_view axisName, u8 playerIndex = 0);
        KITE_API static std::pair<f32, f32> GetAxis2D(std::string_view axisName, u8 playerIndex = 0);

    private:
        static GLFWwindow* s_WindowContext;
        static const InputContext* s_SharedContext;
    };

}
