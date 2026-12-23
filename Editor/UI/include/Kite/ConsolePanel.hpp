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
#include <Kite/Log.hpp>
#include <Kite/Types.hpp>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    struct ConsoleMessage {
        std::string Timestamp;
        std::string LoggerName;
        std::string Message;
        LogLevel Level = LogLevel::Info;
    };

    class ConsolePanel {
    public:
        ConsolePanel();
        ~ConsolePanel();

        void OnImGuiRender(bool* p_open = nullptr);
        void Clear();
        bool GetClearOnPlay() const { return m_ClearOnPlay; }
        void GetMessageCounts(size_t& outInfos, size_t& outWarnings, size_t& outErrors) const;

    private:
        void AppendMessage(LogLevel level, std::string_view loggerName, std::string_view message);
        std::vector<ConsoleMessage> SnapshotMessages() const;

        mutable std::mutex m_Mutex;
        std::vector<ConsoleMessage> m_Messages;
        size_t m_MaxMessages = 1000;
        uint64_t m_SinkHandle = 0;
        bool m_AutoScroll = true;
        bool m_ShowTrace = true;
        bool m_ShowInfo = true;
        bool m_ShowWarn = true;
        bool m_ShowError = true;
        bool m_Collapse = false;
        bool m_ClearOnPlay = false;
        int m_SelectedMessageIndex = -1;
        char m_SearchFilter[128] = "";
    };

}
