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
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>
namespace Kite {
// Parent owns the candidate process until a healthy child acknowledges startup.
// A failed, timed out or cancelled candidate never closes the current Editor.
class PluginRestart final {
public:
    enum class Result { Idle, Waiting, Committed, Failed };
    PluginRestart();
    ~PluginRestart();
    bool Launch(const std::filesystem::path& executable, std::vector<std::wstring> arguments,
        std::string& error, std::chrono::milliseconds timeout = std::chrono::seconds(90));
    Result Poll(std::string& error, std::function<bool(std::string&)> beforeCommit = {});
    void Cancel();
    bool IsWaiting() const;
    bool CandidateExited(unsigned long& exitCode) const;
private:
    struct State;
    std::unique_ptr<State> m_State;
};
class PluginRestartChild final {
public:
    PluginRestartChild();
    ~PluginRestartChild();
    bool Connect(const std::string& channel, unsigned long parent, std::string& error,
        std::chrono::milliseconds timeout = std::chrono::seconds(120));
    // Called only after complete product startup and healthy submitted UI frames.
    bool Ready(std::string& error);
    enum class Result { Waiting, Committed, Failed };
    Result Poll(std::string& error);
private:
    struct State;
    std::unique_ptr<State> m_State;
};
}
