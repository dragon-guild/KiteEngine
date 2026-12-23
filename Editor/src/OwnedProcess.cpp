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

#include "OwnedProcess.hpp"
#include <Kite/Application.hpp>
#include <Kite/BuildEnvironment.hpp>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
namespace Kite {
#ifdef _WIN32
namespace {
struct Handle {
    HANDLE Value;
    explicit Handle(HANDLE value) : Value(value) {}
    ~Handle() { if (Value && Value != INVALID_HANDLE_VALUE) CloseHandle(Value); }
    Handle(const Handle&) = delete;
};
std::wstring Quote(const std::wstring& value) {
    std::wstring quoted = L"\"";
    std::size_t slashes = 0;
    for (auto c : value) {
        if (c == L'\\') { ++slashes; continue; }
        quoted.append(c == L'"' ? 2 * slashes + 1 : slashes, L'\\');
        quoted += c; slashes = 0;
    }
    quoted.append(2 * slashes, L'\\'); return quoted + L'"';
}
}
#endif
OwnedProcessResult RunOwnedProcess(const std::filesystem::path& executable,
    const std::vector<std::wstring>& arguments, const std::filesystem::path& workingDirectory,
    const std::filesystem::path& log, const std::atomic_bool& cancel,
    bool ensureMSVCEnvironment, const std::filesystem::path& msvcToolchainHint,
    const std::function<void(std::string_view)>& onLine) {
    OwnedProcessResult result;
    if (cancel.load() || Application::IsExternalShutdownRequested()) { result.Cancelled = true; result.Error = "Process cancelled"; return result; }
#ifdef _WIN32
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    Handle output(CreateFileW(log.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, &security, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    Handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    Handle job(CreateJobObjectW(nullptr, nullptr));
    if (output.Value == INVALID_HANDLE_VALUE || input.Value == INVALID_HANDLE_VALUE || !job.Value) {
        result.Error = "Cannot create owned process handles"; return result;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job.Value, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
        result.Error = "Cannot configure process ownership"; return result;
    }

    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    const bool usePipe = static_cast<bool>(onLine);
    if (usePipe) {
        if (!CreatePipe(&readPipe, &writePipe, &security, 0)) {
            result.Error = "Cannot create output pipe for owned process"; return result;
        }
        SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
    }
    Handle readPipeGuard(readPipe);

    auto command = Quote(executable.wstring());
    for (const auto& argument : arguments) command += L" " + Quote(argument);
    std::vector<wchar_t> mutableCommand(command.begin(), command.end()); mutableCommand.push_back(0);
    std::vector<wchar_t> envBlock;
    if (ensureMSVCEnvironment) {
        std::string envError;
        envBlock = BuildMSVCChildEnvironmentBlock(msvcToolchainHint, &envError);
        if (envBlock.empty() && !envError.empty()) {
            if (writePipe) CloseHandle(writePipe);
            result.Error = envError;
            return result;
        }
    }
    STARTUPINFOW startup{}; startup.cb = sizeof(startup); startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = startup.hStdError = usePipe ? writePipe : output.Value;
    startup.hStdInput = input.Value;
    PROCESS_INFORMATION process{};
    const DWORD createFlags = CREATE_NO_WINDOW | CREATE_SUSPENDED | (envBlock.empty() ? 0u : CREATE_UNICODE_ENVIRONMENT);
    if (!CreateProcessW(executable.c_str(), mutableCommand.data(), nullptr, nullptr, TRUE,
        createFlags, envBlock.empty() ? nullptr : envBlock.data(), workingDirectory.c_str(), &startup, &process)) {
        if (writePipe) CloseHandle(writePipe);
        result.Error = "Cannot launch process (Windows error " + std::to_string(GetLastError()) + ")"; return result;
    }
    if (writePipe) {
        CloseHandle(writePipe);
        writePipe = nullptr;
    }
    Handle processHandle(process.hProcess), thread(process.hThread);
    if (!AssignProcessToJobObject(job.Value, processHandle.Value)) {
        TerminateProcess(processHandle.Value, 1); WaitForSingleObject(processHandle.Value, 5000);
        result.Error = "Cannot attach process to its owner"; return result;
    }
    if (ResumeThread(thread.Value) == static_cast<DWORD>(-1)) { result.Error = "Cannot resume process"; return result; }

    if (usePipe) {
        char buffer[2048];
        std::string lineAccum;
        auto drainPipe = [&]() {
            for (;;) {
                DWORD available = 0;
                if (!PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr) || available == 0) break;
                DWORD bytesRead = 0;
                if (!ReadFile(readPipe, buffer, std::min<DWORD>(available, sizeof(buffer) - 1), &bytesRead, nullptr) || bytesRead == 0) break;
                DWORD written = 0;
                WriteFile(output.Value, buffer, bytesRead, &written, nullptr);
                lineAccum.append(buffer, bytesRead);
                size_t nl = 0;
                while ((nl = lineAccum.find('\n')) != std::string::npos) {
                    std::string line = lineAccum.substr(0, nl);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    lineAccum.erase(0, nl + 1);
                    onLine(line);
                }
            }
        };
        for (;;) {
            drainPipe();
            if (cancel.load() || Application::IsExternalShutdownRequested()) {
                TerminateJobObject(job.Value, 1); WaitForSingleObject(processHandle.Value, 5000);
                result.Cancelled = true; result.Error = "Process cancelled"; return result;
            }
            const auto wait = WaitForSingleObject(processHandle.Value, 25);
            if (wait == WAIT_OBJECT_0) {
                drainPipe();
                break;
            }
            if (wait != WAIT_TIMEOUT) { result.Error = "Process wait failed"; return result; }
        }
        if (!lineAccum.empty()) {
            if (lineAccum.back() == '\r') lineAccum.pop_back();
            onLine(lineAccum);
        }
    } else {
        for (;;) {
            const auto wait = WaitForSingleObject(processHandle.Value, 100);
            if (cancel.load() || Application::IsExternalShutdownRequested()) {
                TerminateJobObject(job.Value, 1); WaitForSingleObject(processHandle.Value, 5000);
                result.Cancelled = true; result.Error = "Process cancelled"; return result;
            }
            if (wait == WAIT_OBJECT_0) break;
            if (wait != WAIT_TIMEOUT) { result.Error = "Process wait failed"; return result; }
        }
    }
    DWORD code;
    if (!GetExitCodeProcess(processHandle.Value, &code)) { result.Error = "Cannot read process exit status"; return result; }
    result.ExitCode = static_cast<int>(code);
    if (code != 0) result.Error = "Process failed (exit " + std::to_string(code) + ")";
#else
    (void)onLine;
    result.Error = "Owned native plugin processes require Windows";
#endif
    return result;
}
}
