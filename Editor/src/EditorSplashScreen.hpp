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

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace Kite {

    // Native borderless startup splash screen running on its own Win32 message thread
    // so progress updates and animation remain smooth even during synchronous init.
    class EditorSplashScreen {
    public:
        EditorSplashScreen() = default;
        ~EditorSplashScreen();

        EditorSplashScreen(const EditorSplashScreen&) = delete;
        EditorSplashScreen& operator=(const EditorSplashScreen&) = delete;

        void Start(std::string_view projectName, std::string_view backendName);
        void SetProgress(float fraction, std::string_view stageText, std::string_view detailText = {});
        void RecordShaderEvent(std::string_view shaderName, std::string_view entryPoint, bool cacheHit);
        void Close();

    private:
        void ThreadMain();

        struct State {
            float TargetFraction = 0.0f;
            float DisplayedFraction = 0.0f;
            std::string ProjectLabel;
            std::string BackendLabel;
            std::string StageText = "Starting Kite Editor...";
            std::string DetailText = "Preparing subsystems...";
            uint64_t CacheHitCount = 0;
            uint64_t CompiledCount = 0;
            bool Closing = false;
        };

        std::mutex m_Mutex;
        std::condition_variable m_ReadyCv;
        State m_State{};
        void* m_Hwnd = nullptr;
        std::thread m_Thread;
        std::atomic<bool> m_Started{false};
        std::atomic<bool> m_ThreadReady{false};
    };

} // namespace Kite
