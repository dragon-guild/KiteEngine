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

#include <functional>
#include <string>

namespace Kite {
    class Window;

    class EditorPreferences {
    public:
        using AsyncRenderChangedCallback = std::function<void(bool)>;

        static bool LoadVSync();
        static bool LoadUseAsyncRenderThread();

        void Open() { m_Open = true; }
        void SetAsyncRenderThread(bool enabled) { m_UseAsyncRenderThread = enabled; }
        bool GetUseAsyncRenderThread() const { return m_UseAsyncRenderThread; }
        void SetAsyncRenderChangedCallback(AsyncRenderChangedCallback cb) { m_OnAsyncRenderChanged = std::move(cb); }
        void Draw(Window& window);
        void Save(const Window& window);

    private:

        bool m_Open = false;
        bool m_UseAsyncRenderThread = true;
        AsyncRenderChangedCallback m_OnAsyncRenderChanged;
        std::string m_SaveError;
    };
}
